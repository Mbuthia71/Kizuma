#include "listener.h"
#include "../util/log.h"
#include "../http/parser.h"
#include "../config.h"
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/epoll.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <errno.h>

#define MAX_EVENTS 1024
#define BACKLOG 4096

struct listener {
    int listen_fd;
    int epoll_fd;
    char host[64];
    uint16_t port;
    conn_t *conn_list;
    lb_state_t *lb_state;
    conn_pool_t *conn_pool;
    tls_config_t *tls_config;
    volatile bool running;
    atomic_int connection_count;
    uint32_t max_connections;
};

static int set_nonblocking(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags == -1) {
        return -1;
    }
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

listener_t* listener_create(const char *host, uint16_t port, lb_state_t *lb_state) {
    listener_t *listener = calloc(1, sizeof(listener_t));
    if (!listener) {
        return NULL;
    }
    
    strncpy(listener->host, host, sizeof(listener->host) - 1);
    listener->port = port;
    listener->conn_list = NULL;
    listener->lb_state = lb_state;
    listener->running = true;
    listener->tls_config = NULL;
    atomic_init(&listener->connection_count, 0);
    listener->max_connections = lb_state->config->max_connections;
    
    listener->listen_fd = -1;
    listener->epoll_fd = -1;
    
    listener->conn_pool = conn_pool_create(lb_state->config);
    if (!listener->conn_pool) {
        LOG_ERROR("Failed to create connection pool");
        free(listener);
        return NULL;
    }
    
    listener->listen_fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
    if (listener->listen_fd < 0) {
        LOG_ERROR("Failed to create socket: %s", strerror(errno));
        free(listener);
        return NULL;
    }
    
    int opt = 1;
    if (setsockopt(listener->listen_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) < 0) {
        LOG_ERROR("Failed to set SO_REUSEADDR: %s", strerror(errno));
        close(listener->listen_fd);
        free(listener);
        return NULL;
    }
    
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (inet_pton(AF_INET, host, &addr.sin_addr) <= 0) {
        LOG_ERROR("Invalid address: %s", host);
        close(listener->listen_fd);
        free(listener);
        return NULL;
    }
    
    if (bind(listener->listen_fd, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        LOG_ERROR("Failed to bind to %s:%d: %s", host, port, strerror(errno));
        close(listener->listen_fd);
        free(listener);
        return NULL;
    }
    
    if (listen(listener->listen_fd, BACKLOG) < 0) {
        LOG_ERROR("Failed to listen: %s", strerror(errno));
        close(listener->listen_fd);
        free(listener);
        return NULL;
    }
    
    listener->epoll_fd = epoll_create1(0);
    if (listener->epoll_fd < 0) {
        LOG_ERROR("Failed to create epoll instance: %s", strerror(errno));
        close(listener->listen_fd);
        free(listener);
        return NULL;
    }
    
    event_context_t *listener_ctx = calloc(1, sizeof(event_context_t));
    if (!listener_ctx) {
        LOG_ERROR("Failed to allocate listener context");
        close(listener->epoll_fd);
        close(listener->listen_fd);
        free(listener);
        return NULL;
    }
    listener_ctx->type = EVENT_TYPE_LISTENER;
    listener_ctx->conn = NULL;
    
    struct epoll_event ev;
    ev.events = EPOLLIN | EPOLLET;
    ev.data.ptr = listener_ctx;
    if (epoll_ctl(listener->epoll_fd, EPOLL_CTL_ADD, listener->listen_fd, &ev) < 0) {
        LOG_ERROR("Failed to add listen socket to epoll: %s", strerror(errno));
        close(listener->epoll_fd);
        close(listener->listen_fd);
        free(listener);
        return NULL;
    }
    
    LOG_INFO("Listener created on %s:%d", host, port);
    return listener;
}

void listener_destroy(listener_t *listener) {
    if (!listener) {
        return;
    }
    
    conn_t *conn = listener->conn_list;
    while (conn) {
        conn_t *next = conn->next;
        conn_destroy(conn);
        conn = next;
    }
    
    if (listener->conn_pool) {
        conn_pool_destroy(listener->conn_pool);
    }
    
    if (listener->tls_config) {
        tls_config_destroy(listener->tls_config);
    }
    
    if (listener->epoll_fd >= 0) {
        close(listener->epoll_fd);
    }
    
    if (listener->listen_fd >= 0) {
        close(listener->listen_fd);
    }
    
    free(listener);
}

int listener_get_fd(listener_t *listener) {
    return listener->listen_fd;
}

void listener_stop(listener_t *listener) {
    if (!listener) {
        return;
    }
    listener->running = false;
}

conn_pool_t* listener_get_pool(listener_t *listener) {
    if (!listener) {
        return NULL;
    }
    return listener->conn_pool;
}

int listener_enable_tls(listener_t *listener, const char *cert_path, const char *key_path) {
    if (!listener) {
        return -1;
    }
    
    if (listener->tls_config) {
        LOG_WARN("TLS already enabled");
        return -1;
    }
    
    listener->tls_config = tls_config_create(cert_path, key_path);
    if (!listener->tls_config) {
        return -1;
    }
    
    LOG_INFO("TLS enabled on listener");
    return 0;
}

static void handle_accept(listener_t *listener) {
    struct sockaddr_in client_addr;
    socklen_t client_len = sizeof(client_addr);
    
    while (1) {
        // Check connection limit
        int current_conns = atomic_load(&listener->connection_count);
        if (current_conns >= (int)listener->max_connections) {
            LOG_WARN("Connection limit reached (%d), rejecting new connection", current_conns);
            // Accept and immediately close to avoid backlog filling
            int temp_fd = accept(listener->listen_fd, (struct sockaddr*)&client_addr, &client_len);
            if (temp_fd >= 0) {
                close(temp_fd);
            }
            break;
        }
        
        int client_fd = accept(listener->listen_fd, (struct sockaddr*)&client_addr, &client_len);
        if (client_fd < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                break;
            }
            LOG_ERROR("Accept failed: %s", strerror(errno));
            break;
        }
        
        if (set_nonblocking(client_fd) < 0) {
            LOG_ERROR("Failed to set client socket non-blocking");
            close(client_fd);
            continue;
        }
        
        conn_t *conn = conn_create(client_fd);
        if (!conn) {
            LOG_ERROR("Failed to create connection structure");
            close(client_fd);
            continue;
        }
        
        conn->lb_state = listener->lb_state;
        
        if (listener->tls_config) {
            conn->client_ssl = tls_ssl_create(listener->tls_config, client_fd, true);
            if (!conn->client_ssl) {
                LOG_ERROR("Failed to create SSL object");
                close(client_fd);
                free(conn);
                continue;
            }
            conn->tls_enabled = true;
            conn->tls_state = TLS_HANDSHAKE_IN_PROGRESS;
            conn->state = CONN_STATE_TLS_HANDSHAKE;
        }
        
        conn->client_ctx.type = EVENT_TYPE_CLIENT;
        conn->client_ctx.conn = conn;
        
        struct epoll_event ev;
        ev.events = EPOLLIN | EPOLLET;
        ev.data.ptr = &conn->client_ctx;
        if (epoll_ctl(listener->epoll_fd, EPOLL_CTL_ADD, client_fd, &ev) < 0) {
            LOG_ERROR("Failed to add client socket to epoll: %s", strerror(errno));
            conn_destroy(conn);
            continue;
        }
        
        conn->next = listener->conn_list;
        listener->conn_list = conn;
        
        // Increment connection counter
        atomic_fetch_add(&listener->connection_count, 1);
        
        char client_ip[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &client_addr.sin_addr, client_ip, sizeof(client_ip));
        LOG_INFO("Accepted connection from %s:%d (fd=%d, total=%d)", client_ip, ntohs(client_addr.sin_port), client_fd, atomic_load(&listener->connection_count));
    }
}

