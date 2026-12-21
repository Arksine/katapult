// Nomadic BMS_balancer (STM32G431 + BQ7694202) board support for Katapult.
//
// Three things the stock bootloader does not do, all needed on a sealed pack
// where CAN through the XT90 is the only way in:
//
//  1. PA4 -> TCAN3414 STB driven LOW (normal mode). STB has an internal
//     pull-up and R38 is not fitted, so without this the transceiver sits in
//     standby and the bootloader can neither send nor receive.
//  2. BQ REG2 (transceiver supply) switched ON over I2C2 (PA8 SDA, PA9 SCL).
//     After a BQ power-on reset REG2 is off; until now only the application
//     switched it on, so a pack whose application is missing or broken could
//     not be reached over CAN.
//  3. IWDG kicked. The application starts the 4 s IWDG; it keeps running
//     after the reset into the bootloader and cannot be stopped, so without
//     kicking it a CAN flash would be cut off by a watchdog reset.
//
// Copyright (C) 2026 Nomadic Drones. GPLv3 like the rest of Katapult.

#include "autoconf.h"       // CONFIG_*
#include "board/misc.h"     // timer_read_time, timer_from_us, timer_is_before
#include "internal.h"       // GPIOA, RCC, I2C2, IWDG
#include "sched.h"          // DECL_INIT, DECL_TASK

#define BQ_ADDR      0x10u      // 8-bit write address (7-bit 0x08)
#define I2C_TIMEOUT  200000u    // loop count, a few ms at 150 MHz

static void iwdg_kick(void) { IWDG->KR = 0xAAAAu; }   // harmless if IWDG is not running

static void
delay_us(uint32_t us)
{
    uint32_t end = timer_read_time() + timer_from_us(us);
    while (timer_is_before(timer_read_time(), end))
        iwdg_kick();
}

static uint8_t
crc8(const uint8_t *p, uint32_t n)
{
    uint8_t c = 0;
    while (n--) {
        c ^= *p++;
        for (int i = 0; i < 8; i++)
            c = (c & 0x80) ? (uint8_t)((c << 1) ^ 0x07) : (uint8_t)(c << 1);
    }
    return c;
}

/****************************************************************
 * I2C2 to the BQ7694202 (I2C with CRC), same protocol as the app
 ****************************************************************/

static int
i2c_wait(uint32_t flag)
{
    for (uint32_t t = 0; t < I2C_TIMEOUT; t++) {
        uint32_t isr = I2C2->ISR;
        if (isr & (I2C_ISR_NACKF | I2C_ISR_BERR | I2C_ISR_ARLO)) {
            I2C2->ICR = I2C_ICR_NACKCF | I2C_ICR_BERRCF | I2C_ICR_ARLOCF
                        | I2C_ICR_STOPCF;
            return -1;
        }
        if (isr & flag)
            return 0;
    }
    return -2;
}

static void
i2c_reset(void)
{
    I2C2->CR1 &= ~I2C_CR1_PE;
    for (volatile int i = 0; i < 1000; i++) {}
    I2C2->CR1 |= I2C_CR1_PE;
    // address-only transfer + STOP frees a BQ stuck mid-transaction
    I2C2->ICR = I2C_ICR_NACKCF | I2C_ICR_STOPCF;
    I2C2->CR2 = (BQ_ADDR & 0x3FEu) | I2C_CR2_AUTOEND | I2C_CR2_START;
    for (uint32_t t = 0; t < I2C_TIMEOUT && !(I2C2->ISR & I2C_ISR_STOPF); t++) {}
    I2C2->ICR = I2C_ICR_NACKCF | I2C_ICR_STOPCF;
}

static void
i2c_init(void)
{
    // I2C2 kernel clock = HSI16, so the app's proven 100 kHz timing applies
    RCC->CR |= RCC_CR_HSION;
    while (!(RCC->CR & RCC_CR_HSIRDY)) {}
    RCC->CCIPR = (RCC->CCIPR & ~RCC_CCIPR_I2C2SEL) | RCC_CCIPR_I2C2SEL_1;
    RCC->AHB2ENR  |= RCC_AHB2ENR_GPIOAEN;
    RCC->APB1ENR1 |= RCC_APB1ENR1_I2C2EN;
    (void)RCC->APB1ENR1;
    // PA8 = I2C2_SDA, PA9 = I2C2_SCL: AF4, open drain (4.7 k pull-ups on board)
    GPIOA->OTYPER  |= (1u << 8) | (1u << 9);
    GPIOA->OSPEEDR &= ~((3u << 16) | (3u << 18));
    GPIOA->PUPDR   &= ~((3u << 16) | (3u << 18));
    GPIOA->AFR[1]   = (GPIOA->AFR[1] & ~0xFFu) | (4u << 0) | (4u << 4);
    GPIOA->MODER    = (GPIOA->MODER & ~((3u << 16) | (3u << 18)))
                      | (2u << 16) | (2u << 18);
    I2C2->CR1 = 0;
    I2C2->TIMINGR = 0x30420F13u;   // 100 kHz @ 16 MHz I2CCLK (RM0440 example)
    I2C2->CR1 = I2C_CR1_PE;
}

