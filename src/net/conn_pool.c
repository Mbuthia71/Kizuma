#include "conn_pool.h"
#include "../util/log.h"
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>

static int set_nonblocking(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags == -1) {
        return -1;
    }
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

conn_pool_t* conn_pool_create(config_t *config) {
    conn_pool_t *pool = calloc(1, sizeof(conn_pool_t));
    if (!pool) {
        return NULL;
    }
    
    pool->config = config;
    pool->backend_count = config_get_backend_count(config);
    
    for (int i = 0; i < pool->backend_count; i++) {
        pool->pools[i].idle_list = NULL;
        pool->pools[i].idle_count = 0;
        pool->pools[i].total_count = 0;
        pool->pools[i].max_connections = 100;
    }
    
    LOG_INFO("Connection pool created for %d backends", pool->backend_count);
    return pool;
}

void conn_pool_destroy(conn_pool_t *pool) {
    if (!pool) {
        return;
    }
    
    for (int i = 0; i < pool->backend_count; i++) {
        pooled_conn_t *conn = pool->pools[i].idle_list;
        while (conn) {
            pooled_conn_t *next = conn->next;
            if (conn->fd >= 0) {
                close(conn->fd);
            }
            free(conn);
            conn = next;
        }
    }
    
    free(pool);
}

static int get_backend_index(conn_pool_t *pool, struct backend *backend) {
    for (int i = 0; i < pool->backend_count; i++) {
        if (config_get_backend(pool->config, i) == backend) {
            return i;
        }
    }
    return -1;
}

static int create_new_connection(struct backend *backend) {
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

int conn_pool_get(conn_pool_t *pool, struct backend *backend) {
    int backend_idx = get_backend_index(pool, backend);
    if (backend_idx < 0) {
        return -1;
    }
    
    backend_pool_t *bpool = &pool->pools[backend_idx];
    
    if (bpool->total_count >= bpool->max_connections) {
        LOG_WARN("Backend %s:%d at connection limit (%d)", 
                 backend->host, backend->port, bpool->max_connections);
    }
    
    if (bpool->idle_list) {
        pooled_conn_t *pconn = bpool->idle_list;
        bpool->idle_list = pconn->next;
        bpool->idle_count--;
        
        int fd = pconn->fd;
        free(pconn);
        
        LOG_DEBUG("Reusing pooled connection to %s:%d (fd=%d, idle=%d)", 
                  backend->host, backend->port, fd, bpool->idle_count);
        return fd;
    }
    
    int fd = create_new_connection(backend);
    if (fd >= 0) {
        bpool->total_count++;
        LOG_DEBUG("Created new connection to %s:%d (fd=%d, total=%d)", 
                  backend->host, backend->port, fd, bpool->total_count);
    }
    
    return fd;
}

void conn_pool_return(conn_pool_t *pool, struct backend *backend, int fd) {
    if (fd < 0) {
        return;
    }
    
    int backend_idx = get_backend_index(pool, backend);
    if (backend_idx < 0) {
        close(fd);
        return;
    }
    
    backend_pool_t *bpool = &pool->pools[backend_idx];
    
    if (bpool->idle_count >= POOL_MAX_IDLE_PER_BACKEND) {
        LOG_DEBUG("Pool full, closing connection to %s:%d (fd=%d)", 
                  backend->host, backend->port, fd);
        close(fd);
        bpool->total_count--;
        return;
    }
    
    pooled_conn_t *pconn = calloc(1, sizeof(pooled_conn_t));
    if (!pconn) {
        close(fd);
        bpool->total_count--;
        return;
    }
    
    pconn->fd = fd;
    pconn->backend = backend;
    pconn->last_used = time(NULL);
    pconn->next = bpool->idle_list;
    bpool->idle_list = pconn;
    bpool->idle_count++;
    
    LOG_DEBUG("Returned connection to pool %s:%d (fd=%d, idle=%d)", 
              backend->host, backend->port, fd, bpool->idle_count);
}

void conn_pool_invalidate_backend(conn_pool_t *pool, struct backend *backend) {
    int backend_idx = get_backend_index(pool, backend);
    if (backend_idx < 0) {
        return;
    }
    
    backend_pool_t *bpool = &pool->pools[backend_idx];
    pooled_conn_t *conn = bpool->idle_list;
    
    int closed = 0;
    while (conn) {
        pooled_conn_t *next = conn->next;
        if (conn->fd >= 0) {
            close(conn->fd);
            closed++;
        }
        free(conn);
        conn = next;
    }
    
    bpool->idle_list = NULL;
    bpool->idle_count = 0;
    bpool->total_count = 0;
    
    LOG_INFO("Invalidated %d pooled connections for backend %s:%d", 
             closed, backend->host, backend->port);
}

void conn_pool_evict_idle(conn_pool_t *pool) {
    time_t now = time(NULL);
    
    for (int i = 0; i < pool->backend_count; i++) {
        backend_pool_t *bpool = &pool->pools[i];
        pooled_conn_t **prev = &bpool->idle_list;
        pooled_conn_t *conn = bpool->idle_list;
        
        int evicted = 0;
        while (conn) {
            if (now - conn->last_used >= POOL_IDLE_TIMEOUT_SEC) {
                *prev = conn->next;
                if (conn->fd >= 0) {
                    close(conn->fd);
                }
                free(conn);
                bpool->idle_count--;
                bpool->total_count--;
                evicted++;
                conn = *prev;
            } else {
                prev = &conn->next;
                conn = conn->next;
            }
        }
        
        if (evicted > 0) {
            LOG_DEBUG("Evicted %d idle connections from pool %d", evicted, i);
        }
    }
}
