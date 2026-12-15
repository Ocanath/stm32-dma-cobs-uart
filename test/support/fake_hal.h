/*
 * Recording fakes for the HAL calls m_dma_uart.c makes.
 * Include this from a test to link fake_hal.c and inspect the recorded calls.
 */
#ifndef TEST_SUPPORT_FAKE_HAL_H_
#define TEST_SUPPORT_FAKE_HAL_H_

#include "main.h"

typedef struct
{
	int call_count;
	GPIO_TypeDef * last_port;
	uint16_t last_pin;
	GPIO_PinState last_state;
} fake_gpio_write_t;

extern fake_gpio_write_t fake_gpio_write;

void fake_hal_reset(void);

#endif /* TEST_SUPPORT_FAKE_HAL_H_ */
