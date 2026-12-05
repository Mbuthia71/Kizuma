#ifndef CONN_POOL_H
#define CONN_POOL_H

#include <stdint.h>
#include <stdbool.h>
#include <time.h>
#include "../config.h"

#define POOL_MAX_IDLE_PER_BACKEND 32
#define POOL_IDLE_TIMEOUT_SEC 30

typedef struct pooled_conn {
    int fd;
    time_t last_used;
    struct backend *backend;
    struct pooled_conn *next;
} pooled_conn_t;

typedef struct {
    pooled_conn_t *idle_list;
    int idle_count;
    int total_count;
    int max_connections;
} backend_pool_t;

typedef struct {
    backend_pool_t pools[MAX_BACKENDS];
    int backend_count;
    config_t *config;
} conn_pool_t;

conn_pool_t* conn_pool_create(config_t *config);
void conn_pool_destroy(conn_pool_t *pool);
int conn_pool_get(conn_pool_t *pool, struct backend *backend);
void conn_pool_return(conn_pool_t *pool, struct backend *backend, int fd);
void conn_pool_invalidate_backend(conn_pool_t *pool, struct backend *backend);
void conn_pool_evict_idle(conn_pool_t *pool);

#endif
