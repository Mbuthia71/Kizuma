#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>

#include "config.h"
#include "net/listener.h"
#include "lb/strategy.h"
#include "lb/healthcheck.h"
#include "util/log.h"

static listener_t *g_listener = NULL;

static void signal_handler(int sig) {
    (void)sig;
    if (g_listener) {
        listener_stop(g_listener);
    }
}

static void print_usage(const char *prog_name) {
    printf("Usage: %s [OPTIONS]\n", prog_name);
    printf("\nOptions:\n");
    printf("  -c <config>    Path to configuration file\n");
    printf("  -h <host>      Listen host (default: 0.0.0.0)\n");
    printf("  -p <port>      Listen port (default: 8080)\n");
    printf("  -v             Enable verbose logging\n");
    printf("  -h, --help     Show this help message\n");
}

int main(int argc, char *argv[]) {
    const char *config_path = NULL;
    const char *listen_host = "0.0.0.0";
    uint16_t listen_port = 8080;
    log_level_t log_level = LOG_LEVEL_INFO;
    
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-c") == 0 && i + 1 < argc) {
            config_path = argv[++i];
        } else if (strcmp(argv[i], "-h") == 0 && i + 1 < argc) {
            listen_host = argv[++i];
        } else if (strcmp(argv[i], "-p") == 0 && i + 1 < argc) {
            listen_port = (uint16_t)atoi(argv[++i]);
        } else if (strcmp(argv[i], "-v") == 0) {
            log_level = LOG_LEVEL_DEBUG;
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-help") == 0) {
            print_usage(argv[0]);
            return 0;
        } else {
            fprintf(stderr, "Unknown option: %s\n", argv[i]);
            print_usage(argv[0]);
            return 1;
        }
    }
    
    log_init(log_level);
    
    config_t *config = config_create();
    if (!config) {
        LOG_ERROR("Failed to create config");
        return 1;
    }
    
    if (config_path) {
        if (config_load_file(config, config_path) < 0) {
            LOG_ERROR("Failed to load config file: %s", config_path);
            config_destroy(config);
            return 1;
        }
        LOG_INFO("Loaded config from: %s", config_path);
    } else {
        strncpy(config->listen_host, listen_host, sizeof(config->listen_host) - 1);
        config->listen_port = listen_port;
        LOG_INFO("Using default config (no config file specified)");
    }
    
    if (config_get_backend_count(config) == 0) {
        LOG_WARN("No backends configured in config");
    }
    
    lb_state_t *lb_state = lb_state_create(config, lb_round_robin_strategy());
    if (!lb_state) {
        LOG_ERROR("Failed to create load balancer state");
        config_destroy(config);
        return 1;
    }
    
    healthcheck_t *hc = healthcheck_create(config);
    if (!hc) {
        LOG_ERROR("Failed to create health checker");
        lb_state_destroy(lb_state);
        config_destroy(config);
        return 1;
    }
    
    if (healthcheck_start(hc) < 0) {
        LOG_ERROR("Failed to start health checker");
        healthcheck_destroy(hc);
        lb_state_destroy(lb_state);
        config_destroy(config);
        return 1;
    }
    
    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);
    
    g_listener = listener_create(config->listen_host, config->listen_port, lb_state);
    if (!g_listener) {
        LOG_ERROR("Failed to create listener");
        healthcheck_stop(hc);
        healthcheck_destroy(hc);
        lb_state_destroy(lb_state);
        config_destroy(config);
        return 1;
    }
    
    LOG_INFO("Kizuma reverse proxy starting on %s:%d", config->listen_host, config->listen_port);
    LOG_INFO("Configured %d backend(s)", config_get_backend_count(config));
    LOG_INFO("Load balancing strategy: round-robin");
    
    int result = listener_run(g_listener);
    
    LOG_INFO("Shutting down...");
    healthcheck_stop(hc);
    healthcheck_destroy(hc);
    listener_destroy(g_listener);
    lb_state_destroy(lb_state);
    config_destroy(config);
    
    return result;
}
