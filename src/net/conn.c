#include "conn.h"
#include "../config.h"
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

conn_t* conn_create(int client_fd) {
    conn_t *conn = calloc(1, sizeof(conn_t));
    if (!conn) {
        return NULL;
    }
    
    conn->client_fd = client_fd;
    conn->backend_fd = -1;
    conn->state = CONN_STATE_READING_HEADERS;
    
    ring_buffer_init(&conn->client_read_buf);
    ring_buffer_init(&conn->client_write_buf);
    ring_buffer_init(&conn->backend_read_buf);
    ring_buffer_init(&conn->backend_write_buf);
    
    http_request_init(&conn->request);
    http_response_init(&conn->response);
    chunk_parser_init(&conn->chunk_parser);
    
    conn->body_bytes_read = 0;
    conn->body_bytes_written = 0;
    conn->events = 0;
    conn->next = NULL;
    
    conn->client_write_offset = 0;
    conn->backend_write_offset = 0;
    conn->client_needs_write = false;
    conn->backend_needs_write = false;
    
    conn->backend_index = -1;
    conn->lb_state = NULL;
    conn->pooled_backend = false;
    
    conn->client_ssl = NULL;
    conn->backend_ssl = NULL;
    conn->tls_state = TLS_HANDSHAKE_NONE;
    conn->tls_enabled = false;
    
    conn->http2_enabled = false;
    http2_connection_init(&conn->http2_conn);
    conn->http2_frame_offset = 0;
    conn->http2_frame_expected = 0;
    
    return conn;
}

void conn_destroy(conn_t *conn) {
    if (!conn) {
        return;
    }
    
    if (conn->client_ssl) {
        tls_ssl_destroy(conn->client_ssl);
    }
    
    if (conn->backend_ssl) {
        tls_ssl_destroy(conn->backend_ssl);
    }
    
    if (conn->client_fd >= 0) {
        close(conn->client_fd);
    }
    
    if (conn->backend_fd >= 0) {
        close(conn->backend_fd);
    }
    
    free(conn);
}

void conn_reset(conn_t *conn) {
    if (!conn) {
        return;
    }
    
    conn->state = CONN_STATE_READING_HEADERS;
    ring_buffer_reset(&conn->client_read_buf);
    ring_buffer_reset(&conn->client_write_buf);
    ring_buffer_reset(&conn->backend_read_buf);
    ring_buffer_reset(&conn->backend_write_buf);
    
    http_request_init(&conn->request);
    http_response_init(&conn->response);
    chunk_parser_init(&conn->chunk_parser);
    
    conn->body_bytes_read = 0;
    conn->body_bytes_written = 0;
}

bool conn_has_client_data(conn_t *conn) {
    return ring_buffer_read_available(&conn->client_read_buf) > 0;
}

bool conn_has_backend_data(conn_t *conn) {
    return ring_buffer_read_available(&conn->backend_read_buf) > 0;
}

void conn_release_backend(conn_t *conn) {
    if (!conn || conn->backend_index < 0 || !conn->lb_state) {
        return;
    }
    
    if (conn->lb_state->strategy && conn->lb_state->strategy_data) {
        typedef struct {
            int *conns;
        } lc_data_t;
        
        lc_data_t *data = conn->lb_state->strategy_data;
        int backend_count = config_get_backend_count(conn->lb_state->config);
        
        if (conn->backend_index < backend_count && data->conns) {
            if (data->conns[conn->backend_index] > 0) {
                data->conns[conn->backend_index]--;
            }
        }
    }
    
    conn->backend_index = -1;
}
