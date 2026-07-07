#ifndef HTTP_KEEPALIVE_H
#define HTTP_KEEPALIVE_H

#include <stddef.h>
#include "../util/ring_buffer.h"

typedef enum {
    CHUNK_STATE_READ_SIZE,
    CHUNK_STATE_READ_SIZE_CR,
    CHUNK_STATE_READ_SIZE_LF,
    CHUNK_STATE_READ_DATA,
    CHUNK_STATE_READ_DATA_CR,
    CHUNK_STATE_READ_DATA_LF,
    CHUNK_STATE_READ_TRAILER,
    CHUNK_STATE_DONE,
    CHUNK_STATE_ERROR
} chunk_state_t;

typedef struct {
    chunk_state_t state;
    size_t chunk_size;
    size_t chunk_bytes_read;
    char size_buf[16];
    int size_buf_pos;
} chunk_parser_t;

void chunk_parser_init(chunk_parser_t *parser);
int chunk_parser_parse(chunk_parser_t *parser, ring_buffer_t *rb, char *dst, size_t dst_len, size_t *bytes_written);
int chunk_parser_encode(const char *src, size_t src_len, char *dst, size_t dst_len, size_t *bytes_written, int is_last);

#endif
