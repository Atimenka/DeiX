#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../system/dinit/manifest.h"

static struct dinit_manifest manifest;
static struct dinit_boot_graph graph;
static int parse(const char *s) { return dinit_manifest_parse((const unsigned char *)s,strlen(s),&manifest); }
static int plan(const char *s) { return dinit_manifest_graph((const unsigned char *)s,strlen(s),&manifest,&graph); }
static int slice_is(const char *text, struct dinit_manifest_slice s, const char *expect) {
    return strlen(expect)==s.length && !memcmp(text+s.offset,expect,s.length);
}
int main(void) {
    static const char input[] =
        "[meta]\nignore = true\n[SERVICE]\nname = log-report\nspawn = proc:nanocore_log_report\n"
        "deps = ipc-drain\nrestart = NEVER\ndeadline_ms = 30000\nextra = ignored\n"
        "[service]\nname = hb-monitor\nspawn = proc:nanocore_hb_monitor\nrestart = always\ndeadline_ms = 10000\n"
        "[service]\nname = ipc-drain\nspawn = proc:nanocore_ipc_drain\ndeps = hb-monitor,\t\nrestart = onfail\ndeadline_ms = 15000\n";
    assert(!parse(input) && manifest.count==3);
    assert(slice_is(input,manifest.services[0].name,"log-report"));
    assert(slice_is(input,manifest.services[1].spawn,"proc:nanocore_hb_monitor"));
    assert(manifest.services[0].restart==DINIT_MANIFEST_NEVER && manifest.services[1].restart==DINIT_MANIFEST_ALWAYS &&
           manifest.services[2].restart==DINIT_MANIFEST_ON_FAIL && manifest.services[2].deadline_ms==15000);
    assert(!plan(input) && graph.nodes[0].wave==2 && graph.nodes[1].wave==0 && graph.nodes[2].wave==1);
    size_t n; assert(!dinit_graph_next(&graph,&n) && n==1);
    static const char defaults[]="[service]\nname=x\nspawn=cmd:hello\n[meta]\nname=ignored\n";
    assert(!parse(defaults) && manifest.count==1 && manifest.services[0].deadline_ms==5000 && manifest.services[0].restart==DINIT_MANIFEST_NEVER);
    assert(!plan(defaults));
    assert(parse("[service]\nname=x\nname=y\nspawn=proc:a\n")==-17);
    assert(parse("[service]\nname=x\nspawn=proc:a\n[service]\nname=x\nspawn=proc:b\n")==-17);
    assert(parse("[service]\nname=x\n")==-22);
    assert(parse("[service]\nname=x\nspawn=proc:a\nrestart=typo\n")==-22);
    assert(parse("[service]\nname=x\nspawn=proc:a\ndeadline_ms=18446744073709551616\n")==-75);
    assert(parse("[service]\nname=x\nspawn=proc:a\ndeadline_ms=-1\n")==-22);
    static const char bad[]="[service]\nname=x\nspawn=proc:a\ndeps=missing\n";
    assert(!parse(bad)); graph.count=123; graph.finalized=987;
    assert(plan(bad)==-2 && graph.count==123 && graph.finalized==987);
    static const char cycle[]="[service]\nname=x\nspawn=proc:a\ndeps=y\n[service]\nname=y\nspawn=proc:b\ndeps=x\n";
    assert(!parse(cycle) && plan(cycle)==DINIT_GRAPH_CYCLE && graph.count==123);
    static const char invalid[]="[service]\nname=x\nspawn=proc:a\ndeps=one,two,three,four,five,six,seven,eight,nine,ten,eleven,twelve,thirteen,fourteen,fifteen,sixteen,seventeen\n";
    assert(parse(invalid)==-75);
    assert(!parse(defaults)); manifest.services[0].deps[0]=(struct dinit_manifest_slice){8192, 2}; manifest.services[0].dep_count=1;
    assert(plan(defaults)==-22);
    puts("dinit manifest: OK");
}
