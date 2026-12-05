#ifndef HTTP2_H
#define HTTP2_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#define HTTP2_PREFACE "PRI * HTTP/2.0\r\n\r\nSM\r\n\r\n"
#define HTTP2_PREFACE_LEN 24
#define HTTP2_DEFAULT_WINDOW_SIZE 65535
#define HTTP2_MAX_FRAME_SIZE 16384
#define HTTP2_MAX_STREAM_ID ((1u << 31) - 1)

typedef enum {
    HTTP2_FRAME_DATA = 0x0,
    HTTP2_FRAME_HEADERS = 0x1,
    HTTP2_FRAME_PRIORITY = 0x2,
    HTTP2_FRAME_RST_STREAM = 0x3,
    HTTP2_FRAME_SETTINGS = 0x4,
    HTTP2_FRAME_PUSH_PROMISE = 0x5,
    HTTP2_FRAME_PING = 0x6,
    HTTP2_FRAME_GOAWAY = 0x7,
    HTTP2_FRAME_WINDOW_UPDATE = 0x8,
    HTTP2_FRAME_CONTINUATION = 0x9
} http2_frame_type_t;

typedef enum {
    HTTP2_STREAM_IDLE,
    HTTP2_STREAM_RESERVED_LOCAL,
    HTTP2_STREAM_RESERVED_REMOTE,
    HTTP2_STREAM_OPEN,
    HTTP2_STREAM_HALF_CLOSED_LOCAL,
    HTTP2_STREAM_HALF_CLOSED_REMOTE,
    HTTP2_STREAM_CLOSED
} http2_stream_state_t;

typedef struct {
    uint8_t length[3];
    uint8_t type;
    uint8_t flags;
    uint32_t stream_id;
    uint8_t payload[];
} __attribute__((packed)) http2_frame_header_t;

typedef struct {
    uint32_t stream_id;
    http2_stream_state_t state;
    size_t window_size;
    size_t sent_window;
    size_t recv_window;
    bool headers_received;
    bool end_stream;
} http2_stream_t;

typedef struct {
    http2_stream_t streams[1024];
    uint32_t last_stream_id;
    uint32_t max_concurrent_streams;
    uint32_t initial_window_size;
    uint32_t max_frame_size;
    bool settings_received;
    bool preface_received;
} http2_connection_t;

typedef struct {
    bool ack;
    uint16_t settings[6];
} http2_settings_frame_t;

int http2_parse_preface(const uint8_t *data, size_t len);
int http2_parse_frame_header(const uint8_t *data, http2_frame_header_t *header);
size_t http2_frame_length(const http2_frame_header_t *header);
int http2_handle_settings_frame(http2_connection_t *conn, const http2_frame_header_t *header, const uint8_t *payload);
int http2_handle_window_update(http2_connection_t *conn, const http2_frame_header_t *header, const uint8_t *payload);
http2_stream_t* http2_stream_create(http2_connection_t *conn, uint32_t stream_id);
http2_stream_t* http2_stream_get(http2_connection_t *conn, uint32_t stream_id);
void http2_stream_close(http2_connection_t *conn, uint32_t stream_id);
bool http2_stream_transition(http2_stream_t *stream, http2_stream_state_t new_state);
void http2_connection_init(http2_connection_t *conn);

#endif
