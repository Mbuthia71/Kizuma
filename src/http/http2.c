#include "http2.h"
#include "../util/log.h"
#include <string.h>
#include <stdlib.h>

int http2_parse_preface(const uint8_t *data, size_t len) {
    if (len < HTTP2_PREFACE_LEN) {
        return 0;
    }
    
    if (memcmp(data, HTTP2_PREFACE, HTTP2_PREFACE_LEN) == 0) {
        LOG_DEBUG("HTTP/2 preface detected");
        return 1;
    }
    
    return -1;
}

int http2_parse_frame_header(const uint8_t *data, http2_frame_header_t *header) {
    if (!data || !header) {
        return -1;
    }
    
    header->length[0] = data[0];
    header->length[1] = data[1];
    header->length[2] = data[2];
    header->type = data[3];
    header->flags = data[4];
    
    header->stream_id = ((uint32_t)data[5] << 24) |
                        ((uint32_t)data[6] << 16) |
                        ((uint32_t)data[7] << 8) |
                        (uint32_t)data[8];
    
    header->stream_id &= 0x7FFFFFFF;
    
    return 9;
}

void http2_connection_init(http2_connection_t *conn) {
    if (!conn) {
        return;
    }
    
    memset(conn, 0, sizeof(http2_connection_t));
    
    conn->last_stream_id = 0;
    conn->max_concurrent_streams = 100;
    conn->initial_window_size = HTTP2_DEFAULT_WINDOW_SIZE;
    conn->max_frame_size = HTTP2_MAX_FRAME_SIZE;
    conn->settings_received = false;
    conn->preface_received = false;
    
    for (int i = 0; i < 1024; i++) {
        conn->streams[i].stream_id = 0;
        conn->streams[i].state = HTTP2_STREAM_IDLE;
        conn->streams[i].window_size = HTTP2_DEFAULT_WINDOW_SIZE;
        conn->streams[i].sent_window = HTTP2_DEFAULT_WINDOW_SIZE;
        conn->streams[i].recv_window = HTTP2_DEFAULT_WINDOW_SIZE;
        conn->streams[i].headers_received = false;
        conn->streams[i].end_stream = false;
    }
    
    LOG_DEBUG("HTTP/2 connection initialized");
}

http2_stream_t* http2_stream_create(http2_connection_t *conn, uint32_t stream_id) {
    if (!conn || stream_id == 0 || stream_id > HTTP2_MAX_STREAM_ID) {
        return NULL;
    }
    
    for (int i = 0; i < 1024; i++) {
        if (conn->streams[i].stream_id == 0) {
            conn->streams[i].stream_id = stream_id;
            conn->streams[i].state = HTTP2_STREAM_IDLE;
            conn->streams[i].window_size = conn->initial_window_size;
            conn->streams[i].sent_window = conn->initial_window_size;
            conn->streams[i].recv_window = HTTP2_DEFAULT_WINDOW_SIZE;
            conn->streams[i].headers_received = false;
            conn->streams[i].end_stream = false;
            
            if (stream_id > conn->last_stream_id) {
                conn->last_stream_id = stream_id;
            }
            
            LOG_DEBUG("Created HTTP/2 stream %u", stream_id);
            return &conn->streams[i];
        }
    }
    
    LOG_ERROR("No free stream slots");
    return NULL;
}

http2_stream_t* http2_stream_get(http2_connection_t *conn, uint32_t stream_id) {
    if (!conn || stream_id == 0) {
        return NULL;
    }
    
    for (int i = 0; i < 1024; i++) {
        if (conn->streams[i].stream_id == stream_id) {
            return &conn->streams[i];
        }
    }
    
    return NULL;
}

void http2_stream_close(http2_connection_t *conn, uint32_t stream_id) {
    if (!conn) {
        return;
    }
    
    http2_stream_t *stream = http2_stream_get(conn, stream_id);
    if (stream) {
        stream->state = HTTP2_STREAM_CLOSED;
        stream->stream_id = 0;
        LOG_DEBUG("Closed HTTP/2 stream %u", stream_id);
    }
}