static int connect_to_backend(listener_t *listener, struct backend *backend, conn_t *conn) {
    int fd = conn_pool_get(listener->conn_pool, backend);
    if (fd >= 0) {
        conn->pooled_backend = true;
        return fd;
    }
    
    fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
    if (fd < 0) {
        return -1;
    }
    
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(backend->port);
    if (inet_pton(AF_INET, backend->host, &addr.sin_addr) <= 0) {
        close(fd);
        return -1;
    }
    
    if (connect(fd, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        if (errno != EINPROGRESS) {
            close(fd);
            return -1;
        }
    }
    
    conn->pooled_backend = false;
    return fd;
}

static void handle_client_event(listener_t *listener, conn_t *conn, uint32_t events) {
    if (conn->state == CONN_STATE_TLS_HANDSHAKE) {
        if (events & (EPOLLIN | EPOLLOUT)) {
            int ret = tls_do_handshake(conn->client_ssl, &conn->tls_state);
            
            if (conn->tls_state == TLS_HANDSHAKE_COMPLETE) {
                LOG_INFO("TLS handshake completed (fd=%d)", conn->client_fd);
                conn->state = CONN_STATE_READING_HEADERS;
            } else if (conn->tls_state == TLS_HANDSHAKE_FAILED) {
                LOG_ERROR("TLS handshake failed (fd=%d)", conn->client_fd);
                conn->state = CONN_STATE_ERROR;
            } else if (ret == SSL_ERROR_WANT_READ) {
                struct epoll_event ev;
                ev.events = EPOLLIN | EPOLLET;
                ev.data.ptr = &conn->client_ctx;
                epoll_ctl(listener->epoll_fd, EPOLL_CTL_MOD, conn->client_fd, &ev);
            } else if (ret == SSL_ERROR_WANT_WRITE) {
                struct epoll_event ev;
                ev.events = EPOLLOUT | EPOLLET;
                ev.data.ptr = &conn->client_ctx;
                epoll_ctl(listener->epoll_fd, EPOLL_CTL_MOD, conn->client_fd, &ev);
            }
        }
        return;
    }
    
    if (events & EPOLLIN) {
        char buf[4096];
        ssize_t total_read = 0;
        
        while (1) {
            ssize_t n;
            if (conn->tls_enabled && conn->client_ssl) {
                n = tls_read(conn->client_ssl, buf, sizeof(buf));
                if (n == SSL_ERROR_WANT_READ || n == SSL_ERROR_WANT_WRITE) {
                    break;
                }
            } else {
                n = read(conn->client_fd, buf, sizeof(buf));
            }
            
            if (n < 0) {
                if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    break;
                }
                LOG_ERROR("Read error on client fd %d: %s", conn->client_fd, strerror(errno));
                conn->state = CONN_STATE_ERROR;
                return;
            } else if (n == 0) {
                LOG_INFO("Client closed connection (fd=%d)", conn->client_fd);
                conn->state = CONN_STATE_DONE;
                return;
            }
            
            total_read += n;
            
            if (conn->state == CONN_STATE_READING_HEADERS && !conn->http2_enabled) {
                int preface_check = http2_parse_preface((const uint8_t*)buf, n);
                if (preface_check > 0) {
                    conn->http2_enabled = true;
                    conn->state = CONN_STATE_HTTP2_PREFACE;
                    conn->http2_conn.preface_received = true;
                    LOG_INFO("Detected HTTP/2 on client fd %d", conn->client_fd);
                    conn->state = CONN_STATE_HTTP2_SETTINGS;
                }
            }
            
            if (conn->http2_enabled) {
                size_t to_copy = n;
                if (conn->http2_frame_offset + to_copy > sizeof(conn->http2_frame_buffer)) {
                    to_copy = sizeof(conn->http2_frame_buffer) - conn->http2_frame_offset;
                }
                memcpy(conn->http2_frame_buffer + conn->http2_frame_offset, buf, to_copy);
                conn->http2_frame_offset += to_copy;
                
                while (conn->http2_frame_offset >= 9) {
                    http2_frame_header_t header;
                    http2_parse_frame_header(conn->http2_frame_buffer, &header);
                    size_t frame_len = http2_frame_length(&header);
                    
                    if (conn->http2_frame_offset >= 9 + frame_len) {
                        if (header.type == HTTP2_FRAME_SETTINGS) {
                            http2_handle_settings_frame(&conn->http2_conn, &header, conn->http2_frame_buffer + 9);
                            LOG_DEBUG("Processed HTTP/2 SETTINGS frame");
                        } else if (header.type == HTTP2_FRAME_WINDOW_UPDATE) {
                            http2_handle_window_update(&conn->http2_conn, &header, conn->http2_frame_buffer + 9);
                        } else if (header.type == HTTP2_FRAME_HEADERS) {
                            http2_stream_t *stream = http2_stream_get(&conn->http2_conn, header.stream_id);
                            if (!stream) {
                                stream = http2_stream_create(&conn->http2_conn, header.stream_id);
                            }
                            if (stream) {
                                http2_stream_transition(stream, HTTP2_STREAM_OPEN);
                            }
                        }
                        
                        memmove(conn->http2_frame_buffer, conn->http2_frame_buffer + 9 + frame_len, 
                                conn->http2_frame_offset - 9 - frame_len);
                        conn->http2_frame_offset -= 9 + frame_len;
                    } else {
                        break;
                    }
                }
            } else {
                size_t written = ring_buffer_write(&conn->client_read_buf, buf, n);
                LOG_DEBUG("Read %zd bytes from client fd %d (wrote %zu to buffer)", n, conn->client_fd, written);
                
                if (written < (size_t)n) {
                    LOG_WARN("Client read buffer full, data dropped");
                }
            }
        }
        
        if (total_read > 0 && conn->state == CONN_STATE_READING_HEADERS) {
            char peek_buf[8192];
            size_t peek_len = ring_buffer_read_available(&conn->client_read_buf);
            if (peek_len > sizeof(peek_buf)) {
                peek_len = sizeof(peek_buf);
            }
            
            size_t copied = 0;
            for (size_t i = 0; i < peek_len; i++) {
                char c;
                ring_buffer_peek(&conn->client_read_buf, i, &c, 1);
                peek_buf[copied++] = c;
            }
            
            size_t bytes_consumed = 0;
            http_parse_result_t result = http_parse_request(peek_buf, copied, &conn->request, &bytes_consumed);
            
            if (result == HTTP_PARSE_OK) {
                LOG_DEBUG("Parsed request: %s %s", conn->request.method, conn->request.path);
                
                for (size_t i = 0; i < bytes_consumed; i++) {
                    char c;
                    ring_buffer_read(&conn->client_read_buf, &c, 1);
                }
                
                struct backend *backend = lb_pick_backend(listener->lb_state);
                if (!backend) {
                    LOG_ERROR("No available backends");
                    conn->state = CONN_STATE_ERROR;
                    return;
                }
                
                int backend_count = config_get_backend_count(listener->lb_state->config);
                for (int i = 0; i < backend_count; i++) {
                    if (config_get_backend(listener->lb_state->config, i) == backend) {
                        conn->backend_index = i;
                        break;
                    }
                }
                
                conn->backend_fd = connect_to_backend(listener, backend, conn);
                if (conn->backend_fd < 0) {
                    LOG_ERROR("Failed to connect to backend %s:%d", backend->host, backend->port);
                    lb_mark_backend_down(listener->lb_state, backend);
                    conn->state = CONN_STATE_ERROR;
                    return;
                }
                
                LOG_INFO("Initiated connection to backend %s:%d (fd=%d)", backend->host, backend->port, conn->backend_fd);
                
                conn->backend_ctx.type = EVENT_TYPE_BACKEND;
                conn->backend_ctx.conn = conn;
                
                struct epoll_event ev;
                ev.events = EPOLLOUT | EPOLLET;
                ev.data.ptr = &conn->backend_ctx;
                if (epoll_ctl(listener->epoll_fd, EPOLL_CTL_ADD, conn->backend_fd, &ev) < 0) {
                    LOG_ERROR("Failed to add backend socket to epoll");
                    close(conn->backend_fd);
                    conn->backend_fd = -1;
                    conn->state = CONN_STATE_ERROR;
                    return;
                }
                
                conn->state = CONN_STATE_CONNECTING_BACKEND;
            } else if (result == HTTP_PARSE_ERROR) {
                LOG_ERROR("HTTP parse error");
                conn->state = CONN_STATE_ERROR;
            }
        }
    }
    
    if (events & EPOLLOUT) {
        if (conn->state == CONN_STATE_CONNECTING_BACKEND && conn->backend_fd >= 0) {
            int error = 0;
            socklen_t len = sizeof(error);
            if (getsockopt(conn->backend_fd, SOL_SOCKET, SO_ERROR, &error, &len) < 0) {
                LOG_ERROR("getsockopt failed for backend fd %d", conn->backend_fd);
                conn->state = CONN_STATE_ERROR;
                return;
            }
            
            if (error != 0) {
                LOG_ERROR("Backend connection failed: %s", strerror(error));
                conn->state = CONN_STATE_ERROR;
                return;
            }
            
            LOG_INFO("Backend connection established (fd=%d)", conn->backend_fd);
            
            struct epoll_event ev;
            ev.events = EPOLLIN | EPOLLOUT | EPOLLET;
            ev.data.ptr = &conn->backend_ctx;
            if (epoll_ctl(listener->epoll_fd, EPOLL_CTL_MOD, conn->backend_fd, &ev) < 0) {
                LOG_ERROR("Failed to modify backend socket events");
                conn->state = CONN_STATE_ERROR;
                return;
            }
            
            conn->state = CONN_STATE_FORWARDING;
        } else if (conn->state == CONN_STATE_FORWARDING && conn->backend_fd >= 0) {
            if (conn_has_client_data(conn)) {
                char buf[4096];
                size_t to_read = ring_buffer_read_available(&conn->client_read_buf);
                if (to_read > sizeof(buf)) {
                    to_read = sizeof(buf);
                }
                
                size_t available = to_read - conn->client_write_offset;
                if (available == 0) {
                    conn->client_write_offset = 0;
                    char temp_buf[4096];
                    size_t to_consume = to_read > sizeof(temp_buf) ? sizeof(temp_buf) : to_read;
                    ring_buffer_read(&conn->client_read_buf, temp_buf, to_consume);
                    conn->state = CONN_STATE_WAITING_BACKEND_RESPONSE;
                    conn->backend_needs_write = false;
                } else {
                    size_t n = available > sizeof(buf) ? sizeof(buf) : available;
                    ring_buffer_peek(&conn->client_read_buf, conn->client_write_offset, buf, n);
                    ssize_t sent = write(conn->backend_fd, buf, n);
                    
                    if (sent < 0) {
                        if (errno == EAGAIN || errno == EWOULDBLOCK) {
                            conn->backend_needs_write = true;
                        } else {
                            LOG_ERROR("Write error on backend fd %d: %s", conn->backend_fd, strerror(errno));
                            conn->state = CONN_STATE_ERROR;
                        }
                    } else if ((size_t)sent < n) {
                        conn->client_write_offset += sent;
                        conn->backend_needs_write = true;
                        LOG_DEBUG("Partial write to backend fd %d: %zd/%zu bytes", conn->backend_fd, sent, n);
                    } else {
                        conn->client_write_offset += sent;
                        conn->backend_needs_write = false;
                        LOG_DEBUG("Wrote %zd bytes to backend fd %d", sent, conn->backend_fd);
                    }
                }
            } else {
                conn->state = CONN_STATE_WAITING_BACKEND_RESPONSE;
            }
        } else if (conn_has_backend_data(conn)) {
            char buf[4096];
            size_t to_read = ring_buffer_read_available(&conn->backend_read_buf);
            if (to_read > sizeof(buf)) {
                to_read = sizeof(buf);
            }
            
            size_t available = to_read - conn->backend_write_offset;
            if (available == 0) {
                conn->backend_write_offset = 0;
                char temp_buf[4096];
                size_t to_consume = to_read > sizeof(temp_buf) ? sizeof(temp_buf) : to_read;
                ring_buffer_read(&conn->backend_read_buf, temp_buf, to_consume);
                conn->client_needs_write = false;
            } else {
                size_t n = available > sizeof(buf) ? sizeof(buf) : available;
                ring_buffer_peek(&conn->backend_read_buf, conn->backend_write_offset, buf, n);
                ssize_t sent = write(conn->client_fd, buf, n);
                
                if (sent < 0) {
                    if (errno == EAGAIN || errno == EWOULDBLOCK) {
                        conn->client_needs_write = true;
                    } else {
                        LOG_ERROR("Write error on client fd %d: %s", conn->client_fd, strerror(errno));
                        conn->state = CONN_STATE_ERROR;
                    }
                } else if ((size_t)sent < n) {
                    conn->backend_write_offset += sent;
                    conn->client_needs_write = true;
                    LOG_DEBUG("Partial write to client fd %d: %zd/%zu bytes", conn->client_fd, sent, n);
                } else {
                    conn->backend_write_offset += sent;
                    conn->client_needs_write = false;
                    LOG_DEBUG("Wrote %zd bytes to client fd %d", sent, conn->client_fd);
                }
            }
        }
    }
    
    if (events & (EPOLLERR | EPOLLHUP)) {
        LOG_INFO("Error or hangup on client fd %d", conn->client_fd);
        conn->state = CONN_STATE_DONE;
    }
}

