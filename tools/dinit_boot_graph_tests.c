#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../system/dinit/boot_graph.h"

static size_t add(struct dinit_boot_graph *g, const char *name) {
    size_t n = 999; assert(dinit_graph_add(g, name, strlen(name), &n) == 0); return n;
}
static void test_execution(void) {
    struct dinit_boot_graph g; dinit_graph_init(&g);
    size_t child = add(&g, "child"), root = add(&g, "root"), solo = add(&g, "solo"), leaf = add(&g, "leaf"), next;
    assert(!dinit_graph_depend(&g, child, root));
    assert(!dinit_graph_depend(&g, leaf, child));
    assert(!dinit_graph_depend(&g, leaf, child));
    assert(!dinit_graph_finalize(&g));
    assert(g.nodes[root].wave == 0 && g.nodes[solo].wave == 0 && g.nodes[child].wave == 1 && g.nodes[leaf].wave == 2);
    assert(dinit_graph_begin(&g, child) == DINIT_GRAPH_INVALID);
    assert(!dinit_graph_next(&g, &next) && next == root);
    assert(!dinit_graph_begin(&g, root));
    assert(!dinit_graph_next(&g, &next) && next == solo);
    assert(!dinit_graph_begin(&g, solo));
    assert(dinit_graph_next(&g, &next) == -2);
    assert(dinit_graph_finish(&g, root, 2) == DINIT_GRAPH_INVALID);
    assert(!dinit_graph_finish(&g, root, 1));
    assert(dinit_graph_finish(&g, root, 1) == DINIT_GRAPH_INVALID);
    assert(!dinit_graph_next(&g, &next) && next == child);
    assert(!dinit_graph_begin(&g, child));
    assert(!dinit_graph_finish(&g, child, 0));
    assert(dinit_graph_next(&g, &next) == -2);
    assert(g.nodes[leaf].state == DINIT_GRAPH_BLOCKED);
    assert(!dinit_graph_finish(&g, solo, 1));
    assert(dinit_graph_next(&g, &next) == -2);
}
static void test_failures(void) {
    struct dinit_boot_graph g; size_t n;
    dinit_graph_init(&g);
    size_t c = add(&g, "c"), b = add(&g, "b"), a = add(&g, "a"), other = add(&g, "other");
    assert(dinit_graph_add(&g,"a",1,&n)==DINIT_GRAPH_DUPLICATE);
    assert(dinit_graph_add(&g,"bad name",8,&n)==DINIT_GRAPH_INVALID);
    assert(dinit_graph_depend(&g,a,4)==DINIT_GRAPH_INVALID);
    assert(!dinit_graph_depend(&g,c,b) && !dinit_graph_depend(&g,b,a));
    assert(!dinit_graph_finalize(&g));
    assert(dinit_graph_add(&g,"x",1,&n)==DINIT_GRAPH_INVALID);
    assert(dinit_graph_depend(&g,a,other)==DINIT_GRAPH_INVALID);
    assert(!dinit_graph_begin(&g,a) && !dinit_graph_finish(&g,a,0));
    assert(!dinit_graph_next(&g,&n) && n==other);
    assert(g.nodes[b].state == DINIT_GRAPH_BLOCKED && g.nodes[c].state == DINIT_GRAPH_BLOCKED);
    assert(!dinit_graph_begin(&g,other) && !dinit_graph_finish(&g,other,1));
    dinit_graph_init(&g);
    a=add(&g,"a"); b=add(&g,"b");
    assert(!dinit_graph_depend(&g,a,b) && !dinit_graph_depend(&g,b,a));
    assert(dinit_graph_finalize(&g)==DINIT_GRAPH_CYCLE && !g.finalized);
    assert(dinit_graph_next(&g,&n)==DINIT_GRAPH_INVALID);
    dinit_graph_init(&g); a=add(&g,"a"); assert(!dinit_graph_depend(&g,a,a));
    assert(dinit_graph_finalize(&g)==DINIT_GRAPH_CYCLE);
}
static void test_maximum(void) {
    struct dinit_boot_graph g; char names[DINIT_GRAPH_MAX][8]; size_t n;
    dinit_graph_init(&g);
    for (size_t i=0; i<DINIT_GRAPH_MAX; ++i) {
        snprintf(names[i],sizeof(names[i]),"n%zu",i);
        assert(add(&g,names[i])==i);
        if (i) assert(!dinit_graph_depend(&g,i,i-1));
    }
    assert(dinit_graph_add(&g,"overflow",8,&n)==DINIT_GRAPH_LIMIT);
    assert(!dinit_graph_finalize(&g) && g.nodes[63].wave==63);
    for (size_t i=0; i<DINIT_GRAPH_MAX; ++i) {
        assert(!dinit_graph_next(&g,&n) && n==i);
        assert(!dinit_graph_begin(&g,n) && !dinit_graph_finish(&g,n,1));
    }
    assert(dinit_graph_next(&g,&n)==-2);
}
int main(void) { test_execution(); test_failures(); test_maximum(); puts("dinit boot graph: OK"); }
