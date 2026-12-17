/*
 * m_uart.c
 *
 *  Created on: May 17, 2021
 *      Author: Ocanath
 */
#include "m_dma_uart.h"
// #include "uart_buffers.h"
// #include "dartt_mctl_params.h"

/* Flag to clear ALL uart-associated interrupt requests, without clobbering reserved bits
 * (1 << 20) | (1 << 17) | (1 << 12) | (1 << 11) | (1 << 9) | (1 << 8) | (1 << 7) | (1 << 6) | (1 << 4) | (1 << 3) | (1 << 2) | (1 << 1) | (1 << 0)
 */
#define ICR_CLEAR_ALL	0x00121BDF

/*ISR bits*/
#define RXNE_BIT 	(1 << 5)
#define TXE_BIT		(1 << 7)
#define IDLE_BIT	(1 << 4)

/*CR1 bits*/
#define TXEIE		(1 << 7)

#ifndef USART_CR1_RXNEIE
#define USART_CR1_RXNEIE  (1 << 5)
#endif



/**/
void m_uart_start_interrupts(dma_uart_t * h)
{
//	h->Instance->CR1 |= (1 << 5) | (1 << 7) | (1 << 2) | (1 << 3);       //enable rxneie, txeie, RE and TE
//	h->Instance->CR1 &= ~(1 << 7);       //disable TX interrupt
//	h->Instance->CR1 |= (1 << 4);        //enable IDLE interrupt


	/*TODO: Enable TCIE if and only if RS485 is active.
	 * This is a contract change. Must assert RS485 mode before calling init
	 * */
	//setup interrupts and UART config
	h->Instance->CR1 |= USART_CR1_RE | USART_CR1_TE | USART_CR1_TCIE;
	h->Instance->CR3 |= USART_CR3_DMAR;
	h->Instance->CR3 |= USART_CR3_DMAT;

	//setup rxdma
	h->rxdma->CCR &= ~DMA_CCR_EN;	//disable dma (will often already be disabled. Necessary for writing to CNTR, etc.
	h->rxdma->CCR |= DMA_CCR_CIRC;
	h->rxdma->CNDTR = h->rx_mem.size;
	h->rxdma->CPAR = (uint32_t)(&h->Instance->RDR);
	h->rxdma->CMAR = (uint32_t)(&h->rx_mem.buf[0]);
	h->rxdma->CCR |= DMA_CCR_TCIE;
	h->rxdma->CCR |= DMA_CCR_EN;

	//setup txdma
	h->txdma->CCR &= ~DMA_CCR_EN;	//disable the dma for writing configuration info
	h->txdma->CNDTR = 0;
	h->txdma->CPAR = (uint32_t)(&h->Instance->TDR);
	h->txdma->CMAR = (uint32_t)(&h->tx_mem.buf[0]);
	h->txdma->CCR |= DMA_CCR_TCIE;	//enable transfer complete interrupt (and just tc interrupt - no others)
	h->txdma->CCR |= DMA_CCR_EN;	//re-enable the dma

}

/*
 * Assign memory aliases and initalize interrupts
 */
int init_dma_uart(dma_uart_t * h,
		USART_TypeDef * Instance,
		DMA_Channel_TypeDef * rxdma,
		DMA_Channel_TypeDef * txdma,
		unsigned char * rx_encoded_mem,
		size_t rx_encoded_mem_size,
		unsigned char * rx_decoded_mem,
		size_t rx_decoded_mem_size,
		unsigned char * tx_mem,
		size_t tx_mem_size)
{
	if(h == NULL ||
		Instance == NULL ||
		rxdma == NULL ||
		txdma == NULL ||
		rx_encoded_mem == NULL ||
		rx_decoded_mem == NULL ||
		tx_mem == NULL)
	{
		return -1;
	}
	h->Instance = Instance;
	h->rxdma = rxdma;
	h->txdma = txdma;
	h->rx_mem = (cobs_buf_t){
		.buf = rx_encoded_mem,
		.size =  rx_encoded_mem_size,
		.length = 0,
		.encoded_state = COBS_ENCODED
	};
	h->rx_decoded = (cobs_buf_t){
			.buf = rx_decoded_mem,
			.size = rx_decoded_mem_size,
			.length = 0,
			.encoded_state = COBS_DECODED
	};
	h->rx_decode_alias = (dartt_buffer_t){
			.buf = rx_decoded_mem,
			.size = rx_decoded_mem_size,
			.len = 0
	};
	h->rx_pld_msg = (payload_layer_msg_t){};
	h->tx_mem = (cobs_buf_t){
			.buf = tx_mem,//gl_tx_mem,
			.size = tx_mem_size,
			.length = 0,
			.encoded_state = COBS_DECODED
	};
	h->tx_buf_alias = (dartt_buffer_t){
			.buf = tx_mem,
			.size = tx_mem_size,
			.len = 0
	};
	m_uart_start_interrupts(h);
	h->de_port = NULL;//sentinel pointer value
	h->de_pin = 0;
	h->tail = 0;
	return 0;
}

