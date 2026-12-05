#include "healthcheck.h"
#include "../util/log.h"
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <time.h>

healthcheck_t* healthcheck_create(config_t *config) {
    healthcheck_t *hc = calloc(1, sizeof(healthcheck_t));
    if (!hc) {
        return NULL;
    }
    
    hc->config = config;
    hc->running = 0;
    hc->interval_ms = 5000;
    hc->timeout_ms = 2000;
    strncpy(hc->check_path, "/health", sizeof(hc->check_path) - 1);
    
    return hc;
}

void healthcheck_destroy(healthcheck_t *hc) {
    if (!hc) {
        return;
    }
    
    if (hc->running) {
        healthcheck_stop(hc);
    }
    
    free(hc);
}

static int check_backend(const char *host, uint16_t port, int timeout_ms) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }
    
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (inet_pton(AF_INET, host, &addr.sin_addr) <= 0) {
        close(fd);
        return -1;
    }
    
    struct timeval tv;
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    
    if (connect(fd, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        close(fd);
        return 0;
    }
    
    close(fd);
    return 1;
}

static void* healthcheck_thread(void *arg) {
    healthcheck_t *hc = (healthcheck_t*)arg;
    
    LOG_INFO("Health check thread started");
    
    while (hc->running) {
        int backend_count = config_get_backend_count(hc->config);
        
        for (int i = 0; i < backend_count; i++) {
            if (!hc->running) {
                break;
            }
            
            backend_t *backend = config_get_backend(hc->config, i);
            if (!backend) {
                continue;
            }
            
            int result = check_backend(backend->host, backend->port, hc->timeout_ms);
            
            if (result > 0) {
                int prev_alive = atomic_exchange(&backend->alive, 1);
                if (!prev_alive) {
                    LOG_INFO("Backend %s:%d is UP", backend->host, backend->port);
                }
            } else {
                int prev_alive = atomic_exchange(&backend->alive, 0);
                if (prev_alive) {
                    LOG_WARN("Backend %s:%d is DOWN", backend->host, backend->port);
                }
            }
        }
        
        if (!hc->running) {
            break;
        }
        
        usleep(hc->interval_ms * 1000);
    }
    
    LOG_INFO("Health check thread stopped");
    return NULL;
}

int healthcheck_start(healthcheck_t *hc) {
    if (!hc || hc->running) {
        return -1;
    }
    
    hc->running = 1;
    
    if (pthread_create(&hc->thread, NULL, healthcheck_thread, hc) != 0) {
        LOG_ERROR("Failed to create health check thread");
        hc->running = 0;
        return -1;
    }
    
    return 0;
}

void healthcheck_stop(healthcheck_t *hc) {
    if (!hc || !hc->running) {
        return;
    }
    
    hc->running = 0;
    pthread_join(hc->thread, NULL);
}
