/*
 * Host-side stand-in for the STM32 project's main.h.
 *
 * m_dma_uart.c only touches hardware through pointers stored in the handle
 * (h->Instance, h->rxdma, h->txdma), so tests point those at plain structs in
 * RAM. This header provides just the register typedefs, bit masks and HAL
 * prototypes that m_dma_uart.c uses. Layouts and bit values mirror
 * stm32g431xx.h so register field names line up with the real target.
 */
#ifndef TEST_SUPPORT_MAIN_H_
#define TEST_SUPPORT_MAIN_H_

#include <stdint.h>
#include <stddef.h>

#define __IO volatile

typedef struct
{
	__IO uint32_t CR1;
	__IO uint32_t CR2;
	__IO uint32_t CR3;
	__IO uint32_t BRR;
	__IO uint32_t GTPR;
	__IO uint32_t RTOR;
	__IO uint32_t RQR;
	__IO uint32_t ISR;
	__IO uint32_t ICR;
	__IO uint32_t RDR;
	__IO uint32_t TDR;
	__IO uint32_t PRESC;
} USART_TypeDef;

typedef struct
{
	__IO uint32_t CCR;
	__IO uint32_t CNDTR;
	__IO uint32_t CPAR;
	__IO uint32_t CMAR;
} DMA_Channel_TypeDef;

typedef struct
{
	__IO uint32_t ISR;
	__IO uint32_t IFCR;
} DMA_TypeDef;

typedef struct
{
	__IO uint32_t MODER;
	__IO uint32_t OTYPER;
	__IO uint32_t OSPEEDR;
	__IO uint32_t PUPDR;
	__IO uint32_t IDR;
	__IO uint32_t ODR;
	__IO uint32_t BSRR;
	__IO uint32_t LCKR;
	__IO uint32_t AFR[2];
	__IO uint32_t BRR;
} GPIO_TypeDef;

/* USART bits (stm32g431xx.h) */
#define USART_CR1_RE		(1UL << 2)
#define USART_CR1_TE		(1UL << 3)
#define USART_CR1_RXNEIE	(1UL << 5)
#define USART_CR1_TCIE		(1UL << 6)
#define USART_CR3_DMAR		(1UL << 6)
#define USART_CR3_DMAT		(1UL << 7)
#define USART_ISR_TC		(1UL << 6)

/* DMA bits (stm32g431xx.h) */
#define DMA_CCR_EN			(1UL << 0)
#define DMA_CCR_TCIE		(1UL << 1)
#define DMA_CCR_CIRC		(1UL << 5)
#define DMA_ISR_GIF1		(1UL << 0)

/* HAL GPIO */
typedef enum
{
	GPIO_PIN_RESET = 0U,
	GPIO_PIN_SET
} GPIO_PinState;

void HAL_GPIO_WritePin(GPIO_TypeDef * GPIOx, uint16_t GPIO_Pin, GPIO_PinState PinState);

#endif /* TEST_SUPPORT_MAIN_H_ */
