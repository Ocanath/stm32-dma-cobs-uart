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


/* ---------------------------------------------------------------------------
 * Helpers for the ring-buffer edge-case tests below
 * ------------------------------------------------------------------------- */

/* COBS-encode payload into out (delimiter included). Returns the encoded length. */
static size_t encode_frame(const unsigned char * payload, size_t n, unsigned char * out, size_t out_size)
{
	TEST_ASSERT_TRUE_MESSAGE(n + 2 <= out_size, "encode_frame: output buffer too small");
	memcpy(out, payload, n);
	cobs_buf_t cb = {
		.buf = out,
		.size = out_size,
		.length = n,
		.encoded_state = COBS_DECODED
	};
	TEST_ASSERT_EQUAL_INT(COBS_SUCCESS, cobs_encode_single_buffer(&cb));
	return cb.length;
}

/* COBS-encode payload and feed every encoded byte to the simulated DMA. Returns the encoded length. */
static size_t receive_frame(const unsigned char * payload, size_t n)
{
	unsigned char enc[RX_SIZE];
	size_t len = encode_frame(payload, n, enc, sizeof(enc));
	for(size_t i = 0; i < len; i++)
	{
		dma_receive(enc[i]);
	}
	return len;
}

/* Move the ring (DMA head and drain tail together) to position pos, using filler frames of at most
 * 8 bytes each so they also decode into a small decode buffer. Leaves no unread data and clears the decode outputs. */
static void advance_ring_to(size_t pos)
{
	TEST_ASSERT_EQUAL_size_t(dma_head, m_huart.tail);	//precondition: nothing unread
	size_t remaining = (pos + RX_SIZE - dma_head) % RX_SIZE;
	while(remaining > 0)
	{
		size_t k = (remaining > 8) ? 8 : remaining;
		for(size_t i = 0; i < k - 1; i++)
		{
			dma_receive(0x01);	//0x01 0x01 ... 0x00 is valid COBS (decodes to k-2 zeros)
		}
		dma_receive(0x00);
		TEST_ASSERT_EQUAL_INT(SUCCESS_UART, m_uart_drain_cobs_decode(&m_huart));
		remaining -= k;
	}
	TEST_ASSERT_EQUAL_size_t(pos, dma_head);
	TEST_ASSERT_EQUAL_size_t(pos, m_huart.tail);
	m_huart.rx_decoded.length = 0;
	m_huart.rx_decode_alias.len = 0;
}

/* Re-initialise the handle with a smaller decode buffer (the backing array stays DEC_SIZE). Call first in a test. */
static void reinit_with_decode_size(size_t decode_size)
{
	TEST_ASSERT_TRUE(decode_size <= DEC_SIZE);
	TEST_ASSERT_EQUAL_INT(0, init_dma_uart(&m_huart, &fake_usart, &fake_rxdma, &fake_txdma,
			rx_mem, sizeof(rx_mem),
			rx_decoded_mem, decode_size,
			tx_mem, sizeof(tx_mem)));
	dma_head = 0;
}

/* ---------------------------------------------------------------------------
 * Regression tests: wrap-before-compare (bug 1) and the copy-loop overflow
 * ------------------------------------------------------------------------- */

/* Drain is polled after every received byte while a frame crosses the end of the ring.
 * After the byte at index RX_SIZE-1 arrives, head == 0. The old loop compared tail == RX_SIZE against head == 0
 * before wrapping, ran past the head into stale data, and returned a phantom frame. */
void test_poll_every_byte(void)
{
	const unsigned char payload[] = {0x11, 0x22, 0x33, 0x44};
	unsigned char enc[16];
	size_t len = encode_frame(payload, sizeof(payload), enc, sizeof(enc));	//6 bytes: indices 60..63, 0..1
	advance_ring_to(RX_SIZE - 4);

	for(size_t i = 0; i < len; i++)
	{
		dma_receive(enc[i]);
		int rc = m_uart_drain_cobs_decode(&m_huart);
		if(i < len - 1)
		{
			TEST_ASSERT_EQUAL_INT_MESSAGE(NO_FRAME_FOUND_UART, rc, "frame reported before its delimiter arrived");
			TEST_ASSERT_EQUAL_size_t_MESSAGE(RX_SIZE - 4, m_huart.tail, "tail moved before the delimiter arrived");
		}
		else
		{
			TEST_ASSERT_EQUAL_INT(SUCCESS_UART, rc);
			TEST_ASSERT_EQUAL_size_t(sizeof(payload), m_huart.rx_decoded.length);
			TEST_ASSERT_EQUAL_HEX8_ARRAY(payload, m_huart.rx_decoded.buf, sizeof(payload));
			TEST_ASSERT_EQUAL_size_t(2, m_huart.tail);
		}
	}
}

