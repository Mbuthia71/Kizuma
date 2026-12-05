#include "hpack.h"
#include "../util/log.h"
#include <string.h>
#include <stdlib.h>

static const hpack_entry_t hpack_static_table[HPACK_STATIC_TABLE_SIZE] = {
    {":authority", ""},
    {":method", "GET"},
    {":method", "POST"},
    {":path", "/"},
    {":path", "/index.html"},
    {":scheme", "http"},
    {":scheme", "https"},
    {":status", "200"},
    {":status", "204"},
    {":status", "206"},
    {":status", "304"},
    {":status", "400"},
    {":status", "404"},
    {":status", "500"},
    {"accept-charset", ""},
    {"accept-encoding", "gzip, deflate"},
    {"accept-language", ""},
    {"accept-ranges", ""},
    {"accept", ""},
    {"access-control-allow-origin", ""},
    {"age", ""},
    {"allow", ""},
    {"authorization", ""},
    {"cache-control", ""},
    {"content-disposition", ""},
    {"content-encoding", ""},
    {"content-language", ""},
    {"content-length", ""},
    {"content-location", ""},
    {"content-range", ""},
    {"content-type", ""},
    {"cookie", ""},
    {"date", ""},
    {"etag", ""},
    {"expect", ""},
    {"expires", ""},
    {"from", ""},
    {"host", ""},
    {"if-match", ""},
    {"if-modified-since", ""},
    {"if-none-match", ""},
    {"if-range", ""},
    {"if-unmodified-since", ""},
    {"last-modified", ""},
    {"link", ""},
    {"location", ""},
    {"max-forwards", ""},
    {"proxy-authenticate", ""},
    {"proxy-authorization", ""},
    {"range", ""},
    {"referer", ""},
    {"refresh", ""},
    {"retry-after", ""},
    {"server", ""},
    {"set-cookie", ""},
    {"strict-transport-security", ""},
    {"transfer-encoding", ""},
    {"user-agent", ""},
    {"vary", ""},
    {"via", ""},
    {"www-authenticate", ""}
};

void hpack_init(hpack_context_t *ctx) {
    if (!ctx) {
        return;
    }
    
    memset(ctx, 0, sizeof(hpack_context_t));
    
    for (int i = 0; i < HPACK_STATIC_TABLE_SIZE; i++) {
        ctx->entries[i].name = hpack_static_table[i].name;
        ctx->entries[i].value = hpack_static_table[i].value;
    }
    
    ctx->max_table_size = HPACK_MAX_TABLE_SIZE;
    ctx->dynamic_table_capacity = 64;
    ctx->dynamic_table = calloc(ctx->dynamic_table_capacity, sizeof(hpack_entry_t));
    
    LOG_DEBUG("HPACK context initialized");
}

void hpack_destroy(hpack_context_t *ctx) {
    if (!ctx) {
        return;
    }
    
    if (ctx->dynamic_table) {
        for (size_t i = 0; i < ctx->dynamic_table_size; i++) {
            if (ctx->dynamic_table[i].name) {
                free(ctx->dynamic_table[i].name);
            }
            if (ctx->dynamic_table[i].value) {
                free(ctx->dynamic_table[i].value);
            }
        }
        free(ctx->dynamic_table);
    }
}

int hpack_encode_integer(uint8_t *buf, size_t buf_len, uint32_t value, uint8_t prefix_bits) {
    if (!buf || buf_len == 0 || prefix_bits == 0 || prefix_bits > 8) {
        return -1;
    }
    
    uint8_t prefix_mask = (1 << prefix_bits) - 1;
    
    if (value < prefix_mask) {
        buf[0] = (buf[0] & ~prefix_mask) | value;
        return 1;
    }
    
    buf[0] = (buf[0] & ~prefix_mask) | prefix_mask;
    value -= prefix_mask;
    
    size_t offset = 1;
    while (value >= 128) {
        if (offset >= buf_len) {
            return -1;
        }
        buf[offset++] = (value & 0x7F) | 0x80;
        value >>= 7;
    }
    
    if (offset >= buf_len) {
        return -1;
    }
    buf[offset++] = value;
    
    return offset;
}

int hpack_decode_integer(const uint8_t *data, size_t data_len, uint8_t prefix_bits, uint32_t *value) {
    if (!data || data_len == 0 || !value || prefix_bits == 0 || prefix_bits > 8) {
        return -1;
    }
    
    uint8_t prefix_mask = (1 << prefix_bits) - 1;
    uint8_t first_byte = data[0] & prefix_mask;
    
    if (first_byte < prefix_mask) {
        *value = first_byte;
        return 1;
    }
    
    *value = prefix_mask;
    size_t offset = 1;
    uint8_t m = 0;
    
    while (offset < data_len) {
        uint8_t byte = data[offset++];
        *value += (byte & 0x7F) << m;
        m += 7;
        
        if (!(byte & 0x80)) {
            return offset;
        }
    }
    
    return -1;
}

int hpack_encode_string(hpack_context_t *ctx, uint8_t *buf, size_t buf_len, const char *str, bool huffman) {
    (void)ctx;
    
    if (!buf || buf_len == 0 || !str) {
        return -1;
    }
    
    size_t str_len = strlen(str);
    
    if (buf_len < 2) {
        return -1;
    }
    
    buf[0] = huffman ? 0x80 : 0x00;
    
    int len_bytes = hpack_encode_integer(buf, buf_len, str_len, 7);
    if (len_bytes < 0) {
        return -1;
    }
    
    if ((size_t)len_bytes + str_len > buf_len) {
        return -1;
    }
    
    memcpy(buf + len_bytes, str, str_len);
    
    return len_bytes + str_len;
}

