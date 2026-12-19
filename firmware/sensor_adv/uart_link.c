/*
 * uart_link.c - Gui/nhan khung theo gtmt_proto.h qua VCOM.
 */
#include "uart_link.h"
#include "gtmt_proto.h"

#include "sl_component_catalog.h"
#include "sl_iostream.h"
#include "sl_iostream_uart.h"
#include "sl_iostream_init_usart_instances.h"

static uart_frame_cb_t frame_cb;
static proto_parser_t  parser;
static uint8_t         tx_seq;
static uint32_t        crc_errors;

void uart_link_init(uart_frame_cb_t cb)
{
  frame_cb = cb;
  proto_parser_reset(&parser);
  /* Doc khong chan: khong co du lieu thi tra ve ngay.
   * Ban bare-metal (khong RTOS) cua iostream von da khong chan, ham set_read_block
   * chi ton tai khi co kernel -> chi goi khi can. */
#if defined(SL_CATALOG_KERNEL_PRESENT)
  sl_iostream_uart_set_read_block(sl_iostream_uart_vcom_handle, false);
#endif
}

void uart_link_poll(void)
{
  uint8_t buf[64];
  size_t  n = 0;

  while (sl_iostream_read(sl_iostream_vcom_handle, buf, sizeof(buf), &n) == SL_STATUS_OK && n > 0) {
    for (size_t i = 0; i < n; i++) {
      int r = proto_parser_feed(&parser, buf[i]);
      if (r == 1) {
        frame_cb(parser.seq, parser.cmd, parser.payload, parser.len);
      } else if (r == -1) {
        crc_errors++;
        /* Khong biet seq chinh xac (co the hong) -> NACK voi seq doc duoc de PC gui lai */
        uart_link_nack(parser.buf[1], ERR_CRC);
      }
    }
    n = 0;
  }
}

void uart_link_send(uint8_t cmd, const uint8_t *payload, uint8_t len)
{
  uint8_t frame[PROTO_MAX_FRAME];
  size_t  n = proto_build(frame, tx_seq++, cmd, payload, len);
  if (n > 0) {
    sl_iostream_write(sl_iostream_vcom_handle, frame, n);
  }
}

void uart_link_ack(uint8_t seq)
{
  uint8_t p[2] = { seq, ERR_OK };
  uart_link_send(CMD_ACK, p, 2);
}

void uart_link_nack(uint8_t seq, uint8_t err)
{
  uint8_t p[2] = { seq, err };
  uart_link_send(CMD_NACK, p, 2);
}

uint32_t uart_link_crc_errors(void) { return crc_errors; }
