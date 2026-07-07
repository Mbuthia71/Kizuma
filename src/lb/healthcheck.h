#ifndef LB_HEALTHCHECK_H
#define LB_HEALTHCHECK_H

#include "../config.h"
#include <pthread.h>

typedef struct {
    config_t *config;
    pthread_t thread;
    int running;
    int interval_ms;
    int timeout_ms;
    char check_path[128];
} healthcheck_t;

healthcheck_t* healthcheck_create(config_t *config);
void healthcheck_destroy(healthcheck_t *hc);
int healthcheck_start(healthcheck_t *hc);
void healthcheck_stop(healthcheck_t *hc);

#endif
