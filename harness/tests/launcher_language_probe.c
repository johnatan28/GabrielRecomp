/* Links the actual toolkit unit, without booting an XBE. */
#include "kernel.h"
#include <stdio.h>
#include <string.h>

void xbox_kernel_set_language(ULONG language);

void xbox_log(int level, const char *subsystem, const char *fmt, ...)
{
    (void)level; (void)subsystem; (void)fmt;
}

static int check(ULONG expected)
{
    ULONG direct = 0, from_block = 0, type = 0, size = 0;
    unsigned char block[0x60];
    if (xbox_ExQueryNonVolatileSetting(XC_LANGUAGE, &type, &direct, sizeof direct, &size)
        || type != 4 || size != sizeof direct || direct != expected)
        return 0;
    if (xbox_ExQueryNonVolatileSetting(XC_MAX_OS, &type, block, sizeof block, &size)
        || type != 3 || size != sizeof block)
        return 0;
    memcpy(&from_block, block + 0x30, sizeof from_block);
    return from_block == expected;
}

int main(void)
{
    if (!check(1)) return 1;
    xbox_kernel_set_language(5);
    if (!check(5)) return 2;
    xbox_kernel_set_language(1);
    if (!check(1)) return 3;
    puts("OK: English default, Spanish opt-in, English reset; individual and bulk EEPROM queries");
    return 0;
}
