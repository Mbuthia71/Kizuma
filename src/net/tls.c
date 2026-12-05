#include "tls.h"
#include "../util/log.h"
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static bool tls_global_initialized = false;

int tls_init(void) {
    if (tls_global_initialized) {
        return 0;
    }
    
    SSL_library_init();
    SSL_load_error_strings();
    OpenSSL_add_all_algorithms();
    
    tls_global_initialized = true;
    LOG_INFO("OpenSSL initialized");
    return 0;
}

void tls_cleanup(void) {
    if (tls_global_initialized) {
        EVP_cleanup();
        ERR_free_strings();
        tls_global_initialized = false;
    }
}

tls_config_t* tls_config_create(const char *cert_path, const char *key_path) {
    if (!tls_global_initialized) {
        tls_init();
    }
    
    tls_config_t *config = calloc(1, sizeof(tls_config_t));
    if (!config) {
        return NULL;
    }
    
    const SSL_METHOD *method = TLS_server_method();
    if (!method) {
        LOG_ERROR("Failed to get TLS server method");
        free(config);
        return NULL;
    }
    
    config->ctx = SSL_CTX_new(method);
    if (!config->ctx) {
        LOG_ERROR("Failed to create SSL_CTX");
        free(config);
        return NULL;
    }
    
    SSL_CTX_set_options(config->ctx, SSL_OP_NO_SSLv2 | SSL_OP_NO_SSLv3 | SSL_OP_NO_COMPRESSION);
    SSL_CTX_set_mode(config->ctx, SSL_MODE_ENABLE_PARTIAL_WRITE | SSL_MODE_ACCEPT_MOVING_WRITE_BUFFER);
    
    strncpy(config->cert_path, cert_path, sizeof(config->cert_path) - 1);
    strncpy(config->key_path, key_path, sizeof(config->key_path) - 1);
    
    if (SSL_CTX_use_certificate_file(config->ctx, cert_path, SSL_FILETYPE_PEM) != 1) {
        LOG_ERROR("Failed to load certificate: %s", cert_path);
        SSL_CTX_free(config->ctx);
        free(config);
        return NULL;
    }
    
    if (SSL_CTX_use_PrivateKey_file(config->ctx, key_path, SSL_FILETYPE_PEM) != 1) {
        LOG_ERROR("Failed to load private key: %s", key_path);
        SSL_CTX_free(config->ctx);
        free(config);
        return NULL;
    }
    
    if (SSL_CTX_check_private_key(config->ctx) != 1) {
        LOG_ERROR("Private key does not match certificate");
        SSL_CTX_free(config->ctx);
        free(config);
        return NULL;
    }
    
    config->initialized = true;
    LOG_INFO("TLS config created: cert=%s, key=%s", cert_path, key_path);
    return config;
}

void tls_config_destroy(tls_config_t *config) {
    if (!config) {
        return;
    }
    
    if (config->ctx) {
        SSL_CTX_free(config->ctx);
    }
    
    free(config);
}

int tls_config_reload(tls_config_t *config) {
    if (!config || !config->ctx) {
        return -1;
    }
    
    if (SSL_CTX_use_certificate_file(config->ctx, config->cert_path, SSL_FILETYPE_PEM) != 1) {
        LOG_ERROR("Failed to reload certificate: %s", config->cert_path);
        return -1;
    }
    
    if (SSL_CTX_use_PrivateKey_file(config->ctx, config->key_path, SSL_FILETYPE_PEM) != 1) {
        LOG_ERROR("Failed to reload private key: %s", config->key_path);
        return -1;
    }
    
    if (SSL_CTX_check_private_key(config->ctx) != 1) {
        LOG_ERROR("Private key does not match certificate after reload");
        return -1;
    }
    
    LOG_INFO("TLS config reloaded successfully");
    return 0;
}

SSL* tls_ssl_create(tls_config_t *config, int fd, bool is_server) {
    if (!config || !config->ctx) {
        return NULL;
    }
    
    SSL *ssl = SSL_new(config->ctx);
    if (!ssl) {
        LOG_ERROR("Failed to create SSL object");
        return NULL;
    }
    
    if (SSL_set_fd(ssl, fd) != 1) {
        LOG_ERROR("Failed to set SSL file descriptor");
        SSL_free(ssl);
        return NULL;
    }
    
    if (is_server) {
        SSL_set_accept_state(ssl);
    } else {
        SSL_set_connect_state(ssl);
    }
    
    return ssl;
}

void tls_ssl_destroy(SSL *ssl) {
    if (ssl) {
        SSL_free(ssl);
    }
}

int tls_do_handshake(SSL *ssl, tls_handshake_state_t *state) {
    if (!ssl || !state) {
        return -1;
    }
    
    *state = TLS_HANDSHAKE_IN_PROGRESS;
    
    int ret = SSL_do_handshake(ssl);
    if (ret == 1) {
        *state = TLS_HANDSHAKE_COMPLETE;
        return 0;
    }
    
    int err = SSL_get_error(ssl, ret);
    
    if (err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE) {
        return err;
    }
    
    if (err == SSL_ERROR_ZERO_RETURN) {
        LOG_DEBUG("TLS handshake: peer closed connection");
        *state = TLS_HANDSHAKE_FAILED;
        return -1;
    }
    
    LOG_ERROR("TLS handshake failed: %d", err);
    *state = TLS_HANDSHAKE_FAILED;
    return -1;
}

int tls_read(SSL *ssl, void *buf, size_t len) {
    if (!ssl || !buf || len == 0) {
        return -1;
    }
    
    int ret = SSL_read(ssl, buf, len);
    if (ret > 0) {
        return ret;
    }
    
    int err = SSL_get_error(ssl, ret);
    
    if (err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE) {
        return err;
    }
    
    if (err == SSL_ERROR_ZERO_RETURN) {
        return 0;
    }
    
    return -1;
}

int tls_write(SSL *ssl, const void *buf, size_t len) {
    if (!ssl || !buf || len == 0) {
        return -1;
    }
    
    int ret = SSL_write(ssl, buf, len);
    if (ret > 0) {
        return ret;
    }
    
    int err = SSL_get_error(ssl, ret);
    
    if (err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE) {
        return err;
    }
    
    return -1;
}

bool tls_wants_read(int ssl_error) {
    return ssl_error == SSL_ERROR_WANT_READ;
}

bool tls_wants_write(int ssl_error) {
    return ssl_error == SSL_ERROR_WANT_WRITE;
}

tls_config_t* tls_client_config_create(void) {
    if (!tls_global_initialized) {
        tls_init();
    }
    
    tls_config_t *config = calloc(1, sizeof(tls_config_t));
    if (!config) {
        return NULL;
    }
    
    const SSL_METHOD *method = TLS_client_method();
    if (!method) {
        LOG_ERROR("Failed to get TLS client method");
        free(config);
        return NULL;
    }
    
    config->ctx = SSL_CTX_new(method);
    if (!config->ctx) {
        LOG_ERROR("Failed to create SSL_CTX for client");
        free(config);
        return NULL;
    }
    
    SSL_CTX_set_options(config->ctx, SSL_OP_NO_SSLv2 | SSL_OP_NO_SSLv3 | SSL_OP_NO_COMPRESSION);
    SSL_CTX_set_mode(config->ctx, SSL_MODE_ENABLE_PARTIAL_WRITE | SSL_MODE_ACCEPT_MOVING_WRITE_BUFFER);
    
    SSL_CTX_set_verify(config->ctx, SSL_VERIFY_NONE, NULL);
    
    config->initialized = true;
    LOG_INFO("TLS client config created");
    return config;
}
