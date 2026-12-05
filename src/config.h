#ifndef CONFIG_H
#define CONFIG_H

#include <stdint.h>
#include <stdatomic.h>

#define MAX_BACKENDS 32
#define MAX_HOST_LEN 64
#define MAX_PATH_LEN 256

typedef struct {
    char host[MAX_HOST_LEN];
    uint16_t port;
    atomic_int alive;
    uint32_t connections;
} backend_t;

typedef struct {
    char listen_host[MAX_HOST_LEN];
    uint16_t listen_port;
    
    backend_t backends[MAX_BACKENDS];
    int backend_count;
    
    uint32_t timeout_ms;
    uint32_t max_connections;
    
    char config_path[MAX_PATH_LEN];
} config_t;

config_t* config_create(void);
void config_destroy(config_t *config);
int config_load_file(config_t *config, const char *path);
int config_add_backend(config_t *config, const char *host, uint16_t port);
backend_t* config_get_backend(config_t *config, int index);
int config_get_backend_count(config_t *config);

#endif
