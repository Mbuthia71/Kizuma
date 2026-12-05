#ifndef RING_BUFFER_H
#define RING_BUFFER_H

#include <stddef.h>
#include <stdbool.h>

#define RING_BUFFER_SIZE 8192

typedef struct {
    char data[RING_BUFFER_SIZE];
    size_t head;
    size_t tail;
    size_t count;
} ring_buffer_t;

void ring_buffer_init(ring_buffer_t *rb);
size_t ring_buffer_read_available(ring_buffer_t *rb);
size_t ring_buffer_write_available(ring_buffer_t *rb);
size_t ring_buffer_read(ring_buffer_t *rb, char *dst, size_t len);
size_t ring_buffer_write(ring_buffer_t *rb, const char *src, size_t len);
size_t ring_buffer_peek(ring_buffer_t *rb, size_t offset, char *dst, size_t len);
void ring_buffer_reset(ring_buffer_t *rb);

#endif
