#include "fake_hal.h"
#include <string.h>

fake_gpio_write_t fake_gpio_write;

void fake_hal_reset(void)
{
	memset(&fake_gpio_write, 0, sizeof(fake_gpio_write));
}

void HAL_GPIO_WritePin(GPIO_TypeDef * GPIOx, uint16_t GPIO_Pin, GPIO_PinState PinState)
{
	fake_gpio_write.call_count++;
	fake_gpio_write.last_port = GPIOx;
	fake_gpio_write.last_pin = GPIO_Pin;
	fake_gpio_write.last_state = PinState;
}
