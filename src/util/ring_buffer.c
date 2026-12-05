#include "ring_buffer.h"
#include <string.h>

void ring_buffer_init(ring_buffer_t *rb) {
    rb->head = 0;
    rb->tail = 0;
    rb->count = 0;
}

size_t ring_buffer_read_available(ring_buffer_t *rb) {
    return rb->count;
}

size_t ring_buffer_write_available(ring_buffer_t *rb) {
    return RING_BUFFER_SIZE - rb->count;
}

size_t ring_buffer_read(ring_buffer_t *rb, char *dst, size_t len) {
    if (len == 0 || rb->count == 0) {
        return 0;
    }

    size_t to_read = len > rb->count ? rb->count : len;
    size_t first_part = RING_BUFFER_SIZE - rb->tail;

    if (to_read <= first_part) {
        memcpy(dst, rb->data + rb->tail, to_read);
        rb->tail = (rb->tail + to_read) % RING_BUFFER_SIZE;
    } else {
        memcpy(dst, rb->data + rb->tail, first_part);
        memcpy(dst + first_part, rb->data, to_read - first_part);
        rb->tail = to_read - first_part;
    }

    rb->count -= to_read;
    return to_read;
}

size_t ring_buffer_write(ring_buffer_t *rb, const char *src, size_t len) {
    if (len == 0 || rb->count == RING_BUFFER_SIZE) {
        return 0;
    }

    size_t available = RING_BUFFER_SIZE - rb->count;
    size_t to_write = len > available ? available : len;
    size_t first_part = RING_BUFFER_SIZE - rb->head;

    if (to_write <= first_part) {
        memcpy(rb->data + rb->head, src, to_write);
        rb->head = (rb->head + to_write) % RING_BUFFER_SIZE;
    } else {
        memcpy(rb->data + rb->head, src, first_part);
        memcpy(rb->data, src + first_part, to_write - first_part);
        rb->head = to_write - first_part;
    }

    rb->count += to_write;
    return to_write;
}

size_t ring_buffer_peek(ring_buffer_t *rb, size_t offset, char *dst, size_t len) {
    if (len == 0 || rb->count == 0 || offset >= rb->count) {
        return 0;
    }

    size_t available = rb->count - offset;
    size_t to_peek = len > available ? available : len;
    size_t read_pos = (rb->tail + offset) % RING_BUFFER_SIZE;
    size_t first_part = RING_BUFFER_SIZE - read_pos;

    if (to_peek <= first_part) {
        memcpy(dst, rb->data + read_pos, to_peek);
    } else {
        memcpy(dst, rb->data + read_pos, first_part);
        memcpy(dst + first_part, rb->data, to_peek - first_part);
    }

    return to_peek;
}

void ring_buffer_reset(ring_buffer_t *rb) {
    rb->head = 0;
    rb->tail = 0;
    rb->count = 0;
}
