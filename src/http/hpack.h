#ifndef HPACK_H
#define HPACK_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#define HPACK_MAX_TABLE_SIZE 4096
#define HPACK_STATIC_TABLE_SIZE 61

typedef struct {
    uint8_t *data;
    size_t size;
    size_t capacity;
} hpack_buffer_t;

typedef struct {
    char *name;
    char *value;
} hpack_entry_t;

typedef struct {
    hpack_entry_t entries[HPACK_STATIC_TABLE_SIZE];
    size_t dynamic_table_size;
    size_t max_table_size;
    hpack_entry_t *dynamic_table;
    size_t dynamic_table_capacity;
} hpack_context_t;

void hpack_init(hpack_context_t *ctx);
void hpack_destroy(hpack_context_t *ctx);
int hpack_encode_integer(uint8_t *buf, size_t buf_len, uint32_t value, uint8_t prefix_bits);
int hpack_decode_integer(const uint8_t *data, size_t data_len, uint8_t prefix_bits, uint32_t *value);
int hpack_encode_string(hpack_context_t *ctx, uint8_t *buf, size_t buf_len, const char *str, bool huffman);
int hpack_decode_string(hpack_context_t *ctx, const uint8_t *data, size_t data_len, char *str, size_t str_buf_len);
int hpack_encode_header(hpack_context_t *ctx, uint8_t *buf, size_t buf_len, const char *name, const char *value, bool indexed);
int hpack_decode_header(hpack_context_t *ctx, const uint8_t *data, size_t data_len, char *name, size_t name_len, char *value, size_t value_len);
void hpack_set_max_table_size(hpack_context_t *ctx, size_t max_size);

#endif
