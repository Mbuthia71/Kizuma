#ifndef HTTP_PARSER_H
#define HTTP_PARSER_H

#include <stddef.h>
#include <stdint.h>

#define MAX_METHOD_LEN 8
#define MAX_PATH_LEN 256
#define MAX_HEADER_NAME_LEN 64
#define MAX_HEADER_VALUE_LEN 256
#define MAX_HEADERS 32

typedef enum {
    HTTP_PARSE_OK,
    HTTP_PARSE_INCOMPLETE,
    HTTP_PARSE_ERROR
} http_parse_result_t;

typedef struct {
    char name[MAX_HEADER_NAME_LEN];
    char value[MAX_HEADER_VALUE_LEN];
} http_header_t;

typedef struct {
    char method[MAX_METHOD_LEN];
    char path[MAX_PATH_LEN];
    char version[16];
    
    http_header_t headers[MAX_HEADERS];
    int header_count;
    
    size_t content_length;
    int chunked_encoding;
    int keep_alive;
} http_request_t;

typedef struct {
    char version[16];
    int status_code;
    char reason[64];
    
    http_header_t headers[MAX_HEADERS];
    int header_count;
    
    size_t content_length;
    int chunked_encoding;
    int keep_alive;
} http_response_t;

void http_request_init(http_request_t *req);
void http_response_init(http_response_t *resp);
http_parse_result_t http_parse_request(const char *data, size_t len, http_request_t *req, size_t *bytes_consumed);
http_parse_result_t http_parse_response(const char *data, size_t len, http_response_t *resp, size_t *bytes_consumed);
const char* http_get_header(const http_header_t *headers, int count, const char *name);

#endif
