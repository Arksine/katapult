#ifndef __STM32_FLASH_H
#define __STM32_FLASH_H

#include <stdint.h>
#include "autoconf.h" // STM32_RESERVE_FLASH_FLAG

int flash_write_block(uint32_t block_address, uint32_t *data);
int flash_complete(void);

#if CONFIG_STM32_RESERVE_FLASH_FLAG
/* Flash complete flag — reserved page immediately before the application
 * start (CONFIG_STM32_RESERVE_FLASH_FLAG, see armcm_link.lds.S).
 * Erased (0xFF, the default and also the post-success state) = trust the app.
 * Not erased (arbitrary magic value written) = a flash session is in progress; bootloader stays indefinitely.
 */
void flash_flag_mark_complete(void);
void flash_flag_mark_in_progress(void);
int flash_flag_check(void);
#endif

#endif
