#ifndef CONN_H
#define CONN_H

#include <stdint.h>
#include <stdbool.h>
#include "../util/ring_buffer.h"
#include "../http/parser.h"
#include "../http/keepalive.h"
#include "../http/http2.h"
#include "tls.h"
#include "../lb/strategy.h"

typedef enum {
    EVENT_TYPE_LISTENER,
    EVENT_TYPE_CLIENT,
    EVENT_TYPE_BACKEND
} event_type_t;

typedef struct {
    event_type_t type;
    conn_t *conn;
} event_context_t;

typedef enum {
    CONN_STATE_READING_HEADERS,
    CONN_STATE_READING_BODY,
    CONN_STATE_CONNECTING_BACKEND,
    CONN_STATE_TLS_HANDSHAKE,
    CONN_STATE_HTTP2_PREFACE,
    CONN_STATE_HTTP2_SETTINGS,
    CONN_STATE_HTTP2_STREAMING,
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
    
    event_context_t client_ctx;
    event_context_t backend_ctx;
    
    size_t client_write_offset;
    size_t backend_write_offset;
    bool client_needs_write;
    bool backend_needs_write;
    
    int backend_index;
    lb_state_t *lb_state;
    bool pooled_backend;
    
    SSL *client_ssl;
    SSL *backend_ssl;
    tls_handshake_state_t tls_state;
    bool tls_enabled;
    
    bool http2_enabled;
    http2_connection_t http2_conn;
    uint8_t http2_frame_buffer[HTTP2_MAX_FRAME_SIZE + 9];
    size_t http2_frame_offset;
    size_t http2_frame_expected;
    
    conn_t *next;
};

conn_t* conn_create(int client_fd);
void conn_destroy(conn_t *conn);
void conn_reset(conn_t *conn);
bool conn_has_client_data(conn_t *conn);
bool conn_has_backend_data(conn_t *conn);
void conn_release_backend(conn_t *conn);

#endif
