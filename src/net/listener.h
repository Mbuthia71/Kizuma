#ifndef LISTENER_H
#define LISTENER_H

#include <stdint.h>
#include <stdbool.h>
#include "../net/conn.h"
#include "../net/conn_pool.h"
#include "../net/tls.h"
#include "../lb/strategy.h"
#include "../config.h"

typedef struct listener listener_t;

listener_t* listener_create(const char *host, uint16_t port, lb_state_t *lb_state);
void listener_destroy(listener_t *conn);
int listener_run(listener_t *listener);
int listener_get_fd(listener_t *listener);
void listener_stop(listener_t *listener);
conn_pool_t* listener_get_pool(listener_t *listener);
int listener_enable_tls(listener_t *listener, const char *cert_path, const char *key_path);

#endif
