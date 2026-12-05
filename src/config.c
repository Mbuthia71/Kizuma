#include "config.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

config_t* config_create(void) {
    config_t *config = calloc(1, sizeof(config_t));
    if (!config) {
        return NULL;
    }
    
    strncpy(config->listen_host, "0.0.0.0", sizeof(config->listen_host) - 1);
    config->listen_port = 8080;
    config->backend_count = 0;
    config->timeout_ms = 30000;
    config->max_connections = 10000;
    
    return config;
}

void config_destroy(config_t *config) {
    if (config) {
        free(config);
    }
}

int config_load_file(config_t *config, const char *path) {
    FILE *fp = fopen(path, "r");
    if (!fp) {
        fprintf(stderr, "Failed to open config file: %s\n", path);
        return -1;
    }
    
    strncpy(config->config_path, path, sizeof(config->config_path) - 1);
    
    char line[512];
    int line_num = 0;
    while (fgets(line, sizeof(line), fp)) {
        line_num++;
        
        // Check for line truncation
        size_t line_len = strlen(line);
        if (line_len > 0 && line[line_len - 1] != '\n' && !feof(fp)) {
            fprintf(stderr, "Warning: Line %d too long, truncated\n", line_num);
            // Skip rest of the line
            int c;
            while ((c = fgetc(fp)) != '\n' && c != EOF);
            continue;
        }
        char *key = line;
        char *value = strchr(line, '=');
        
        if (!value) {
            continue;
        }
        
        *value = '\0';
        value++;
        
        while (*key == ' ' || *key == '\t') key++;
        char *key_end = key + strlen(key) - 1;
        while (key_end > key && (*key_end == ' ' || *key_end == '\t' || *key_end == '\n' || *key_end == '\r')) {
            *key_end = '\0';
            key_end--;
        }
        
        while (*value == ' ' || *value == '\t') value++;
        char *value_end = value + strlen(value) - 1;
        while (value_end > value && (*value_end == ' ' || *value_end == '\t' || *value_end == '\n' || *value_end == '\r')) {
            *value_end = '\0';
            value_end--;
        }
        
        if (strcmp(key, "listen_host") == 0) {
            strncpy(config->listen_host, value, sizeof(config->listen_host) - 1);
        } else if (strcmp(key, "listen_port") == 0) {
            config->listen_port = (uint16_t)atoi(value);
        } else if (strcmp(key, "timeout_ms") == 0) {
            config->timeout_ms = (uint32_t)atoi(value);
        } else if (strcmp(key, "max_connections") == 0) {
            config->max_connections = (uint32_t)atoi(value);
        } else if (strcmp(key, "backend") == 0) {
            char *colon = strchr(value, ':');
            if (colon) {
                *colon = '\0';
                uint16_t port = (uint16_t)atoi(colon + 1);
                config_add_backend(config, value, port);
            }
        }
    }
    
    fclose(fp);
    return 0;
}

int config_add_backend(config_t *config, const char *host, uint16_t port) {
    if (config->backend_count >= MAX_BACKENDS) {
        return -1;
    }
    
    backend_t *backend = &config->backends[config->backend_count];
    strncpy(backend->host, host, sizeof(backend->host) - 1);
    backend->port = port;
    backend->alive = 1;
    backend->connections = 0;
    
    config->backend_count++;
    return 0;
}

backend_t* config_get_backend(config_t *config, int index) {
    if (index < 0 || index >= config->backend_count) {
        return NULL;
    }
    return &config->backends[index];
}

int config_get_backend_count(config_t *config) {
    return config->backend_count;
}
