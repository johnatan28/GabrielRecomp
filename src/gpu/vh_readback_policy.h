#ifndef VH_READBACK_POLICY_H
#define VH_READBACK_POLICY_H

/* Keep the last valid guest image and skip staging a new copy while busy. */
static int vh_readback_step(unsigned *next, int (*poll)(void *, unsigned),
                            void (*enqueue)(void *, unsigned), void *opaque)
{
    if (!poll(opaque, *next ^ 1u)) return 0;
    enqueue(opaque, *next);
    *next ^= 1u;
    return 1;
}

#endif
