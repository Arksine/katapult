# Fork Changes

This file tracks changes made in this fork on top of upstream
[Katapult](https://github.com/Arksine/katapult), for reference and as a
starting point if/when a change is upstreamed via PR.

## Recover from an interrupted firmware flash

Two related, backward-compatible additions so a failed or interrupted flash
update can't leave the device stuck running (or unable to boot) a corrupted
application.

### 1. Configurable auto-jump timeout

- New Kconfig option `CONFIG_AUTO_JUMP_TIMEOUT_S` (default: 10s).
- Previously, `bootentry_check()` jumped straight to a valid application at
  boot with no window to intervene. It now stays in the bootloader for
  `CONFIG_AUTO_JUMP_TIMEOUT` seconds instead, so the device is reachable for
  flashing without a manual bootloader-entry step, then auto-jumps if
  nothing happens (`auto_jump_task`, `bootentry.c`).
- If a flash session actually starts within that window, the timeout is
  dropped entirely in favor of the existing `CMD_COMPLETE` handshake
  (`complete_task` in `flashcmd.c`) — the bootloader waits for the host's
  explicit completion signal instead of guessing from elapsed time, so
  upload + verification can take as long as needed.

### 2. Flash-completion flag (STM32 only)

- New Kconfig option `CONFIG_STM32_RESERVE_FLASH_FLAG` (default: off), which
  reserves one flash erase-page (`CONFIG_FLASH_FLAG_SIZE`) immediately
  before the application start (`armcm_link.lds.S`). The whole page has to
  be reserved because flash can only be erased a full page at a time (2KB
  here); only the first 4 bytes are ever used for the magic value, the rest
  sits unused.
- `flashcmd.c` erases this flag at the start of a flash session and writes
  a magic value (`stm32/flash.c: flash_flag_*`) only after a fully
  successful transfer.
- `bootentry_check()` now also requires this flag before treating the
  application as bootable — if a flash session gets interrupted (power
  loss, dropped connection), the flag is absent, so the bootloader stays
  resident instead of jumping into a partially-written application.
- Fully opt-in: `CONFIG_STM32_RESERVE_FLASH_FLAG` defaults to `no`, which compiles  the feature out completely (no layout or behavior change) unless a board
  enables `CONFIG_STM32_RESERVE_FLASH_FLAG`.

### Files changed
- `src/Kconfig`, `src/stm32/Kconfig` — new options.
- `src/bootentry.c` — auto-jump task, flag-check gating.
- `src/flashcmd.c` — erase/write the flag around a flash session.
- `src/stm32/flash.c`, `src/stm32/flash.h` — flag erase/write/check.
- `src/generic/armcm_link.lds.S` — reserved memory region + linker symbols.

## Nomadic BMS_balancer board support (rev B)

Opt-in board init for the 6S BMS (STM32G431 + BQ7694202 + TCAN3414), where the
pack is sealed and CAN through the XT90 is the only access.

- New Kconfig option `CONFIG_NOMADIC_BMS_BOARD` (default: off, STM32G431 only).
- `src/stm32/bms_board.c`:
  - init: drives **PA4 low** (TCAN3414 STB -> normal mode; STB has an internal
    pull-up and the board has no pull-down fitted).
  - first task run: switches **BQ REG2 on** over I2C2 (PA8 SDA / PA9 SCL, BQ
    address 0x08, CRC on). REG2 supplies the CAN transceiver and is off after a
    BQ power-on reset; before this only the application switched it on, so a pack
    with a missing or broken application could not be reached. Same rule as the
    application: read REG12 Config (0x9236), keep the REG1 bits (MCU supply), set
    REG2 3.3 V + enable via REG12_CONTROL (0x0098); touch nothing if the read fails
    or REG1 is not enabled. Up to 5 tries, ~30 ms when the BQ answers.
  - every task run: **kicks the IWDG**. The application starts a 4 s IWDG, which
    keeps running after the reset into the bootloader and cannot be stopped; a
    long CAN flash would otherwise be cut by a watchdog reset. Writing the reload
    key is harmless when the IWDG is not running.
- `src/stm32/bms_minilibc.c`: byte-loop memcpy/memmove/memset/memcmp. The
  newlib-nano in Ubuntu's arm-none-eabi 13.2 is speed-optimised (~800 bytes more)
  and the image would no longer fit below the flash-flag page at 0x08001800.
  Result: 4492 bytes.
- `configs/nomadic_bms_balancer_revB.config`: the full build config (team BMS
  config, auto-jump 2 s so the FETs are not delayed at pack connect, LED off).

Build: `make KCONFIG_CONFIG=configs/nomadic_bms_balancer_revB.config`
