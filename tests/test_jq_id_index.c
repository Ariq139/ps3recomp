#include "../libs/spurs/jq_id_index.h"
#include <assert.h>
#include <stdio.h>
static uint32_t state=0x41425d1u;
static uint32_t rnd(void) {state^=state<<13;state^=state>>17;state^=state<<5;return state;}
int main(void) {
    JqIdIndex index={0};
    uint32_t ids[256]={0};
    for(unsigned n=0;n<100000;n++) {
        unsigned slot=rnd()&255u;
        if(ids[slot]) jq_id_remove(&index,ids[slot],slot);
        uint32_t id=(n%3)?(rnd()&511u):rnd();
        ids[slot]=id;
        jq_id_insert(&index,id,slot);
        assert(!index.disabled);
        uint32_t query=(n&1)?id:(rnd()&511u);
        if(query) {
            int want=-1;
            for(int i=0;i<256;i++) if(ids[i]==query) {want=i;break;}
            assert(jq_id_find(&index,query)==want);
        }
    }
    assert(jq_id_find(&index,0)==-2);
    puts("JQ ID index differential passed");
    return 0;
}
