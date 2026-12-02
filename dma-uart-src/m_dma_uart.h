/*
 * m_uart.h
 *
 *  Created on: May 17, 2021
 *      Author: Ocanath
 */

#ifndef M_DMA_UART_H_
#define M_DMA_UART_H_
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include "main.h"
#include "cobs.h"
 #include "dartt.h"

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

	cobs_buf_t rx_mem;	//raw data buffer, encoded
	cobs_buf_t rx_decoded;	//cobs unstuffed - decoded buffer

	dartt_buffer_t rx_decode_alias;	//dartt buffer alias for decoded buffer
	payload_layer_msg_t rx_pld_msg;	//dartt helper structure

	/* RX handoff (ISR producer -> main consumer). Single slot, ownership-based:
	 *  - rx_frame_ready == false: ISR owns rx_decoded / rx_decode_alias and may write them.
	 *  - rx_frame_ready == true:  main owns them. ISR must not touch them; a frame arriving now is dropped
	 *                             and counted in rx_overrun_count.
	 * Only the ISR sets the flag; only main clears it (via m_uart_rx_frame_release). */
	atomic_bool rx_frame_ready;
	volatile uint32_t rx_overrun_count;	//frames dropped because main hadn't released the previous one (ISR-written only)
	volatile uint32_t rx_decode_err_count;	//frames that failed COBS decode (ISR-written only)


	cobs_buf_t tx_mem;	//raw data buffer - encoded
	dartt_buffer_t tx_buf_alias;	//dartt data buffer - unencoded. encoding invalidates this buffer due to referring to the same memory, so be sure to invalidate by setting this len=0 after an encode.
}dma_uart_t;

enum {ERROR_UART_BAD_INPUT = -1, SUCCESS_UART = 0};


void m_uart_it_handler(dma_uart_t * h);
void m_uart_tx_start(dma_uart_t * h, uint8_t * buf, int size);
void m_uart_rxdma_handler(DMA_TypeDef * dma, uint32_t channel_index);
void m_uart_txdma_handler(DMA_TypeDef * dma, uint32_t channel_index);
void m_uart_enable_rx_interrupt(dma_uart_t * h);
void m_uart_disable_rx_interrupt(dma_uart_t * h);
int m_uart_dma_transmit(dma_uart_t * h);
uint32_t m_uart_bytes_to_send(dma_uart_t * h);

/* Main-thread side of the RX handoff.
 * Usage:
 *   if(m_uart_rx_frame_available(h)) {
 *       ... parse h->rx_decode_alias / h->rx_decoded (ISR will not modify them) ...
 *       m_uart_rx_frame_release(h);	//must be called when done, or all further frames are dropped
 *   }
 */
static inline bool m_uart_rx_frame_available(dma_uart_t * h)
{
	return atomic_load_explicit(&h->rx_frame_ready, memory_order_acquire);
}

static inline void m_uart_rx_frame_release(dma_uart_t * h)
{
	h->rx_decoded.length = 0;
	h->rx_decode_alias.len = 0;
	atomic_store_explicit(&h->rx_frame_ready, false, memory_order_release);
}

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

#endif /* M_UART_H_ */