/*
 * Baremetal uart handler.
 *
 * Note on RS485:
 * 	Arbitration likely requires IDLE line based response triggering for fast peripherals.
 * 	I.e. in the current setup, when 485 is active (i.e. non-null DE sentinel - may want a better mode signal than that)
 * 	a fast as hell MCU will start issuing a reply before one idle character has elapsed to conclude the frame for a MODBUS or similar.
 *	Not a problem on UART because there's no bus arbitration to contend with - but if the controller is too slow to release DE, you have a
 *	collision.
 *
 *	This was an issue on the Ability Hand. Wasn't an issue on the encoders, interestingly enough, but that was probably by a hair
 *	due to the slower MCU.
 *
 *
 *	The drain_decode design implements a FIFO
 *
 *
 * */
void m_uart_it_handler(dma_uart_t * h)
{
//	uint16_t rdr = (uint16_t)h->Instance->RDR;	//read RDR, thus clearing the associated interrupt flag
//	if(rdr == 0)	//rxne will always be zero, because the DMA clears the FIFO. That means we don't care about the state of that bit - we only need to check RDR, or alternatively the most recent value in DMA memory
//	{
//		h->rx_mem.length = (h->rx_mem.size - (size_t)h->rxdma->CNDTR);	//load length based on dma register status. It counts down so we just reverse it from the known transfer size
//		//reset the dma pointer back to zero. we received a COBS frame, so everything preceeding is irrelevant.
//		h->rxdma->CCR &= ~DMA_CCR_EN;
//		h->rxdma->CNDTR = h->rx_mem.size;	//may need to frame disable/enable
//		h->rxdma->CCR |= DMA_CCR_EN;
//		cobs_decode(&h->rx_mem, &h->rx_decoded);
//		h->rx_decode_alias.len = h->rx_decoded.length; //dumb, but we have to copy the length because we have a dartt buffer and cobs buffer. Should really do something to unify these..
//	}

	if(h->de_port != NULL)
	{
		uint32_t isr = h->Instance->ISR;
		uint32_t tc = isr & USART_ISR_TC;
		if(tc)
		{
			HAL_GPIO_WritePin(h->de_port, h->de_pin, 0);
		}
	}

	h->Instance->ICR |=  ICR_CLEAR_ALL;	//clear all remaining interrupt flags to avoid a storm
}


//read dma interface for how many bytes to send remain
uint32_t m_uart_bytes_to_send(dma_uart_t * h)
{
	return h->txdma->CNDTR;
}

/*
Helper function to pop a whole frame. 
*/
static void pop_frame(dma_uart_t * h, size_t delimiter_index)
{
	if(h == NULL)
	{
		return; 
	}

	//pop the frame before you return. there's a delimiter, so we have to clear it out, no matter what.
	delimiter_index++;
	if(delimiter_index == h->rx_mem.size)	//wrap before assignment
	{
		delimiter_index = 0;
	}
	//regardless of cobs success or failure, locating a delimiter means we have to pop the whole frame by assigning h->tail to the current tail
	h->tail = delimiter_index;		//this effectively pops the whole frame off at once, with cheaper circular buffer logic (equality instead of division via modulo)
}

/**
 * Folded up logic:
 * Treat the DMA like a FIFO buffer of messages.
 * 
 * The head is set by hardware (CNDTR) and is snapshotted at the beginning of the program. CNDTR is not referenced later in the function to avoid desync/errors.
 * the tail is set by software. It marks 
 * 
 * It is absolutely possible to implement the reverse functionality of a LIFO or stack
 * 
 * 
 * Usage:
 * 
 * This function is called once per loop iteration. On a hit, the decode buffer length will be nonzero.
 * This is when the frame parser kicks in.
 * 
 */
