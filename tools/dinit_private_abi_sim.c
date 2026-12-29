/* Host-only syscall simulator for the test PIE. This is NOT the DeiX kernel.
 * Executes the actual ELF under ptrace to check C ABI register mapping,
 * relocations, and policy composition before the QEMU test. */
#define _GNU_SOURCE
#include <errno.h>
#include <elf.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ptrace.h>
#include <sys/types.h>
#include <sys/uio.h>
#include <sys/user.h>
#include <sys/wait.h>
#include <unistd.h>

struct service { char name[129], path[257]; unsigned pid; uint64_t caps; int live; };
struct request { long token; int status; unsigned pid; int used; };
static struct service services[8];
static struct request requests[16];
static long next_token=1;
static unsigned next_pid=40, starts, stops, delegated;
static int simulate_zombie, simulate_session;
static unsigned session_reads;
static uint64_t clock_ms, manifest_generation=1;
static unsigned char manifest[8192];
static size_t manifest_len;
static unsigned long current_nr;
static const char config[]="on boot\nmount erofs /dev/block/by-name/system /system ro\nmount ext2 /dev/block/by-name/userdata /userdata rw\n";
static void fail(const char *s) { perror(s); exit(1); }
static void transfer(pid_t pid, uint64_t addr, void *buf, size_t n, int write_remote) {
    struct iovec local={buf,n}, remote={(void *)(uintptr_t)addr,n};
    ssize_t done=write_remote ? process_vm_writev(pid,&local,1,&remote,1,0) : process_vm_readv(pid,&local,1,&remote,1,0);
    if (done!=(ssize_t)n) {
        fprintf(stderr,"transfer: syscall=0x%lx address=0x%llx size=%zu write=%d done=%zd errno=%d\n",
            current_nr,(unsigned long long)addr,n,write_remote,done,errno);
        fail("process_vm transfer");
    }
}
static void apply_relative_relocations(pid_t pid, const char *filename) {
    FILE *f=fopen(filename,"rb"); if (!f) fail("open ELF");
    Elf64_Ehdr h; if (fread(&h,sizeof(h),1,f)!=1 || h.e_phentsize!=sizeof(Elf64_Phdr) || h.e_phnum>64) fail("ELF header");
    Elf64_Phdr ph[64]; if (fseek(f,(long)h.e_phoff,SEEK_SET) || fread(ph,sizeof(Elf64_Phdr),h.e_phnum,f)!=h.e_phnum) fail("ELF phdr");
    /* The executable is not necessarily the first /proc/maps entry on all
     * kernels. AT_PHDR identifies this ELF's program header table directly. */
    char aux_path[64]; snprintf(aux_path,sizeof(aux_path),"/proc/%ld/auxv",(long)pid);
    FILE *aux=fopen(aux_path,"rb"); if (!aux) fail("open auxv");
    Elf64_auxv_t av; uint64_t phdr_address=0;
    while (fread(&av,sizeof(av),1,aux)==1 && av.a_type!=AT_NULL)
        if (av.a_type==AT_PHDR) phdr_address=av.a_un.a_val;
    fclose(aux);
    uint64_t phdr_vaddr=0; int phdr_found=0;
    for (size_t i=0;i<h.e_phnum;i++) if (ph[i].p_type==PT_LOAD && h.e_phoff>=ph[i].p_offset &&
        h.e_phoff-ph[i].p_offset<=ph[i].p_filesz &&
        (uint64_t)h.e_phnum*sizeof(Elf64_Phdr)<=ph[i].p_filesz-(h.e_phoff-ph[i].p_offset)) {
        phdr_vaddr=ph[i].p_vaddr+(h.e_phoff-ph[i].p_offset); phdr_found=1; break;
    }
    if (!phdr_found || !phdr_address || phdr_address<phdr_vaddr) { fprintf(stderr,"cannot locate ELF base from auxv\n"); exit(1); }
    uint64_t base=phdr_address-phdr_vaddr;
    uint64_t dyn_offset=0, dyn_size=0, rela=0, rela_size=0, rela_ent=0;
    for (size_t i=0;i<h.e_phnum;i++) if (ph[i].p_type==PT_DYNAMIC) { dyn_offset=ph[i].p_offset; dyn_size=ph[i].p_filesz; }
    for (size_t i=0;i<dyn_size/sizeof(Elf64_Dyn);i++) {
        Elf64_Dyn d; if (fseek(f,(long)(dyn_offset+i*sizeof(d)),SEEK_SET) || fread(&d,sizeof(d),1,f)!=1) fail("ELF dynamic");
        if (d.d_tag==DT_NULL) break;
        if (d.d_tag==DT_RELA) rela=d.d_un.d_ptr;
        if (d.d_tag==DT_RELASZ) rela_size=d.d_un.d_val;
        if (d.d_tag==DT_RELAENT) rela_ent=d.d_un.d_val;
    }
    if (rela_size && (rela_ent!=sizeof(Elf64_Rela) || rela_size%rela_ent)) { fprintf(stderr,"invalid ELF RELA\n"); exit(1); }
    uint64_t offset=0; int found=0;
    for (size_t i=0;i<h.e_phnum;i++) if (ph[i].p_type==PT_LOAD && rela>=ph[i].p_vaddr &&
        rela-ph[i].p_vaddr<=ph[i].p_filesz && rela_size<=ph[i].p_filesz-(rela-ph[i].p_vaddr)) {
        offset=ph[i].p_offset+(rela-ph[i].p_vaddr); found=1; break;
    }
    if (rela_size && !found) { fprintf(stderr,"RELA not file-backed\n"); exit(1); }
    for (size_t i=0;i<rela_size/sizeof(Elf64_Rela);i++) {
        Elf64_Rela rel; if (fseek(f,(long)(offset+i*sizeof(rel)),SEEK_SET) || fread(&rel,sizeof(rel),1,f)!=1) fail("read RELA");
        if (ELF64_R_TYPE(rel.r_info)!=R_X86_64_RELATIVE || ELF64_R_SYM(rel.r_info)) { fprintf(stderr,"unsupported relocation\n"); exit(1); }
        uint64_t value=base+(uint64_t)rel.r_addend;
        /* The kernel loader writes through kernel page mappings, including
         * RELRO. Linux may map those pages read-only at exec, so use ptrace's
         * forced write here rather than the syscall emulation's user copy. */
        if (ptrace(PTRACE_POKEDATA,pid,(void *)(uintptr_t)(base+rel.r_offset),(void *)(uintptr_t)value)<0) fail("write RELA");
    }
    fclose(f);
}
static void getstr(pid_t pid, uint64_t addr, uint64_t n, char *out, size_t cap) {
    if (!n || n>=cap) { fprintf(stderr,"invalid test argument length\n"); exit(1); }
    transfer(pid,addr,out,(size_t)n,0); out[n]=0;
}
static struct service *by_name(const char *name) {
    for (size_t i=0;i<8;i++) if (services[i].live && !strcmp(services[i].name,name)) return &services[i];
    return NULL;
}
static struct service *by_pid(unsigned pid) {
    for (size_t i=0;i<8;i++) if (services[i].live && services[i].pid==pid) return &services[i];
    return NULL;
}
static long result(int status, unsigned pid) {
    for (size_t i=0;i<16;i++) if (!requests[i].used) {
        requests[i]=(struct request){next_token++,status,pid,1}; return requests[i].token;
    }
    return -11;
}
struct snapshot { uint32_t pid,state,uid,path_len; uint64_t caps; char path[256]; };
struct status { uint32_t pid,state; int32_t code; uint32_t has_exit; };
struct response { int32_t status; uint32_t pid; };
struct heartbeat { uint32_t health,has_last; uint64_t last,now; };
struct zombie { uint32_t pid,name_len; int32_t code; uint32_t reserved; char name[128]; };
static long syscall_result(pid_t pid, struct user_regs_struct *r) {
    unsigned long nr=r->orig_rax, a=r->rdi, b=r->rsi, c=r->rdx, d=r->r10, e=r->r8;
    current_nr=nr;
    ++clock_ms;
    switch (nr) {
    case 0x44580005: return 0; /* heartbeat */
    case 0x44580013: {
        if (!simulate_session) return -1;
        ++session_reads;
        if (a==0x100000) return -14;
        unsigned char wire[48]={0}; wire[0]=0xe8; wire[1]=3; wire[4]=5;
        memcpy(wire+16,"alice",5); transfer(pid,a,wire,sizeof(wire),1); return 0;
    }
    case 0x44580015: {
        if (!simulate_zombie || a>=99) return -2;
        struct zombie z={.pid=99,.name_len=13,.code=37};
        memcpy(z.name,"policy-test-a",13); transfer(pid,b,&z,sizeof(z),1); return 0;
    }
    case 0x44580010: return (long)clock_ms;
    case 0x44580018: return (long)manifest_generation;
    case 0x44580019: {
        if (d!=manifest_generation) return -116;
        if (c>1024) return -22;
        if (b>=manifest_len) return 0;
        size_t n=(size_t)c; if (n>manifest_len-b) n=manifest_len-b;
        if (n && a==0x100000) return -14;
        transfer(pid,a,manifest+b,n,1); return (long)n;
    }
    case 0x4458001a: ++manifest_generation; return result(0,0);
    case 0x44580011: return 1;
    case 0x44580012: {
        if (d!=1) return -116;
        size_t len=sizeof(config)-1; if (b>=len) return 0;
        size_t n=(size_t)c; if (n>len-b) n=len-b;
        transfer(pid,a,(void *)(config+b),n,1); return (long)n;
    }
    case 0x4458000f: {
        char name[129]; getstr(pid,a,b,name,sizeof(name)); struct service *s=by_name(name);
        if (!s) return -2;
        struct snapshot v={.pid=s->pid,.state=2,.uid=0,.path_len=(uint32_t)strlen(s->path),.caps=s->caps};
        memcpy(v.path,s->path,v.path_len); transfer(pid,c,&v,sizeof(v),1); return 0;
    }
    case 0x44580007: {
        struct service *s=by_pid((unsigned)a); if (!s) return -2;
        struct status v={.pid=s->pid,.state=2}; transfer(pid,b,&v,sizeof(v),1); return 0;
    }
    case 0x44580008: case 0x4458000b: {
        char name[129], path[257]; getstr(pid,a,b,name,sizeof(name)); getstr(pid,c,d,path,sizeof(path)); starts++;
        if (nr==0x4458000b) { if (e!=1024) return -1; delegated++; }
        if (by_name(name)) return result(-17,by_name(name)->pid);
        if (strstr(path,"absent-policy-test")) return result(-5,0);
        for (size_t i=0;i<8;i++) if (!services[i].live) {
            struct service *s=&services[i]; strcpy(s->name,name); strcpy(s->path,path);
            s->pid=next_pid++; s->caps=nr==0x4458000b ? e : 0; s->live=1;
            return result(0,s->pid);
        }
        return -12;
    }
    case 0x44580009: {
        char name[129]; getstr(pid,a,b,name,sizeof(name)); struct service *s=by_name(name);
        if (!s || s->pid!=(unsigned)c) return result(-2,0);
        unsigned id=s->pid; s->live=0; stops++; return result(0,id);
    }
    case 0x4458000a: {
        for (size_t i=0;i<16;i++) if (requests[i].used && requests[i].token==(long)a) {
            struct response v={requests[i].status,requests[i].pid}; requests[i].used=0;
            transfer(pid,b,&v,sizeof(v),1); return 0;
        }
        return -2;
    }
    case 0x44580016: {
        struct service *s=by_pid((unsigned)a); if (!s) return -2;
        if (!(s->caps & 1024)) return -95;
        struct heartbeat v={.health=3,.now=clock_ms}; transfer(pid,c,&v,sizeof(v),1); return 0;
    }
    default: fprintf(stderr,"unexpected ABI number 0x%lx\n",nr); return -38;
    }
}
int main(int argc,char **argv) {
    if (argc<2 || argc>3 || (argc==3 && strcmp(argv[2],"--zombie") && strcmp(argv[2],"--session"))) {
        fprintf(stderr,"usage: %s test.elf [--zombie|--session]\n",argv[0]); return 2;
    }
    simulate_zombie=argc==3 && !strcmp(argv[2],"--zombie");
    simulate_session=argc==3 && !strcmp(argv[2],"--session");
    FILE *mf=fopen("tools/dinit_runtime_test.manifest","rb"); if (!mf) fail("open test manifest");
    manifest_len=fread(manifest,1,sizeof(manifest),mf);
    if (ferror(mf) || !manifest_len || (manifest_len==sizeof(manifest) && fgetc(mf)!=EOF)) fail("read test manifest");
    fclose(mf);
    pid_t pid=fork(); if (pid<0) fail("fork");
    if (!pid) {
        if (ptrace(PTRACE_TRACEME,0,0,0)<0) fail("traceme");
        execl(argv[1],argv[1],(char *)NULL); fail("exec");
    }
    int status; if (waitpid(pid,&status,0)!=pid || !WIFSTOPPED(status)) fail("wait exec");
    if (ptrace(PTRACE_SETOPTIONS,pid,0,PTRACE_O_TRACESYSGOOD|PTRACE_O_EXITKILL)<0) fail("setoptions");
    /* Linux maps a static PIE but, unlike DeiX's loader, does not apply its
     * RELATIVE relocations in this libc-free executable. */
    apply_relative_relocations(pid,argv[1]);
    int entry=1, active=0; long retval=0;
    for (;;) {
        if (ptrace(PTRACE_SYSCALL,pid,0,0)<0) fail("syscall resume");
        if (waitpid(pid,&status,0)!=pid) fail("wait");
        if (WIFEXITED(status)) {
            if (simulate_session) {
                if (WEXITSTATUS(status) || session_reads!=2) {
                    fprintf(stderr,"session simulation failed: exit=%d reads=%u\n",WEXITSTATUS(status),session_reads); return 1;
                }
                puts("dinit private session ABI simulation: OK"); return 0;
            }
            int expected_exit=simulate_zombie ? 8 : 0;
            unsigned expected_starts=simulate_zombie ? 1 : 5;
            unsigned expected_stops=simulate_zombie ? 0 : 4;
            unsigned expected_delegated=simulate_zombie ? 0 : 1;
            if (WEXITSTATUS(status)!=expected_exit || starts!=expected_starts || stops!=expected_stops || delegated!=expected_delegated) {
                fprintf(stderr,"simulation failed: exit=%d starts=%u stops=%u delegated=%u\n",WEXITSTATUS(status),starts,stops,delegated); return 1;
            }
            puts(simulate_zombie ? "dinit private PIE zombie conflict: OK" : "dinit private PIE syscall simulation: OK"); return 0;
        }
        if (!WIFSTOPPED(status) || WSTOPSIG(status)!=(SIGTRAP|0x80)) {
            struct user_regs_struct bad;
            if (!ptrace(PTRACE_GETREGS,pid,0,&bad)) fprintf(stderr,"unexpected child signal=%d rip=%llx rax=%llx\n",WSTOPSIG(status),bad.rip,bad.rax);
            return 1;
        }
        struct user_regs_struct regs; if (ptrace(PTRACE_GETREGS,pid,0,&regs)<0) fail("getregs");
        if (entry) {
            active=regs.orig_rax!=60 && regs.orig_rax!=231;
            if (active) { retval=syscall_result(pid,&regs); regs.orig_rax=(unsigned long)-1; if (ptrace(PTRACE_SETREGS,pid,0,&regs)<0) fail("setregs entry"); }
        } else if (active) { regs.rax=(unsigned long)retval; if (ptrace(PTRACE_SETREGS,pid,0,&regs)<0) fail("setregs exit"); }
        entry=!entry;
    }
}
