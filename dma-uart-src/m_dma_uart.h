/*
 * m_uart.h
 *
 *  Created on: May 17, 2021
 *      Author: Ocanath
 */

#ifndef M_DMA_UART_H_
#define M_DMA_UART_H_
#include "main.h"
#include "cobs.h"
#include "dartt.h"
#include "stdbool.h"

/*The following structure is used to implement
 * the baremetal interrupt handler. The actual
 * handler should be populated with the handler function and a unique instance
 * of the uart_it_t structure.
 *
 *
 * */
typedef struct dma_uart_t
{
	USART_TypeDef * Instance;
	DMA_Channel_TypeDef * rxdma;
	DMA_Channel_TypeDef * txdma;

	GPIO_TypeDef * de_port;
	uint16_t de_pin;

	size_t tail;	//superloop maintained. This is how we keep track of the data we've already consumed.

	cobs_buf_t rx_mem;	//raw data buffer, encoded
	cobs_buf_t rx_decoded;	//cobs unstuffed - decoded buffer

	dartt_buffer_t rx_decode_alias;	//dartt buffer alias for decoded buffer
	payload_layer_msg_t rx_pld_msg;	//dartt helper structure


	cobs_buf_t tx_mem;	//raw data buffer - encoded
	dartt_buffer_t tx_buf_alias;	//dartt data buffer - unencoded. encoding invalidates this buffer due to referring to the same memory, so be sure to invalidate by setting this len=0 after an encode.
}dma_uart_t;

enum {ERROR_DECODE = -4, ERROR_MEMORY_OVERRUN = -3, ERROR_DMA_RING_EMPTY = -2, ERROR_UART_BAD_INPUT = -1, SUCCESS_UART = 0, NO_FRAME_FOUND_UART = 1};


void m_uart_it_handler(dma_uart_t * h);
void m_uart_tx_start(dma_uart_t * h, uint8_t * buf, int size);
void m_uart_rxdma_handler(DMA_TypeDef * dma, uint32_t channel_index);
void m_uart_txdma_handler(DMA_TypeDef * dma, uint32_t channel_index);
int m_uart_dma_transmit(dma_uart_t * h);
uint32_t m_uart_bytes_to_send(dma_uart_t * h);
int m_uart_drain_cobs_decode(dma_uart_t * h);

int init_dma_uart(dma_uart_t * h,
		USART_TypeDef * Instance,
		DMA_Channel_TypeDef * rxdma,
		DMA_Channel_TypeDef * txdma,
		unsigned char * rx_encoded_mem,
		size_t rx_encoded_mem_size,
		unsigned char * rx_decoded_mem,
		size_t rx_decoded_mem_size,
		unsigned char * tx_mem,
		size_t tx_mem_size);

void m_uart_clear_idle(dma_uart_t * h);
bool m_uart_idle_stat(dma_uart_t * h);


#endif /* M_UART_H_ */
