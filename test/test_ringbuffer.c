#include "unity.h"
#include "m_dma_uart.h"
#include "cobs.h"		/* Ceedling links a source only if the test includes its header directly */
#include "fake_hal.h"	/* links test/support/fake_hal.c: recording HAL_GPIO_WritePin */
#include <string.h>

#define RX_SIZE 64
#define DEC_SIZE 64
#define TX_SIZE 64

/* Fake peripherals: plain structs in RAM that the handle points at */
static USART_TypeDef fake_usart;
static DMA_Channel_TypeDef fake_rxdma;
static DMA_Channel_TypeDef fake_txdma;

static unsigned char rx_mem[RX_SIZE];
static unsigned char rx_decoded_mem[DEC_SIZE];
static unsigned char tx_mem[TX_SIZE];

static dma_uart_t m_huart;
static size_t dma_head;	/* where the simulated DMA writes next */

size_t get_head(dma_uart_t * h)
{
	return (h->rx_mem.size - (size_t)h->rxdma->CNDTR);
}

/* Simulate the RX DMA receiving bytes: write into the ring and count CNDTR down, wrapping like circular mode */
static void dma_receive(const unsigned char byte)
{
	rx_mem[dma_head++] = byte;
	if(dma_head == RX_SIZE)
	{
		dma_head = 0;
	}
	fake_rxdma.CNDTR = (uint32_t)(RX_SIZE - dma_head);
}

void setUp(void)
{
	memset(&fake_usart, 0, sizeof(fake_usart));
	memset(&fake_rxdma, 0, sizeof(fake_rxdma));
	memset(&fake_txdma, 0, sizeof(fake_txdma));
	memset(rx_mem, 0xAA, sizeof(rx_mem));	/* non-zero fill so stale bytes never look like delimiters */
	memset(rx_decoded_mem, 0, sizeof(rx_decoded_mem));
	memset(tx_mem, 0, sizeof(tx_mem));
	memset(&m_huart, 0, sizeof(m_huart));
	fake_hal_reset();
	dma_head = 0;

	TEST_ASSERT_EQUAL_INT(0, init_dma_uart(&m_huart, &fake_usart, &fake_rxdma, &fake_txdma,
			rx_mem, sizeof(rx_mem),
			rx_decoded_mem, sizeof(rx_decoded_mem),
			tx_mem, sizeof(tx_mem)));
}

void tearDown(void)
{
}

void test_init_arms_circular_rx_dma(void)
{
	TEST_ASSERT_EQUAL_UINT32(RX_SIZE, fake_rxdma.CNDTR);
	TEST_ASSERT_BITS_HIGH(DMA_CCR_EN | DMA_CCR_CIRC, fake_rxdma.CCR);	//basic test for init state that this code depends on. INCOMPLETE
}

void test_drain_empty_ring_finds_no_frame(void)
{
	dma_uart_t * h = &m_huart;
	for(int i = 0; i < 3; i++)
	{
		dma_receive(0);
	}
	size_t head = (h->rx_mem.size - (size_t)h->rxdma->CNDTR);
	TEST_ASSERT_EQUAL(3, head);
	h->rxdma->CNDTR = RX_SIZE;
	h->tail = 0;
	TEST_ASSERT_EQUAL_INT(NO_FRAME_FOUND_UART, m_uart_drain_cobs_decode(h));
}

/*
*/
void test_drain_decodes_single_frame(void)
{
	const unsigned char frame[] = {0x03, 0x11, 0x22, 0x00};	/* COBS encoding of {0x11, 0x22} */
	const unsigned char expected[] = {0x11, 0x22};
	for(int i = 0; i < sizeof(frame); i++)
	{
		dma_receive(frame[i]);
	}

	TEST_ASSERT_EQUAL_INT(SUCCESS_UART, m_uart_drain_cobs_decode(&m_huart));
	TEST_ASSERT_EQUAL_size_t(sizeof(expected), m_huart.rx_decoded.length);
	TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, m_huart.rx_decoded.buf, sizeof(expected));
	TEST_ASSERT_EQUAL_size_t(sizeof(frame), m_huart.tail);
}

