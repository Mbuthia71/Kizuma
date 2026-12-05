#ifndef TLS_H
#define TLS_H

#include <openssl/ssl.h>
#include <openssl/err.h>
#include <stdbool.h>

typedef struct {
    SSL_CTX *ctx;
    char cert_path[256];
    char key_path[256];
    bool initialized;
} tls_config_t;

typedef enum {
    TLS_HANDSHAKE_NONE,
    TLS_HANDSHAKE_IN_PROGRESS,
    TLS_HANDSHAKE_COMPLETE,
    TLS_HANDSHAKE_FAILED
} tls_handshake_state_t;

int tls_init(void);
void tls_cleanup(void);
tls_config_t* tls_config_create(const char *cert_path, const char *key_path);
void tls_config_destroy(tls_config_t *config);
int tls_config_reload(tls_config_t *config);
SSL* tls_ssl_create(tls_config_t *config, int fd, bool is_server);
void tls_ssl_destroy(SSL *ssl);
int tls_do_handshake(SSL *ssl, tls_handshake_state_t *state);
int tls_read(SSL *ssl, void *buf, size_t len);
int tls_write(SSL *ssl, const void *buf, size_t len);
bool tls_wants_read(int ssl_error);
bool tls_wants_write(int ssl_error);
tls_config_t* tls_client_config_create(void);

#endif
