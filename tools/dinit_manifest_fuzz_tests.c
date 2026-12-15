/* Deterministic malformed-input corpus for sanitizer builds. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../system/dinit/manifest.h"
static struct dinit_manifest m;
static struct dinit_boot_graph graph;
static unsigned char input[DINIT_MANIFEST_MAX_BYTES];
static uint32_t seed=0x736e6170;
static uint32_t rnd(void) { seed ^= seed<<13; seed ^= seed>>17; seed ^= seed<<5; return seed; }
int main(void) {
    static const char corpus[]="[service]\nname=a\nspawn=proc:a\n[service]\nname=b\nspawn=proc:b\ndeps=a\nrestart=always\ndeadline_ms=5000\n";
    for (unsigned round=0;round<20000;++round) {
        size_t n;
        if (round&1) {
            n=sizeof(corpus)-1; memcpy(input,corpus,n);
            for (unsigned j=0;j<1+(rnd()%12);++j) input[rnd()%n]=(unsigned char)rnd();
        } else {
            n=rnd()%sizeof(input);
            for (size_t j=0;j<n;++j) input[j]=(unsigned char)rnd();
        }
        if (!dinit_manifest_parse(input,n,&m)) {
            int r=dinit_manifest_graph(input,n,&m,&graph);
            if (!r) {
                assert(graph.finalized && graph.count==m.count);
                size_t step=0, node;
                while (!dinit_graph_next(&graph,&node)) {
                    assert(++step<=graph.count);
                    assert(!dinit_graph_begin(&graph,node));
                    assert(!dinit_graph_finish(&graph,node,1));
                }
                assert(step==graph.count);
            }
        }
    }
    puts("dinit manifest malformed input corpus: OK");
}