bool http2_stream_transition(http2_stream_t *stream, http2_stream_state_t new_state) {
    if (!stream) {
        return false;
    }
    
    http2_stream_state_t current = stream->state;
    
    switch (current) {
        case HTTP2_STREAM_IDLE:
            if (new_state == HTTP2_STREAM_RESERVED_LOCAL ||
                new_state == HTTP2_STREAM_RESERVED_REMOTE ||
                new_state == HTTP2_STREAM_OPEN) {
                stream->state = new_state;
                return true;
            }
            break;
            
        case HTTP2_STREAM_RESERVED_LOCAL:
            if (new_state == HTTP2_STREAM_HALF_CLOSED_REMOTE ||
                new_state == HTTP2_STREAM_CLOSED) {
                stream->state = new_state;
                return true;
            }
            break;
            
        case HTTP2_STREAM_RESERVED_REMOTE:
            if (new_state == HTTP2_STREAM_HALF_CLOSED_LOCAL ||
                new_state == HTTP2_STREAM_CLOSED) {
                stream->state = new_state;
                return true;
            }
            break;
            
        case HTTP2_STREAM_OPEN:
            if (new_state == HTTP2_STREAM_HALF_CLOSED_LOCAL ||
                new_state == HTTP2_STREAM_HALF_CLOSED_REMOTE ||
                new_state == HTTP2_STREAM_CLOSED) {
                stream->state = new_state;
                return true;
            }
            break;
            
        case HTTP2_STREAM_HALF_CLOSED_LOCAL:
            if (new_state == HTTP2_STREAM_CLOSED) {
                stream->state = new_state;
                return true;
            }
            break;
            
        case HTTP2_STREAM_HALF_CLOSED_REMOTE:
            if (new_state == HTTP2_STREAM_CLOSED) {
                stream->state = new_state;
                return true;
            }
            break;
            
        case HTTP2_STREAM_CLOSED:
            break;
    }
    
    LOG_ERROR("Invalid stream transition: %d -> %d", current, new_state);
    return false;
}

int http2_handle_settings_frame(http2_connection_t *conn, const http2_frame_header_t *header, const uint8_t *payload) {
    if (!conn || !header || !payload) {
        return -1;
    }
    
    size_t payload_len = http2_frame_length(header);
    
    if (header->flags & 0x1) {
        conn->settings_received = true;
        LOG_DEBUG("Received SETTINGS ACK");
        return 0;
    }
    
    if (payload_len % 6 != 0) {
        LOG_ERROR("Invalid SETTINGS frame payload length");
        return -1;
    }
    
    for (size_t i = 0; i < payload_len; i += 6) {
        uint16_t id = ((uint16_t)payload[i] << 8) | payload[i + 1];
        uint32_t value = ((uint32_t)payload[i + 2] << 24) |
                         ((uint32_t)payload[i + 3] << 16) |
                         ((uint32_t)payload[i + 4] << 8) |
                         (uint32_t)payload[i + 5];
        
        switch (id) {
            case 1: // SETTINGS_HEADER_TABLE_SIZE
                LOG_DEBUG("SETTINGS_HEADER_TABLE_SIZE: %u", value);
                break;
            case 2: // SETTINGS_ENABLE_PUSH
                LOG_DEBUG("SETTINGS_ENABLE_PUSH: %u", value);
                break;
            case 3: // SETTINGS_MAX_CONCURRENT_STREAMS
                conn->max_concurrent_streams = value;
                LOG_DEBUG("SETTINGS_MAX_CONCURRENT_STREAMS: %u", value);
                break;
            case 4: // SETTINGS_INITIAL_WINDOW_SIZE
                conn->initial_window_size = value;
                LOG_DEBUG("SETTINGS_INITIAL_WINDOW_SIZE: %u", value);
                break;
            case 5: // SETTINGS_MAX_FRAME_SIZE
                if (value < 16384 || value > 16777215) {
                    LOG_ERROR("Invalid MAX_FRAME_SIZE: %u", value);
                    return -1;
                }
                conn->max_frame_size = value;
                LOG_DEBUG("SETTINGS_MAX_FRAME_SIZE: %u", value);
                break;
            case 6: // SETTINGS_MAX_HEADER_LIST_SIZE
                LOG_DEBUG("SETTINGS_MAX_HEADER_LIST_SIZE: %u", value);
                break;
            default:
                LOG_WARN("Unknown SETTINGS parameter: %u", id);
                break;
        }
    }
    
    return 0;
}

int http2_handle_window_update(http2_connection_t *conn, const http2_frame_header_t *header, const uint8_t *payload) {
    if (!conn || !header || !payload) {
        return -1;
    }
    
    size_t payload_len = http2_frame_length(header);
    if (payload_len != 4) {
        LOG_ERROR("Invalid WINDOW_UPDATE payload length");
        return -1;
    }
    
    uint32_t window_increment = ((uint32_t)payload[0] << 24) |
                               ((uint32_t)payload[1] << 16) |
                               ((uint32_t)payload[2] << 8) |
                               (uint32_t)payload[3];
    
    if (window_increment == 0) {
        LOG_ERROR("WINDOW_UPDATE increment cannot be zero");
        return -1;
    }
    
    if (header->stream_id == 0) {
        conn->initial_window_size += window_increment;
        LOG_DEBUG("Connection window update: +%u (new: %u)", 
                  window_increment, conn->initial_window_size);
    } else {
        http2_stream_t *stream = http2_stream_get(conn, header->stream_id);
        if (stream) {
            stream->window_size += window_increment;
            LOG_DEBUG("Stream %u window update: +%u (new: %zu)", 
                      header->stream_id, window_increment, stream->window_size);
        }
    }
    
    return 0;
}
