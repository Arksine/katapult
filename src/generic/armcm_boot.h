#ifndef __GENERIC_ARMCM_BOOT_H
#define __GENERIC_ARMCM_BOOT_H

#include "autoconf.h" // CONFIG_MACH_STM32G431
#include "ctr.h" // DECL_CTR_INT

void armcm_main(void);

// Read SRAM banks before their first post-reset write.
#if CONFIG_MACH_STM32G431
#define ARMCM_SRAM_INIT_ASM     \
    "    mov.w r0, #0x20000000\n" \
    "    ldr r1, [r0]\n"          \
    "    add.w r0, r0, #0x4000\n" \
    "    ldr r1, [r0]\n"          \
    "    mov.w r0, #0x10000000\n" \
    "    ldr r1, [r0]\n"
#elif CONFIG_MACH_STM32G4 || CONFIG_MACH_STM32L4
#error "Define ARMCM_SRAM_INIT_ASM bank reads for this STM32G4/L4 MCU"
#else
#define ARMCM_SRAM_INIT_ASM ""
#endif

// Declare an IRQ handler
#define DECL_ARMCM_IRQ(FUNC, NUM)                                       \
    DECL_CTR_INT("DECL_ARMCM_IRQ " __stringify(FUNC), 1, CTR_INT(NUM))

// Statically declare an IRQ handler and run-time enable it
#define armcm_enable_irq(FUNC, NUM, PRIORITY) do {      \
        DECL_ARMCM_IRQ(FUNC, (NUM));                    \
        NVIC_SetPriority((NUM), (PRIORITY));            \
        NVIC_EnableIRQ((NUM));                          \
    } while (0)

// Vectors created by scripts/buildcommands.py from DECL_ARMCM_IRQ commands
extern const void * const VectorTable[];

#endif // armcm_boot.h