int m_uart_drain_cobs_decode(dma_uart_t * h)
{
	if(h == NULL)
	{
		return ERROR_UART_BAD_INPUT;
	}

	size_t cndtr = (size_t)h->rxdma->CNDTR;
	if(cndtr == 0)
	{
		return NO_FRAME_FOUND_UART;	//hang guard; impossible to reach, but only with properly configured hardware.
	}
	size_t head = h->rx_mem.size - cndtr;
	size_t start_tail = h->tail;
	size_t tail = h->tail;
	for(; tail != head; )
	{
		if(h->rx_mem.buf[tail] == 0)
		{
			pop_frame(h, tail);	//always just pop the frame via h->tail immediately once delimiter is found

			//From here, there are two cases to contend with:
			//tail < head, in which case you can decode directly
			//tail > head, i.e. you wrapped around, in which case you have to copy *wrapped* into the decode buffer and then decode in place
			if(start_tail < head)
			{
				//delimiter
				cobs_buf_t encoded = {
						.buf = &(h->rx_mem.buf[start_tail]),
						.length = (tail - start_tail) + 1,
						.size = h->rx_mem.size - start_tail,
						.encoded_state = COBS_ENCODED
				};
				int rc = cobs_decode(&encoded, &h->rx_decoded);
				h->rx_decode_alias.len = h->rx_decoded.length;				
				if(rc != COBS_SUCCESS)
				{
					h->rx_decoded.length = 0;
					h->rx_decode_alias.len = h->rx_decoded.length;				
					return ERROR_DECODE;
				}
				
			}
			else
			{
				//copy the unwrapped frame to decoded buffer
				h->rx_decoded.length = 0;
				for(size_t i = start_tail; i != tail; )
				{
					if(h->rx_decoded.length == h->rx_decoded.size)
					{
						//pop the frame before you return. there's a delimiter, so we have to clear it out, no matter what.
						h->rx_decoded.length = 0;	//more bookkeeping: clear the decode length so the corrupted frame isn't collected by the loop
						return ERROR_MEMORY_OVERRUN;
					}
					h->rx_decoded.buf[h->rx_decoded.length++] = h->rx_mem.buf[i];
					
					i++;
					if(i == h->rx_mem.size)
					{
						i = 0;
					}
				}
				//then decode in place
				int rc = cobs_decode(&h->rx_decoded, &h->rx_decoded);
				h->rx_decode_alias.len = h->rx_decoded.length;
				if(rc != COBS_SUCCESS)
				{
					h->rx_decoded.length = 0;
					h->rx_decode_alias.len = h->rx_decoded.length;				
					return ERROR_DECODE;
				}
			}

			
			//we need to do something to indicate to the software that a frame was found.
			//I think that signal is h->rx_decoded.length?
			//and the downstream handler has to zero that out once handled.
			//but also, we have to exit this function once a frame was found. Preserving tail via h->tail means the next pass will pick up where we left off
			return SUCCESS_UART;
		}


		tail++;
		if(tail == h->rx_mem.size)
		{
			tail = 0;
		}
	}
	return NO_FRAME_FOUND_UART;
}

/**
 * DMA Transmit function.
 * Load pointers to memory, length, and enable it
 */
int m_uart_dma_transmit(dma_uart_t * h)
{
	if(h == NULL)
	{
		return ERROR_UART_BAD_INPUT;
	}
	if(h->tx_mem.buf == NULL)
	{
		return ERROR_UART_BAD_INPUT;
	}
	if(h->de_port != NULL)
	{
		HAL_GPIO_WritePin(h->de_port, h->de_pin, 1);
	}
	h->txdma->CCR &= ~DMA_CCR_EN;
	h->txdma->CMAR = (uint32_t)(&h->tx_mem.buf[0]);	//ensure pointer is updated. tx_mem.buf might have changed.
	h->txdma->CNDTR = h->tx_mem.length;	//ensure length is loaded - might have changed.
	h->txdma->CCR |= DMA_CCR_EN;
	return SUCCESS_UART;
}


/*m_uart receive dma handler*/
void m_uart_rxdma_handler(DMA_TypeDef * dma, uint32_t channel_index)
{
	dma->IFCR = ((uint32_t)DMA_ISR_GIF1 << (channel_index & 0x1FU));	//global per-channel interrupt clear
}

/*m_uart transmit dma handler*/
void m_uart_txdma_handler(DMA_TypeDef * dma, uint32_t channel_index)
{
	dma->IFCR = ((uint32_t)DMA_ISR_GIF1 << (channel_index & 0x1FU));	//global per-channel interrupt clear
}

