    int x = 12 + 75 * (id % 4), y = 38 + 49 * (id / 4);
    rect(p, x, y, 69, 41, 0x20364a);
    char name[] = "CPU 0";
    name[4] += id;
    label(p, x + 10, y + 8, name, 0xffffff);
    for (unsigned round = 1;; round++)
    {
        // Each VP sends the next VP a sequence number before joining the rendezvous.
        __atomic_store_n(&s->messages[(id + 1) % 8], round, __ATOMIC_RELEASE);
        if (__atomic_add_fetch(&s->arrived, 1, __ATOMIC_ACQ_REL) == 8)
        {
            __atomic_store_n(&s->arrived, 0, __ATOMIC_RELAXED);
            __atomic_store_n(&s->generation, round, __ATOMIC_RELEASE);
        }
        while (__atomic_load_n(&s->generation, __ATOMIC_ACQUIRE) != round)
            asm volatile("pause");
        if (__atomic_load_n(&s->messages[id], __ATOMIC_ACQUIRE) != round)
            Report(0xbad);
#ifdef XSX_SERVICES
        probe(v,id);
#endif
        s->ticks[id] = __builtin_ia32_rdtsc();
        s->completed[id] = round;
        rect(p, x, y + 27, 69, 6, 0x122335);
        rect(p, x + ((round + id * 4) % 29) * 2, y + 27, 12, 6, 0x45e7ba);
        if (extended)
        {
            __atomic_fetch_add((unsigned *)(m19::irq + 8), 1, __ATOMIC_ACQ_REL);
            while (__atomic_load_n((unsigned *)(m19::irq + 8), __ATOMIC_ACQUIRE) != 8 * round)
                asm volatile("pause");
            m19::interruptRound(id, round);
            m19::present(id, p);
        }
        Report(0xc000 + id);
    }