/*dma fills with a huge frame with no delimiter anywhere*/
void test_overrun(void)
{
	TEST_ASSERT_EQUAL(RX_SIZE, m_huart.rxdma->CNDTR);
	TEST_ASSERT_EQUAL(0, m_huart.tail);	//setup enforces tail = 0
	for(int i = 0; i < RX_SIZE+5; i++)
	{
		dma_receive(1);
	}	//clobbered, with no delimiter (mid huge frame of 1's). We must not recover data, and must not desync by more than 1 valid frame 
	//next valid frame WILL be dysynchronized because h->tail won't update to clear the junk, and will be stuck wherever the last frame was.
	//so cobs fails, but that delimiter find will be what clears the junk and sets you up for the next valid frame.
	int rc = m_uart_drain_cobs_decode(&m_huart);
	TEST_ASSERT_EQUAL(NO_FRAME_FOUND_UART, rc);
	TEST_ASSERT_EQUAL(0, m_huart.tail);	//setup enforces tail = 0
	dma_receive(0);
	
	TEST_ASSERT_EQUAL(6, get_head(&m_huart));
	rc = m_uart_drain_cobs_decode(&m_huart);
	TEST_ASSERT_EQUAL(SUCCESS_UART, rc);
	TEST_ASSERT_EQUAL(4, m_huart.rx_decoded.length);
}

void test_advance_dma_after_drain(void)
{

}

void test_wrap(void)
{
	for(int i = 0; i < RX_SIZE-5; i++)
	{
		dma_receive(1);
	}	//clobbered, with no delimiter (mid huge frame of 1's). We must not recover data, and must not desync by more than 1 valid frame 
	dma_receive(0);
	
	//setup. includes some basic coverage implicitly (confirming rx decode alias length assignment and wrapping behavior of the support handler)
	TEST_ASSERT_EQUAL(RX_SIZE-5+1, get_head(&m_huart));
	int rc = m_uart_drain_cobs_decode(&m_huart);
	// dma_receive(1);
	TEST_ASSERT_EQUAL(0, rc);
	TEST_ASSERT_EQUAL(m_huart.rx_decoded.length, m_huart.rx_decode_alias.len);
	TEST_ASSERT_EQUAL(RX_SIZE-5+1-2, m_huart.rx_decoded.length);
	TEST_ASSERT_EQUAL(m_huart.tail, get_head(&m_huart));
	
	//emulate parser coming in and clearing lengths as a 'handled' signal
	m_huart.rx_decoded.length= 0;
	m_huart.rx_decode_alias.len = 0;
	
	
	//real test. this causes us to wrap by...6 bytes?
	char msg[] = "Hello World\n";
	unsigned char txmsg[64] = {};
	int len = snprintf(txmsg, sizeof(txmsg), "%s", msg);
	cobs_buf_t cbtx = {
		.buf = txmsg,
		.size = sizeof(txmsg),
		.length = len,
		.encoded_state = COBS_DECODED
	};
	rc = cobs_encode_single_buffer(&cbtx);
	TEST_ASSERT_EQUAL(0,rc);
	for(int i = 0; i < cbtx.length; i++)
	{
		dma_receive(cbtx.buf[i]);
	}


	printf("head: %d, tail: %d\n",get_head(&m_huart), m_huart.tail);
	rc = m_uart_drain_cobs_decode(&m_huart);
	TEST_ASSERT_EQUAL(0, rc);
	TEST_ASSERT_EQUAL(strlen(msg), m_huart.rx_decoded.length);
	TEST_ASSERT_EQUAL_UINT8_ARRAY(msg, m_huart.rx_decoded.buf, strlen(msg));
}


void test_frame_with_lastbyte_as_delimiter(void)
{
	unsigned char msg[64] = {};
	for(int i = 0; i < 62; i++)
	{
		msg[i] = i+1;
	}
	cobs_buf_t cb = {
		.buf = msg,
		.length = 62,
		.size = sizeof(msg)
	};
	int rc = cobs_encode_single_buffer(&cb);
	TEST_ASSERT_EQUAL(0,rc);
	TEST_ASSERT_EQUAL(64, cb.length);

	for(int i = 0; i < cb.length; i++)
	{
		dma_receive(cb.buf[i]);
	}
	rc = m_uart_drain_cobs_decode(&m_huart);
	// TEST_ASSERT_EQUAL(0, rc);
	// TEST_ASSERT_EQUAL(62, m_huart.rx_decoded.length);


}


//test case: the drain function is called after every single byte is loaded. Does the logic still hold? (possibly not!)
void test_poll_every_byte(void)
{
	
}

