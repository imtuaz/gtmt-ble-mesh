/*
 * filter.h - Bo loc du lieu cam bien: khong loc / trung binh truot / trung vi.
 */
#ifndef FILTER_H
#define FILTER_H

#include <stdint.h>

typedef struct {
  int32_t buf[8];
  uint8_t count;  /* so mau dang co (<= n) */
  uint8_t head;   /* vi tri ghi tiep theo   */
} filter_t;

void    filter_reset(filter_t *f);
/* Day 1 mau moi vao, tra ve gia tri sau loc theo mode/n hien tai */
int32_t filter_push(filter_t *f, int32_t v, uint8_t mode, uint8_t n);

#endif