static void handle_backend_event(listener_t *listener, conn_t *conn, uint32_t events) {
    if (events & EPOLLIN) {
        char buf[4096];
        ssize_t total_read = 0;
        
        while (1) {
            ssize_t n = read(conn->backend_fd, buf, sizeof(buf));
            
            if (n < 0) {
                if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    break;
                }
                LOG_ERROR("Read error on backend fd %d: %s", conn->backend_fd, strerror(errno));
                conn->state = CONN_STATE_ERROR;
                return;
            } else if (n == 0) {
                LOG_INFO("Backend closed connection (fd=%d)", conn->backend_fd);
                conn->state = CONN_STATE_DONE;
                return;
            }
            
            total_read += n;
            size_t written = ring_buffer_write(&conn->backend_read_buf, buf, n);
            LOG_DEBUG("Read %zd bytes from backend fd %d (wrote %zu to buffer)", n, conn->backend_fd, written);
            
            if (written < (size_t)n) {
                LOG_WARN("Backend read buffer full, data dropped");
            }
        }
        
        if (total_read > 0 && conn->state == CONN_STATE_WAITING_BACKEND_RESPONSE) {
            conn->state = CONN_STATE_READING_RESPONSE_HEADERS;
            
            char peek_buf[8192];
            size_t peek_len = ring_buffer_read_available(&conn->backend_read_buf);
            if (peek_len > sizeof(peek_buf)) {
                peek_len = sizeof(peek_buf);
            }
            
            size_t copied = 0;
            for (size_t i = 0; i < peek_len; i++) {
                char c;
                ring_buffer_peek(&conn->backend_read_buf, i, &c, 1);
                peek_buf[copied++] = c;
            }
            
            size_t bytes_consumed = 0;
            http_parse_result_t result = http_parse_response(peek_buf, copied, &conn->response, &bytes_consumed);
            
            if (result == HTTP_PARSE_OK) {
                LOG_DEBUG("Parsed response: %d %s", conn->response.status_code, conn->response.reason);
                
                char temp_buf[8192];
                size_t to_consume = bytes_consumed > sizeof(temp_buf) ? sizeof(temp_buf) : bytes_consumed;
                ring_buffer_read(&conn->backend_read_buf, temp_buf, to_consume);
                
                conn->state = CONN_STATE_READING_RESPONSE_BODY;
            } else if (result == HTTP_PARSE_ERROR) {
                LOG_ERROR("HTTP response parse error");
                conn->state = CONN_STATE_ERROR;
            }
        }
    }
    
    if (events & EPOLLOUT) {
        if (conn->state == CONN_STATE_FORWARDING && conn_has_client_data(conn)) {
            char buf[4096];
            size_t to_read = ring_buffer_read_available(&conn->client_read_buf);
            if (to_read > sizeof(buf)) {
                to_read = sizeof(buf);
            }
            
            size_t available = to_read - conn->client_write_offset;
            if (available == 0) {
                conn->client_write_offset = 0;
                char temp_buf[4096];
                size_t to_consume = to_read > sizeof(temp_buf) ? sizeof(temp_buf) : to_read;
                ring_buffer_read(&conn->client_read_buf, temp_buf, to_consume);
                conn->state = CONN_STATE_WAITING_BACKEND_RESPONSE;
                conn->backend_needs_write = false;
            } else {
                size_t n = available > sizeof(buf) ? sizeof(buf) : available;
                ring_buffer_peek(&conn->client_read_buf, conn->client_write_offset, buf, n);
                ssize_t sent = write(conn->backend_fd, buf, n);
                
                if (sent < 0) {
                    if (errno == EAGAIN || errno == EWOULDBLOCK) {
                        conn->backend_needs_write = true;
                    } else {
                        LOG_ERROR("Write error on backend fd %d: %s", conn->backend_fd, strerror(errno));
                        conn->state = CONN_STATE_ERROR;
                    }
                } else if ((size_t)sent < n) {
                    conn->client_write_offset += sent;
                    conn->backend_needs_write = true;
                    LOG_DEBUG("Partial write to backend fd %d: %zd/%zu bytes", conn->backend_fd, sent, n);
                } else {
                    conn->client_write_offset += sent;
                    conn->backend_needs_write = false;
                    LOG_DEBUG("Wrote %zd bytes to backend fd %d", sent, conn->backend_fd);
                }
            }
        }
    }
    
    if (events & (EPOLLERR | EPOLLHUP)) {
        LOG_INFO("Error or hangup on backend fd %d", conn->backend_fd);
        conn->state = CONN_STATE_DONE;
    }
}

