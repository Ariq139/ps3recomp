#include "../runtime/ppu/ppu_paged_registry.h"
#include <assert.h>
#include <stdio.h>
typedef void (*Fn)();
static void a() {}
static void b() {}
int main() {
    static PpuPagedRegistry<Fn,2> r;
    assert(!r.lookup(0));
    r.record(0,a); r.record(0x3ffc,b);
    assert(r.lookup(0)==a && r.lookup(0x3ffc)==b && r.allocated_leaves()==1);
    r.record(0x4000,a);
    r.record(0xfffffffcu,b); // budget exhausted: hash fallback
    assert(r.allocated_leaves()==2 && !r.lookup(0xfffffffcu));
    r.record(0,b);
    assert(r.lookup(0)==b && r.lookup(0x4000)==a);
    r.record(1,a);
    assert(!r.lookup(1));
    r.record(0,nullptr);
    assert(!r.lookup(0) && !r.lookup(0x4000));
    puts("paged PPU shadow registry passed");
}
