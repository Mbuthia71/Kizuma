#include "keepalive.h"
#include <string.h>
#include <stdio.h>
#include <ctype.h>

void chunk_parser_init(chunk_parser_t *parser) {
    parser->state = CHUNK_STATE_READ_SIZE;
    parser->chunk_size = 0;
    parser->chunk_bytes_read = 0;
    parser->size_buf_pos = 0;
    memset(parser->size_buf, 0, sizeof(parser->size_buf));
}

static int parse_hex(const char *str, size_t len, size_t *result) {
    *result = 0;
    for (size_t i = 0; i < len; i++) {
        char c = str[i];
        if (!isxdigit(c)) return -1;
        
        *result *= 16;
        if (c >= '0' && c <= '9') {
            *result += c - '0';
        } else if (c >= 'a' && c <= 'f') {
            *result += 10 + (c - 'a');
        } else if (c >= 'A' && c <= 'F') {
            *result += 10 + (c - 'A');
        }
    }
    return 0;
}

int chunk_parser_parse(chunk_parser_t *parser, ring_buffer_t *rb, char *dst, size_t dst_len, size_t *bytes_written) {
    *bytes_written = 0;
    
    while (1) {
        if (parser->state == CHUNK_STATE_READ_SIZE) {
            char c;
            if (ring_buffer_read(rb, &c, 1) != 1) {
                return 0;
            }
            
            if (c == '\r') {
                parser->state = CHUNK_STATE_READ_SIZE_LF;
            } else if (c == '\n') {
                if (parse_hex(parser->size_buf, parser->size_buf_pos, &parser->chunk_size) < 0) {
                    parser->state = CHUNK_STATE_ERROR;
                    return -1;
                }
                
                if (parser->chunk_size == 0) {
                    parser->state = CHUNK_STATE_DONE;
                    return 1;
                }
                
                parser->state = CHUNK_STATE_READ_DATA;
                parser->chunk_bytes_read = 0;
                parser->size_buf_pos = 0;
            } else {
                if (parser->size_buf_pos < sizeof(parser->size_buf) - 1) {
                    parser->size_buf[parser->size_buf_pos++] = c;
                }
            }
        } else if (parser->state == CHUNK_STATE_READ_SIZE_LF) {
            char c;
            if (ring_buffer_read(rb, &c, 1) != 1) {
                return 0;
            }
            
            if (c == '\n') {
                if (parse_hex(parser->size_buf, parser->size_buf_pos, &parser->chunk_size) < 0) {
                    parser->state = CHUNK_STATE_ERROR;
                    return -1;
                }
                
                if (parser->chunk_size == 0) {
                    parser->state = CHUNK_STATE_DONE;
                    return 1;
                }
                
                parser->state = CHUNK_STATE_READ_DATA;
                parser->chunk_bytes_read = 0;
                parser->size_buf_pos = 0;
            } else {
                parser->state = CHUNK_STATE_ERROR;
                return -1;
            }
        } else if (parser->state == CHUNK_STATE_READ_DATA) {
            size_t to_read = parser->chunk_size - parser->chunk_bytes_read;
            if (to_read > dst_len - *bytes_written) {
                to_read = dst_len - *bytes_written;
            }
            
            size_t n = ring_buffer_read(rb, dst + *bytes_written, to_read);
            *bytes_written += n;
            parser->chunk_bytes_read += n;
            
            if (parser->chunk_bytes_read >= parser->chunk_size) {
                parser->state = CHUNK_STATE_READ_DATA_CR;
            }
            
            if (*bytes_written >= dst_len) {
                return 0;
            }
        } else if (parser->state == CHUNK_STATE_READ_DATA_CR) {
            char c;
            if (ring_buffer_read(rb, &c, 1) != 1) {
                return 0;
            }
            
            if (c == '\r') {
                parser->state = CHUNK_STATE_READ_DATA_LF;
            } else {
                parser->state = CHUNK_STATE_ERROR;
                return -1;
            }
        } else if (parser->state == CHUNK_STATE_READ_DATA_LF) {
            char c;
            if (ring_buffer_read(rb, &c, 1) != 1) {
                return 0;
            }
            
            if (c == '\n') {
                parser->state = CHUNK_STATE_READ_SIZE;
                parser->size_buf_pos = 0;
            } else {
                parser->state = CHUNK_STATE_ERROR;
                return -1;
            }
        } else if (parser->state == CHUNK_STATE_DONE) {
            return 1;
        } else if (parser->state == CHUNK_STATE_ERROR) {
            return -1;
        }
    }
}

int chunk_parser_encode(const char *src, size_t src_len, char *dst, size_t dst_len, size_t *bytes_written, int is_last) {
    if (is_last) {
        int n = snprintf(dst, dst_len, "0\r\n\r\n");
        *bytes_written = n;
        return 0;
    }
    
    int header_len = snprintf(dst, dst_len, "%zx\r\n", src_len);
    if (header_len < 0 || (size_t)header_len >= dst_len) {
        return -1;
    }
    
    size_t total = header_len;
    
    if (total + src_len + 2 > dst_len) {
        return -1;
    }
    
    memcpy(dst + total, src, src_len);
    total += src_len;
    
    dst[total++] = '\r';
    dst[total++] = '\n';
    
    *bytes_written = total;
    return 0;
}
