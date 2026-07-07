#ifndef CONN_H
#define CONN_H

#include <stdint.h>
#include <stdbool.h>
#include "../util/ring_buffer.h"
#include "../http/parser.h"
#include "../http/keepalive.h"

typedef enum {
    CONN_STATE_READING_HEADERS,
    CONN_STATE_READING_BODY,
    CONN_STATE_FORWARDING,
    CONN_STATE_WAITING_BACKEND_RESPONSE,
    CONN_STATE_READING_RESPONSE_HEADERS,
    CONN_STATE_READING_RESPONSE_BODY,
    CONN_STATE_DONE,
    CONN_STATE_ERROR
} conn_state_t;

typedef struct conn conn_t;

struct conn {
    int client_fd;
    int backend_fd;
    
    conn_state_t state;
    
    ring_buffer_t client_read_buf;
    ring_buffer_t client_write_buf;
    ring_buffer_t backend_read_buf;
    ring_buffer_t backend_write_buf;
    
    http_request_t request;
    http_response_t response;
    
    size_t body_bytes_read;
    size_t body_bytes_written;
    
    chunk_parser_t chunk_parser;
    
    uint32_t events;
    
    conn_t *next;
};

conn_t* conn_create(int client_fd);
void conn_destroy(conn_t *conn);
void conn_reset(conn_t *conn);
bool conn_has_client_data(conn_t *conn);
bool conn_has_backend_data(conn_t *conn);

#endif