/* A frame whose delimiter is the last byte of the ring, drained before anything else arrives (head == 0).
 * The old copy loop never reached head == 0 and wrote past the end of rx_decoded indefinitely. */
void test_frame_ending_at_last_index_head_zero(void)
{
	const unsigned char payload[] = {0x11, 0x22};
	advance_ring_to(RX_SIZE - 4);
	TEST_ASSERT_EQUAL_size_t(4, receive_frame(payload, sizeof(payload)));	//indices 60..63
	TEST_ASSERT_EQUAL_size_t(0, get_head(&m_huart));

	TEST_ASSERT_EQUAL_INT(SUCCESS_UART, m_uart_drain_cobs_decode(&m_huart));
	TEST_ASSERT_EQUAL_size_t(sizeof(payload), m_huart.rx_decoded.length);
	TEST_ASSERT_EQUAL_HEX8_ARRAY(payload, m_huart.rx_decoded.buf, sizeof(payload));
	TEST_ASSERT_EQUAL_size_t(0, m_huart.tail);
}

/* Consumed frames, then a partial frame that runs to the end of the ring (head == 0).
 * The old loop scanned the previous lap, found an old delimiter, moved tail backwards and replayed an old frame. */
void test_no_phantom_frame_when_partial_reaches_ring_end(void)
{
	const unsigned char f1[] = {0x11, 0x22};
	const unsigned char f2[] = {0x33, 0x44};
	receive_frame(f1, sizeof(f1));	//0..3
	TEST_ASSERT_EQUAL_INT(SUCCESS_UART, m_uart_drain_cobs_decode(&m_huart));
	receive_frame(f2, sizeof(f2));	//4..7
	TEST_ASSERT_EQUAL_INT(SUCCESS_UART, m_uart_drain_cobs_decode(&m_huart));
	TEST_ASSERT_EQUAL_size_t(8, m_huart.tail);

	for(size_t i = 8; i < RX_SIZE; i++)
	{
		dma_receive(0x05);	//partial frame, no delimiter, fills to the end of the ring
	}
	TEST_ASSERT_EQUAL_size_t(0, get_head(&m_huart));

	for(int poll = 0; poll < 3; poll++)
	{
		m_huart.rx_decoded.length = 0;
		TEST_ASSERT_EQUAL_INT(NO_FRAME_FOUND_UART, m_uart_drain_cobs_decode(&m_huart));
		TEST_ASSERT_EQUAL_size_t(8, m_huart.tail);
		TEST_ASSERT_EQUAL_size_t(0, m_huart.rx_decoded.length);
	}
}

/* ---------------------------------------------------------------------------
 * Tests for remaining issues
 * ------------------------------------------------------------------------- */

/* A wrapped frame that fits the decode buffer, followed by part of the next frame.
 * The copy branch must copy only up to the delimiter. Copying up to head pulls in the trailing bytes
 * and spuriously exceeds the decode buffer. */
void test_wrapped_frame_with_trailing_bytes_small_decode_buffer(void)
{
	const unsigned char payload[] = {0x11, 0x22, 0x33, 0x44};
	reinit_with_decode_size(8);
	advance_ring_to(RX_SIZE - 4);
	receive_frame(payload, sizeof(payload));	//60..63, 0..1
	for(int i = 0; i < 10; i++)
	{
		dma_receive(0x05);	//start of the next frame: head = 12
	}

	TEST_ASSERT_EQUAL_INT(SUCCESS_UART, m_uart_drain_cobs_decode(&m_huart));
	TEST_ASSERT_EQUAL_size_t(sizeof(payload), m_huart.rx_decoded.length);
	TEST_ASSERT_EQUAL_HEX8_ARRAY(payload, m_huart.rx_decoded.buf, sizeof(payload));
	TEST_ASSERT_EQUAL_size_t(2, m_huart.tail);
}

/* A wrapped frame too large for the decode buffer must be reported AND popped.
 * If tail is not advanced, every later poll fails on the same frame and the ring stalls permanently. */
void test_oversize_wrapped_frame_is_popped(void)
{
	const unsigned char big[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};	//encodes to 12 bytes
	const unsigned char small[] = {0x11, 0x22};
	reinit_with_decode_size(8);
	advance_ring_to(RX_SIZE - 4);
	receive_frame(big, sizeof(big));		//60..63, 0..7
	receive_frame(small, sizeof(small));	//8..11

	int rc = m_uart_drain_cobs_decode(&m_huart);
	TEST_ASSERT_NOT_EQUAL(SUCCESS_UART, rc);
	TEST_ASSERT_NOT_EQUAL(NO_FRAME_FOUND_UART, rc);
	TEST_ASSERT_EQUAL_size_t_MESSAGE(8, m_huart.tail, "oversize frame was not popped: ring would stall");
	TEST_ASSERT_EQUAL_size_t(0, m_huart.rx_decoded.length);
	TEST_ASSERT_EQUAL_size_t(0, m_huart.rx_decode_alias.len);

	TEST_ASSERT_EQUAL_INT(SUCCESS_UART, m_uart_drain_cobs_decode(&m_huart));
	TEST_ASSERT_EQUAL_HEX8_ARRAY(small, m_huart.rx_decoded.buf, sizeof(small));
	TEST_ASSERT_EQUAL_size_t(12, m_huart.tail);
}

