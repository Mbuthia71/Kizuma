#include "listener.h"
#include "../util/log.h"
#include "../http/parser.h"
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
    volatile bool running;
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
    
    static event_context_t listener_ctx = { .type = EVENT_TYPE_LISTENER, .conn = NULL };
    struct epoll_event ev;
    ev.events = EPOLLIN | EPOLLET;
    ev.data.ptr = &listener_ctx;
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

static void handle_accept(listener_t *listener) {
    struct sockaddr_in client_addr;
    socklen_t client_len = sizeof(client_addr);
    
    while (1) {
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
        
        char client_ip[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &client_addr.sin_addr, client_ip, sizeof(client_ip));
        LOG_INFO("Accepted connection from %s:%d (fd=%d)", client_ip, ntohs(client_addr.sin_port), client_fd);
    }
}

static int connect_to_backend(struct backend *backend) {
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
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
    
    return fd;
}

static void handle_client_event(listener_t *listener, conn_t *conn, uint32_t events) {
    if (events & EPOLLIN) {
        char buf[4096];
        ssize_t total_read = 0;
        
        while (1) {
            ssize_t n = read(conn->client_fd, buf, sizeof(buf));
            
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
            size_t written = ring_buffer_write(&conn->client_read_buf, buf, n);
            LOG_DEBUG("Read %zd bytes from client fd %d (wrote %zu to buffer)", n, conn->client_fd, written);
            
            if (written < (size_t)n) {
                LOG_WARN("Client read buffer full, data dropped");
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
                ring_buffer_read(&conn->client_read_buf, &c, 1);
                peek_buf[copied++] = c;
                ring_buffer_write(&conn->client_write_buf, &c, 1);
            }
            
            size_t bytes_consumed = 0;
            http_parse_result_t result = http_parse_request(peek_buf, copied, &conn->request, &bytes_consumed);
            
            if (result == HTTP_PARSE_OK) {
                LOG_DEBUG("Parsed request: %s %s", conn->request.method, conn->request.path);
                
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
                
                conn->backend_fd = connect_to_backend(backend);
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
                
                size_t n = ring_buffer_read(&conn->client_read_buf, buf, to_read);
                ssize_t sent = write(conn->backend_fd, buf, n);
                
                if (sent < 0) {
                    if (errno == EAGAIN || errno == EWOULDBLOCK) {
                        ring_buffer_write(&conn->client_read_buf, buf, n);
                        conn->backend_needs_write = true;
                    } else {
                        LOG_ERROR("Write error on backend fd %d: %s", conn->backend_fd, strerror(errno));
                        conn->state = CONN_STATE_ERROR;
                    }
                } else if ((size_t)sent < n) {
                    ring_buffer_write(&conn->client_read_buf, buf + sent, n - sent);
                    conn->backend_needs_write = true;
                    LOG_DEBUG("Partial write to backend fd %d: %zd/%zu bytes", conn->backend_fd, sent, n);
                } else {
                    conn->backend_needs_write = false;
                    LOG_DEBUG("Wrote %zd bytes to backend fd %d", sent, conn->backend_fd);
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
            
            size_t n = ring_buffer_read(&conn->backend_read_buf, buf, to_read);
            ssize_t sent = write(conn->client_fd, buf, n);
            
            if (sent < 0) {
                if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    ring_buffer_write(&conn->backend_read_buf, buf, n);
                    conn->client_needs_write = true;
                } else {
                    LOG_ERROR("Write error on client fd %d: %s", conn->client_fd, strerror(errno));
                    conn->state = CONN_STATE_ERROR;
                }
            } else if ((size_t)sent < n) {
                ring_buffer_write(&conn->backend_read_buf, buf + sent, n - sent);
                conn->client_needs_write = true;
                LOG_DEBUG("Partial write to client fd %d: %zd/%zu bytes", conn->client_fd, sent, n);
            } else {
                conn->client_needs_write = false;
                LOG_DEBUG("Wrote %zd bytes to client fd %d", sent, conn->client_fd);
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
                ring_buffer_read(&conn->backend_read_buf, &c, 1);
                peek_buf[copied++] = c;
                ring_buffer_write(&conn->backend_write_buf, &c, 1);
            }
            
            size_t bytes_consumed = 0;
            http_parse_result_t result = http_parse_response(peek_buf, copied, &conn->response, &bytes_consumed);
            
            if (result == HTTP_PARSE_OK) {
                LOG_DEBUG("Parsed response: %d %s", conn->response.status_code, conn->response.reason);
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
            
            size_t n = ring_buffer_read(&conn->client_read_buf, buf, to_read);
            ssize_t sent = write(conn->backend_fd, buf, n);
            
            if (sent < 0) {
                if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    ring_buffer_write(&conn->client_read_buf, buf, n);
                    conn->backend_needs_write = true;
                } else {
                    LOG_ERROR("Write error on backend fd %d: %s", conn->backend_fd, strerror(errno));
                    conn->state = CONN_STATE_ERROR;
                }
            } else if ((size_t)sent < n) {
                ring_buffer_write(&conn->client_read_buf, buf + sent, n - sent);
                conn->backend_needs_write = true;
                LOG_DEBUG("Partial write to backend fd %d: %zd/%zu bytes", conn->backend_fd, sent, n);
            } else {
                conn->backend_needs_write = false;
                LOG_DEBUG("Wrote %zd bytes to backend fd %d", sent, conn->backend_fd);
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
                
                if (conn->client_fd >= 0) {
                    epoll_ctl(listener->epoll_fd, EPOLL_CTL_DEL, conn->client_fd, NULL);
                }
                if (conn->backend_fd >= 0) {
                    epoll_ctl(listener->epoll_fd, EPOLL_CTL_DEL, conn->backend_fd, NULL);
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
