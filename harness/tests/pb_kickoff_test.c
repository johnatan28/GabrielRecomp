/* The kickoff's flush, answered at the walk's next command.
 *
 * XDK D3D raises PFB 0x100410 bit 16 at every kickoff and spins until it
 * clears before it writes DMA_PUT. The walk used to answer once per 256
 * commands: the title's render thread spent half its CPU time in that spin.
 * The executor, the guest memory and the registers are stubbed. */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define COMMANDS 600
#define KICK_AT  10
#define FLUSH    0x10000u

static uint8_t s_mem[0x4000];
static volatile uint32_t s_get_reg, s_flush_reg;
static int s_run, s_kick, s_waited, s_acks;

ptrdiff_t xbox_GetMemoryOffset(void) { return (ptrdiff_t)s_mem - (ptrdiff_t)0x80000000u; }
volatile uint32_t *xbox_Nv2aRegPtr(uint32_t offset)
{
    return offset == 0x800044u ? &s_get_reg : offset == 0x100410u ? &s_flush_reg : NULL;
}
void nv2a_pb_exec_method(uint32_t subch, uint32_t method, uint32_t param)
{
    (void)subch; (void)method; (void)param;
    if (s_flush_reg & FLUSH) s_waited++;                   /* the title is still spinning */
    if (s_kick && s_run == KICK_AT) s_flush_reg |= FLUSH;  /* it kicks off while this one runs */
    s_run++;
}
int nv2a_pb_exec_constant_word(uint32_t method, uint32_t param) { (void)method; (void)param; return 0; }
void nv2a_pb_exec_report(void) {}
void nv2a_pb_exec_walk_begin(void) {}
void xbox_Nv2aAckBusyBits(void) { s_acks++; s_flush_reg &= ~FLUSH; }

void nv2a_pb_resync(uint32_t get_phys);
void nv2a_pb_scan(uint32_t put_phys);

static void walk(int kick)
{
    s_run = s_waited = s_acks = 0; s_kick = kick; s_flush_reg = 0;
    s_get_reg = 0x100;
    nv2a_pb_resync(0x100);
    nv2a_pb_scan(0x100 + COMMANDS * 8);
}

int main(void)
{
    int i, fail = 0;

    _putenv_s("RECOMP_PB_EXEC", "1");
    _putenv_s("RECOMP_PB_WALK", "dma");
    for (i = 0; i < COMMANDS; i++) {                       /* one method, one parameter each */
        uint32_t w[2]; w[0] = (1u << 18) | 0x0100u; w[1] = (uint32_t)i;
        memcpy(s_mem + 0x100 + i * 8, w, 8);
    }

    walk(1);
    printf("kick: %d commands, the title waited through %d of them, %d ack passes\n", s_run, s_waited, s_acks);
    fail |= s_run != COMMANDS || s_waited != 0;

    walk(0);                                               /* nothing asked: no extra ack pass, each reads the clock */
    printf("no kick: %d commands, %d ack passes\n", s_run, s_acks);
    fail |= s_run != COMMANDS || s_acks > COMMANDS / 256 + 1;
    return fail;
}