int listener_run(listener_t *listener) {
    struct epoll_event events[MAX_EVENTS];
    
    LOG_INFO("Starting event loop on %s:%d", listener->host, listener->port);
    
    while (listener->running) {
        int nfds = epoll_wait(listener->epoll_fd, events, MAX_EVENTS, -1);
        if (nfds < 0) {
            if (errno == EINTR) {
                continue;
            }
            LOG_ERROR("epoll_wait failed: %s", strerror(errno));
            return -1;
        }
        
        for (int i = 0; i < nfds; i++) {
            event_context_t *ctx = (event_context_t*)events[i].data.ptr;
            if (!ctx) {
                continue;
            }
            
            if (ctx->type == EVENT_TYPE_LISTENER) {
                handle_accept(listener);
            } else if (ctx->type == EVENT_TYPE_CLIENT && ctx->conn) {
                handle_client_event(listener, ctx->conn, events[i].events);
            } else if (ctx->type == EVENT_TYPE_BACKEND && ctx->conn) {
                handle_backend_event(listener, ctx->conn, events[i].events);
            }
        }
        
        conn_t **conn_ptr = &listener->conn_list;
        while (*conn_ptr) {
            conn_t *conn = *conn_ptr;
            
            if (conn->state == CONN_STATE_DONE || conn->state == CONN_STATE_ERROR) {
                conn_release_backend(conn);
                
                // Decrement connection counter
                atomic_fetch_sub(&listener->connection_count, 1);
                
                if (conn->client_fd >= 0) {
                    epoll_ctl(listener->epoll_fd, EPOLL_CTL_DEL, conn->client_fd, NULL);
                }
                if (conn->backend_fd >= 0) {
                    epoll_ctl(listener->epoll_fd, EPOLL_CTL_DEL, conn->backend_fd, NULL);
                    
                    if (conn->pooled_backend && conn->backend_index >= 0) {
                        struct backend *backend = config_get_backend(listener->lb_state->config, conn->backend_index);
                        if (backend) {
                            conn_pool_return(listener->conn_pool, backend, conn->backend_fd);
                            conn->backend_fd = -1;
                        }
                    }
                }
                *conn_ptr = conn->next;
                conn_destroy(conn);
            } else {
                conn_ptr = &conn->next;
            }
        }
    }
    
    return 0;
}
