#include <assert.h>
#include "vh_readback_policy.h"

struct Probe { unsigned polled, copies, slot; int busy; };

static int poll(void *opaque, unsigned slot)
{
    struct Probe *p = opaque;
    p->polled = slot;
    return !p->busy;
}

static void enqueue(void *opaque, unsigned slot)
{
    struct Probe *p = opaque;
    p->slot = slot;
    ++p->copies;
}

int main(void)
{
    struct Probe p = {0, 0, 0, 1};
    unsigned next = 0;
    /* Never rotate, overwrite or queue additional GPU work while busy. */
    assert(!vh_readback_step(&next, poll, enqueue, &p));
    assert(!vh_readback_step(&next, poll, enqueue, &p));
    assert(p.polled == 1 && p.copies == 0 && next == 0);
    p.busy = 0;
    assert(vh_readback_step(&next, poll, enqueue, &p));
    assert(p.polled == 1 && p.slot == 0 && p.copies == 1 && next == 1);
    assert(vh_readback_step(&next, poll, enqueue, &p));
    assert(p.polled == 0 && p.slot == 1 && p.copies == 2 && next == 0);
    return 0;
}