/* A contiguous frame too large for the decode buffer: cobs_decode fails with COBS_ERROR_SIZE.
 * The drain must report the failure and clear the decode outputs, not return SUCCESS_UART with the previous frame's data. */
void test_oversize_contiguous_frame_reports_error(void)
{
	const unsigned char good[] = {0x11, 0x22};
	const unsigned char big[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};	//encodes to 12 bytes
	reinit_with_decode_size(8);
	receive_frame(good, sizeof(good));
	TEST_ASSERT_EQUAL_INT(SUCCESS_UART, m_uart_drain_cobs_decode(&m_huart));
	TEST_ASSERT_EQUAL_size_t(2, m_huart.rx_decoded.length);
	TEST_ASSERT_EQUAL_UINT8_ARRAY(good, m_huart.rx_decoded.buf, 2);

	receive_frame(big, sizeof(big));	//4..15
	int rc = m_uart_drain_cobs_decode(&m_huart);
	TEST_ASSERT_NOT_EQUAL_MESSAGE(SUCCESS_UART, rc, "decode failure reported as success");
	TEST_ASSERT_EQUAL_size_t_MESSAGE(0, m_huart.rx_decoded.length, "stale decode left in rx_decoded");
	TEST_ASSERT_EQUAL_size_t(0, m_huart.rx_decode_alias.len);
	TEST_ASSERT_EQUAL_size_t(16, m_huart.tail);
}

/* A lone 0x00 (empty frame) must be popped without blocking the frame behind it. */
void test_empty_frame_is_popped(void)
{
	const unsigned char payload[] = {0x11, 0x22};
	dma_receive(0x00);
	receive_frame(payload, sizeof(payload));	//1..4

	m_uart_drain_cobs_decode(&m_huart);	//return code for an empty frame is a policy choice; only check it is popped
	TEST_ASSERT_EQUAL_size_t(1, m_huart.tail);
	TEST_ASSERT_EQUAL_size_t(0, m_huart.rx_decoded.length);

	TEST_ASSERT_EQUAL_INT(SUCCESS_UART, m_uart_drain_cobs_decode(&m_huart));
	TEST_ASSERT_EQUAL_HEX8_ARRAY(payload, m_huart.rx_decoded.buf, sizeof(payload));
	TEST_ASSERT_EQUAL_size_t(5, m_huart.tail);
}

/* Two frames arrive before a poll: one frame per call, in order, then nothing. */
void test_two_frames_before_one_poll(void)
{
	const unsigned char a[] = {0x11, 0x22};
	const unsigned char b[] = {0x33, 0x44, 0x55};
	receive_frame(a, sizeof(a));
	receive_frame(b, sizeof(b));

	TEST_ASSERT_EQUAL_INT(SUCCESS_UART, m_uart_drain_cobs_decode(&m_huart));
	TEST_ASSERT_EQUAL_size_t(sizeof(a), m_huart.rx_decoded.length);
	TEST_ASSERT_EQUAL_HEX8_ARRAY(a, m_huart.rx_decoded.buf, sizeof(a));

	TEST_ASSERT_EQUAL_INT(SUCCESS_UART, m_uart_drain_cobs_decode(&m_huart));
	TEST_ASSERT_EQUAL_size_t(sizeof(b), m_huart.rx_decoded.length);
	TEST_ASSERT_EQUAL_HEX8_ARRAY(b, m_huart.rx_decoded.buf, sizeof(b));

	TEST_ASSERT_EQUAL_INT(NO_FRAME_FOUND_UART, m_uart_drain_cobs_decode(&m_huart));
}

/* init_dma_uart resets the RX DMA to position 0 (CNDTR = size), so it must reset tail too.
 * Otherwise re-initialising a live handle leaves tail pointing into the previous lap. */
void test_init_resets_tail(void)
{
	m_huart.tail = 17;
	reinit_with_decode_size(DEC_SIZE);
	TEST_ASSERT_EQUAL_size_t(0, get_head(&m_huart));
	TEST_ASSERT_EQUAL_size_t(0, m_huart.tail);
}

