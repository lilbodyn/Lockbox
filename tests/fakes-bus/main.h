#ifndef LOCKBOX_HOST_BUS_MAIN_H
#define LOCKBOX_HOST_BUS_MAIN_H
/* Real HAL/CMSIS declarations; only peripheral side effects are test doubles. */
#include "../../firmware/Core/Inc/main.h"
uint32_t fake_read_isr(void);
uint32_t fake_read_rxdr(void);
uint32_t fake_read_cr2(void);
void fake_write_cr2(uint32_t);
void fake_write_icr(uint32_t);
void fake_write_txdr(uint32_t);
uint32_t fake_systick_val(void);
uint32_t fake_systick_load(void);
void fake_register_request(uint8_t, uint8_t, size_t);
#endif
