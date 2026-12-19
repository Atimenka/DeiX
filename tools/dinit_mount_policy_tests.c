#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../system/dinit/mount_policy.h"
static enum dinit_mount_result check(const char *s) {
    struct dinit_init_config c;
    assert(!dinit_parse_init((const unsigned char *)s,strlen(s),&c) && c.count==1);
    return dinit_mount_check((const unsigned char *)s,strlen(s),&c.commands[0]);
}
int main(void) {
    assert(check("on boot\nmount erofs device /system ro\n")==DINIT_MOUNT_ALLOWED);
    assert(check("on early\nmount ext2 device /userdata rw\n")==DINIT_MOUNT_ALLOWED);
    assert(check("on boot\nmount erofs device /system rw\n")==DINIT_MOUNT_SYSTEM_POLICY);
    assert(check("on boot\nmount ext2 device /system ro\n")==DINIT_MOUNT_SYSTEM_POLICY);
    assert(check("on boot\nmount ext2 device /userdata ro\n")==DINIT_MOUNT_USERDATA_MODE);
    assert(check("on boot\nmount erofs device /userdata rw\n")==DINIT_MOUNT_USERDATA_FS);
    assert(check("on boot\nmount anything device /other rw\n")==DINIT_MOUNT_ALLOWED);
    const unsigned char bytes[]="on boot\nmount erofs dev /system ro\n";
    struct dinit_init_config parsed; assert(!dinit_parse_init(bytes,sizeof(bytes)-1,&parsed));
    parsed.commands[0].args[2]=(struct dinit_slice){65535,1};
    assert(dinit_mount_check(bytes,sizeof(bytes)-1,&parsed.commands[0])==DINIT_MOUNT_INVALID);
    parsed.commands[0].kind=DINIT_INIT_SERVICE;
    assert(dinit_mount_check(bytes,sizeof(bytes)-1,&parsed.commands[0])==DINIT_MOUNT_INVALID);
    puts("dinit mount policy: OK");
}
