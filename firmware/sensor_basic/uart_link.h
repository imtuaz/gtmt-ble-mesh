/*
 * uart_link.h - Lop giao tiep UART phia MCU (VCOM qua cap USB cua kit).
 * Dung component "IO Stream: USART" (instance vcom): RX bang ngat + bo dem vong cua SDK,
 * ham doc khong chan.
 */
#ifndef UART_LINK_H
#define UART_LINK_H

#include <stdint.h>

/* Ham xu ly khung nhan duoc (do app.c cung cap) */
typedef void (*uart_frame_cb_t)(uint8_t seq, uint8_t cmd, const uint8_t *payload, uint8_t len);

void uart_link_init(uart_frame_cb_t cb);
/* Goi lien tuc trong app_process_action(): lay byte da nhan va tach khung */
void uart_link_poll(void);

void uart_link_send(uint8_t cmd, const uint8_t *payload, uint8_t len);
void uart_link_ack(uint8_t seq);
void uart_link_nack(uint8_t seq, uint8_t err);

/* Thong ke loi khung (hien thi len LCD) */
uint32_t uart_link_crc_errors(void);

#endif