// write: reg, then each data byte followed by its CRC
static int
bq_write(uint8_t reg, const uint8_t *d, uint32_t n)
{
    uint8_t buf[2 + 2 * 8];
    uint32_t k = 0;
    if (n > 8)
        return -1;
    buf[k++] = reg;
    for (uint32_t i = 0; i < n; i++) {
        buf[k++] = d[i];
        if (i == 0) {
            uint8_t h[3] = {BQ_ADDR, reg, d[0]};
            buf[k++] = crc8(h, 3);
        } else {
            buf[k++] = crc8(&d[i], 1);
        }
    }
    I2C2->CR2 = (BQ_ADDR & 0x3FEu) | (k << I2C_CR2_NBYTES_Pos)
                | I2C_CR2_AUTOEND | I2C_CR2_START;
    for (uint32_t i = 0; i < k; i++) {
        if (i2c_wait(I2C_ISR_TXIS)) { i2c_reset(); return -1; }
        I2C2->TXDR = buf[i];
    }
    if (i2c_wait(I2C_ISR_STOPF)) { i2c_reset(); return -1; }
    I2C2->ICR = I2C_ICR_STOPCF;
    return 0;
}

// read: reg, repeated start, each data byte followed by its CRC
static int
bq_read(uint8_t reg, uint8_t *d, uint32_t n)
{
    uint8_t raw[2 * 4];
    if (n > 4)
        return -1;
    I2C2->CR2 = (BQ_ADDR & 0x3FEu) | (1u << I2C_CR2_NBYTES_Pos) | I2C_CR2_START;
    if (i2c_wait(I2C_ISR_TXIS)) { i2c_reset(); return -1; }
    I2C2->TXDR = reg;
    if (i2c_wait(I2C_ISR_TC)) { i2c_reset(); return -1; }
    I2C2->CR2 = (BQ_ADDR & 0x3FEu) | I2C_CR2_RD_WRN
                | ((2 * n) << I2C_CR2_NBYTES_Pos) | I2C_CR2_AUTOEND
                | I2C_CR2_START;
    for (uint32_t i = 0; i < 2 * n; i++) {
        if (i2c_wait(I2C_ISR_RXNE)) { i2c_reset(); return -1; }
        raw[i] = (uint8_t)I2C2->RXDR;
    }
    if (i2c_wait(I2C_ISR_STOPF)) { i2c_reset(); return -1; }
    I2C2->ICR = I2C_ICR_STOPCF;
    for (uint32_t i = 0; i < n; i++) {
        uint8_t c;
        if (i == 0) {
            uint8_t h[4] = {BQ_ADDR, reg, BQ_ADDR | 1u, raw[0]};
            c = crc8(h, 4);
        } else {
            c = crc8(&raw[2 * i], 1);
        }
        if (c != raw[2 * i + 1])
            return -3;
        d[i] = raw[2 * i];
    }
    return 0;
}

// data-memory read through the subcommand interface (0x3E/0x3F, 0x40 buffer)
static int
dm_read(uint16_t addr, uint8_t *d, uint32_t n)
{
    uint8_t a[2] = {(uint8_t)addr, (uint8_t)(addr >> 8)};
    if (bq_write(0x3E, a, 2))
        return -1;
    for (int i = 0; i < 50; i++) {      // 0x3E/0x3F read back the address when done
        uint8_t b[2];
        delay_us(1000);
        if (bq_read(0x3E, b, 2) == 0 && b[0] == a[0] && b[1] == a[1])
            return bq_read(0x40, d, n);
    }
    return -4;
}

// subcommand with data: address + data at 0x3E.., then checksum + length at 0x60
static int
subcmd_write(uint16_t addr, const uint8_t *d, uint32_t n)
{
    uint8_t blk[2 + 4];
    uint8_t sum = (uint8_t)addr + (uint8_t)(addr >> 8);
    if (n > 4)
        return -1;
    blk[0] = (uint8_t)addr;
    blk[1] = (uint8_t)(addr >> 8);
    for (uint32_t i = 0; i < n; i++) {
        blk[2 + i] = d[i];
        sum += d[i];
    }
    if (bq_write(0x3E, blk, 2 + n))
        return -1;
    uint8_t tail[2] = {(uint8_t)~sum, (uint8_t)(n + 4)};
    if (bq_write(0x60, tail, 2))
        return -1;
    delay_us(2000);
    return 0;
}

// Same rule as the application (bq_reg2_on): read REG12 Config, keep the
// REG1 bits (MCU supply), set REG2 = 3.3 V + enable. If REG12 Config can't be
// read or REG1 is not enabled, touch nothing.
static int
bq_reg2_on(void)
{
    uint8_t r12;
    if (dm_read(0x9236, &r12, 1))
        return -1;
    if (!(r12 & 0x01u))
        return -2;
    uint8_t v = (uint8_t)((r12 & 0x0Fu) | 0xD0u);
    if (subcmd_write(0x0098, &v, 1))           // REG12_CONTROL
        return -1;
    delay_us(20000);                           // let REG2 and the transceiver settle
    return 0;
}

/****************************************************************
 * Hooks
 ****************************************************************/

// Earliest point: transceiver to normal mode, keep the watchdog quiet
void
bms_board_init(void)
{
    iwdg_kick();
    RCC->AHB2ENR |= RCC_AHB2ENR_GPIOAEN;
    (void)RCC->AHB2ENR;
    GPIOA->BSRR = 1u << (4 + 16);                                 // PA4 low
    GPIOA->OTYPER &= ~(1u << 4);
    GPIOA->MODER = (GPIOA->MODER & ~(3u << 8)) | (1u << 8);       // output
}
DECL_INIT(bms_board_init);

// REG2 runs from a task so that the timer (udelay base) is already set up.
// Tried up to 5 times; with a working BQ the first try succeeds (~30 ms).
static uint8_t reg2_done;

void
bms_board_task(void)
{
    iwdg_kick();
    if (reg2_done)
        return;
    reg2_done = 1;
    i2c_init();
    for (int i = 0; i < 5; i++) {
        int r = bq_reg2_on();
        if (r == 0 || r == -2)
            break;
        delay_us(20000);
    }
}
DECL_TASK(bms_board_task);
