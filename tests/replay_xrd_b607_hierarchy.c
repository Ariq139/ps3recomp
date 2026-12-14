/* Stage-isolated arithmetic replay. Recorded GET addresses define the
 * visited-node set; unvisited links are counted, NOT predicted. No DMA
 * scheduler, skip predicate, or secondary publication is implemented. */
#include "../runtime/spu/spu_native_xrd_b607_hierarchy.h"
#include <stdio.h>
#include <stdlib.h>
#ifdef _WIN32
#include <io.h>
#include <fcntl.h>
#endif

typedef struct node { uint32_t ea; uint8_t meta[16],trs[48],local[64],world[64]; } node;
typedef struct pending { uint32_t ea; uint8_t parent[64]; } pending;
static int word(uint32_t *v)
{
    uint8_t b[4];if(fread(b,1,4,stdin)!=4)return -1;
    *v=(uint32_t)b[0]|(uint32_t)b[1]<<8|(uint32_t)b[2]<<16|(uint32_t)b[3]<<24;return 0;
}
static int read_bytes(void *p,size_t n){return fread(p,1,n,stdin)==n?0:-1;}
static int contains(const node *nodes,unsigned n,uint32_t ea)
{ for(unsigned i=0;i<n;++i)if(nodes[i].ea==ea)return 1;return 0; }
static int valid_ea(uint32_t ea)
{ return ea>=0x10000u&&!(ea&15u)&&(uint64_t)ea+208<=UINT64_C(0x100000000); }
static int enqueue(pending *stack,unsigned *depth,unsigned cap,const node *nodes,unsigned n,
                   uint32_t ea,const uint8_t parent[64],unsigned *omitted)
{
    if(!ea)return 0;
    if(!valid_ea(ea))return -1;
    if(!contains(nodes,n,ea)){++*omitted;return 0;}
    if(*depth>=cap)return -1;
    stack[*depth].ea=ea;memcpy(stack[*depth].parent,parent,64);++*depth;return 0;
}
int main(void)
{
#ifdef _WIN32
    if(_setmode(_fileno(stdin),_O_BINARY)==-1)return 2;
#endif
    uint32_t n,root;uint8_t parent[64];
    if(word(&n)||word(&root)||!n||n>8192||!valid_ea(root)||read_bytes(parent,64))return 2;
    node *nodes=calloc(n,sizeof(*nodes));pending *stack=calloc(n,sizeof(*stack));
    if(!nodes||!stack){free(nodes);free(stack);return 2;}
    int rc=2;unsigned depth=0,omitted=0;
    for(unsigned i=0;i<n;++i){node *v=nodes+i;
        if(word(&v->ea)||!valid_ea(v->ea)||contains(nodes,i,v->ea)||read_bytes(v->meta,16)||
           read_bytes(v->trs,48)||read_bytes(v->local,64)||read_bytes(v->world,64))goto done;
    }
    if(fgetc(stdin)!=EOF||nodes[0].ea!=root||enqueue(stack,&depth,n,nodes,n,root,parent,&omitted))goto done;
    rc=1;
    for(unsigned i=0;i<n;++i){
        const node *v=nodes+i;uint8_t local[64],world[64];
        if(!depth||stack[depth-1].ea!=v->ea){fprintf(stderr,"visited topology mismatch at node %u\n",i);goto done;}
        memcpy(parent,stack[--depth].parent,64);
        xrd_b607_matrix(local,v->trs);xrd_b607_compose(world,local,parent);
        if(memcmp(local,v->local,64)||memcmp(world,v->world,64)){
            fprintf(stderr,"matrix mismatch at node %u EA %08X\n",i,v->ea);goto done;
        }
        /* Sibling keeps its parent's transform; child receives the generated
         * world matrix. Neither of the recorded PUT matrices feeds a child. */
        if(enqueue(stack,&depth,n,nodes,n,xrd_b607_be32(v->meta+8),parent,&omitted)||
           enqueue(stack,&depth,n,nodes,n,xrd_b607_be32(v->meta+4),world,&omitted))goto done;
    }
    if(depth){fprintf(stderr,"unconsumed visited topology\n");goto done;}
    printf("matched %u local and %u world matrices; %u omitted links\n",n,n,omitted);rc=0;
done:
    free(stack);free(nodes);return rc;
}
