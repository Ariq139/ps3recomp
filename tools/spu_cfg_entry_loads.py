"""Conservative entry-value liveness for a validated closed SPU loop.

Only the unconditional prefix before its first internal label or branch
is considered. A destination whose first definition precedes every read
in that prefix is initialized on every entry, so its old value need not
be loaded from ctx. All written registers are still committed at exit.
"""


def dead_entry_registers(prefix):
    seen_reads = set()
    defined = set()
    dead = set()
    for dest, reads in prefix:
        seen_reads.update(reads)
        if dest not in defined and dest not in seen_reads:
            dead.add(dest)
        defined.add(dest)
    return dead