int hpack_decode_string(hpack_context_t *ctx, const uint8_t *data, size_t data_len, char *str, size_t str_buf_len) {
    (void)ctx;
    
    if (!data || data_len == 0 || !str || str_buf_len == 0) {
        return -1;
    }
    
    bool huffman = (data[0] & 0x80) != 0;
    uint32_t decoded_len;
    
    int len_bytes = hpack_decode_integer(data, data_len, 7, &decoded_len);
    if (len_bytes < 0) {
        return -1;
    }
    
    if ((size_t)len_bytes + decoded_len > data_len) {
        return -1;
    }
    
    if (decoded_len >= str_buf_len) {
        return -1;
    }
    
    if (huffman) {
        LOG_DEBUG("Huffman encoding not implemented, copying raw");
        memcpy(str, data + len_bytes, decoded_len);
    } else {
        memcpy(str, data + len_bytes, decoded_len);
    }
    
    str[decoded_len] = '\0';
    
    return len_bytes + decoded_len;
}

int hpack_encode_header(hpack_context_t *ctx, uint8_t *buf, size_t buf_len, const char *name, const char *value, bool indexed) {
    if (!buf || buf_len == 0 || !name) {
        return -1;
    }
    
    for (int i = 0; i < HPACK_STATIC_TABLE_SIZE; i++) {
        if (strcmp(ctx->entries[i].name, name) == 0 && 
            (value == NULL || strcmp(ctx->entries[i].value, value) == 0)) {
            uint32_t index = i + 1;
            int bytes = hpack_encode_integer(buf, buf_len, index, 7);
            if (bytes > 0) {
                buf[0] |= 0x80;
            }
            return bytes;
        }
    }
    
    if (indexed) {
        buf[0] = 0x40;
        int name_bytes = hpack_encode_string(ctx, buf, buf_len, name, false);
        if (name_bytes < 0) {
            return -1;
        }
        
        int value_bytes = hpack_encode_string(ctx, buf + name_bytes, buf_len - name_bytes, value, false);
        if (value_bytes < 0) {
            return -1;
        }
        
        return name_bytes + value_bytes;
    } else {
        buf[0] = 0x00;
        int name_bytes = hpack_encode_string(ctx, buf, buf_len, name, false);
        if (name_bytes < 0) {
            return -1;
        }
        
        int value_bytes = hpack_encode_string(ctx, buf + name_bytes, buf_len - name_bytes, value, false);
        if (value_bytes < 0) {
            return -1;
        }
        
        return name_bytes + value_bytes;
    }
}

int hpack_decode_header(hpack_context_t *ctx, const uint8_t *data, size_t data_len, char *name, size_t name_len, char *value, size_t value_len) {
    if (!data || data_len == 0 || !name || name_len == 0) {
        return -1;
    }
    
    bool indexed = (data[0] & 0x80) != 0;
    
    if (indexed) {
        uint32_t index;
        int bytes = hpack_decode_integer(data, data_len, 7, &index);
        if (bytes < 0 || index == 0 || index > HPACK_STATIC_TABLE_SIZE) {
            return -1;
        }
        
        strncpy(name, ctx->entries[index - 1].name, name_len - 1);
        name[name_len - 1] = '\0';
        
        if (value && value_len > 0) {
            strncpy(value, ctx->entries[index - 1].value, value_len - 1);
            value[value_len - 1] = '\0';
        }
        
        return bytes;
    }
    
    bool literal_with_indexing = (data[0] & 0x40) != 0;
    bool literal_without_indexing = (data[0] & 0xF0) == 0x00;
    bool literal_never_indexed = (data[0] & 0xF0) == 0x10;
    
    if (literal_with_indexing || literal_without_indexing || literal_never_indexed) {
        uint8_t first_byte = data[0];
        
        if ((first_byte & 0x3F) != 0) {
            uint32_t index;
            int bytes = hpack_decode_integer(data, data_len, 6, &index);
            if (bytes < 0 || index == 0 || index > HPACK_STATIC_TABLE_SIZE) {
                return -1;
            }
            strncpy(name, ctx->entries[index - 1].name, name_len - 1);
            name[name_len - 1] = '\0';
            data += bytes;
            data_len -= bytes;
        } else {
            int name_bytes = hpack_decode_string(ctx, data + 1, data_len - 1, name, name_len);
            if (name_bytes < 0) {
                return -1;
            }
            data += 1 + name_bytes;
            data_len -= 1 + name_bytes;
        }
        
        if (value && value_len > 0 && data_len > 0) {
            int value_bytes = hpack_decode_string(ctx, data, data_len, value, value_len);
            if (value_bytes < 0) {
                return -1;
            }
        }
        
        return 0;
    }
    
    return -1;
}

void hpack_set_max_table_size(hpack_context_t *ctx, size_t max_size) {
    if (!ctx) {
        return;
    }
    
    ctx->max_table_size = max_size;
    LOG_DEBUG("HPACK max table size set to %zu", max_size);
}
