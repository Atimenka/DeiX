#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../system/dinit/init_config.h"
#define PARSE(s,o) dinit_parse_init((const unsigned char *)(s),strlen(s),(o))
int main(void) {
    struct dinit_init_config out;
    const char *config="# init\non boot\n mount erofs /dev/block/by-name/system /system ro\n mount ext2 /dev/block/by-name/userdata /userdata rw\nservice demo /system/services/demo.elf 3 # comment\n";
    assert(PARSE(config,&out)==0 && out.count==3 && out.commands[0].kind==DINIT_INIT_MOUNT && out.commands[2].kind==DINIT_INIT_SERVICE);
    assert(PARSE("service x /s 3",&out)==-22);
    assert(PARSE("on boot\nservice x /s 3\nservice x /s 3",&out)==-17);
    assert(PARSE("on boot\nservice x /s 9",&out)==-22);
    assert(PARSE("on boot\nmount ext2 /x /y maybe",&out)==-22);
    assert(PARSE("on boot\nunknown a b c",&out)==-22);
    assert(PARSE("on boot\nservice x /s 3 extra",&out)==-22);
    assert(PARSE("on early\nservice x /s 3\non boot\nservice y /s 3",&out)==0 && out.commands[0].stage==1 && out.commands[1].stage==2);
    puts("dinit init config: OK");
}
