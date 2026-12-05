#include "parser.h"
#include <string.h>
#include <ctype.h>
#include <stdlib.h>

void http_request_init(http_request_t *req) {
    memset(req, 0, sizeof(http_request_t));
}

void http_response_init(http_response_t *resp) {
    memset(resp, 0, sizeof(http_response_t));
}

static const char* find_line_end(const char *data, size_t len) {
    if (len < 2) {
        return NULL;
    }
    
    for (size_t i = 0; i < len - 1; i++) {
        if (data[i] == '\r' && data[i + 1] == '\n') {
            return data + i;
        }
    }
    return NULL;
}

static int parse_request_line(const char *line, size_t len, http_request_t *req) {
    const char *method_end = memchr(line, ' ', len);
    if (!method_end) return -1;
    
    size_t method_len = method_end - line;
    if (method_len >= MAX_METHOD_LEN) return -1;
    memcpy(req->method, line, method_len);
    req->method[method_len] = '\0';
    
    const char *path_start = method_end + 1;
    const char *path_end = memchr(path_start, ' ', len - (path_start - line));
    if (!path_end) return -1;
    
    size_t path_len = path_end - path_start;
    if (path_len >= MAX_PATH_LEN) return -1;
    memcpy(req->path, path_start, path_len);
    req->path[path_len] = '\0';
    
    const char *version_start = path_end + 1;
    size_t version_len = len - (version_start - line);
    if (version_len >= sizeof(req->version)) return -1;
    memcpy(req->version, version_start, version_len);
    req->version[version_len] = '\0';
    
    return 0;
}

static int parse_status_line(const char *line, size_t len, http_response_t *resp) {
    const char *version_end = memchr(line, ' ', len);
    if (!version_end) return -1;
    
    size_t version_len = version_end - line;
    if (version_len >= sizeof(resp->version)) return -1;
    memcpy(resp->version, line, version_len);
    resp->version[version_len] = '\0';
    
    const char *code_start = version_end + 1;
    const char *code_end = memchr(code_start, ' ', len - (code_start - line));
    if (!code_end) return -1;
    
    char code_str[4];
    size_t code_len = code_end - code_start;
    if (code_len >= sizeof(code_str)) return -1;
    memcpy(code_str, code_start, code_len);
    code_str[code_len] = '\0';
    resp->status_code = atoi(code_str);
    
    const char *reason_start = code_end + 1;
    size_t reason_len = len - (reason_start - line);
    if (reason_len >= sizeof(resp->reason)) return -1;
    memcpy(resp->reason, reason_start, reason_len);
    resp->reason[reason_len] = '\0';
    
    return 0;
}

static int parse_header(const char *line, size_t len, http_header_t *header) {
    const char *colon = memchr(line, ':', len);
    if (!colon) return -1;
    
    size_t name_len = colon - line;
    if (name_len >= MAX_HEADER_NAME_LEN) return -1;
    memcpy(header->name, line, name_len);
    header->name[name_len] = '\0';
    
    const char *value_start = colon + 1;
    while (value_start < line + len && (*value_start == ' ' || *value_start == '\t')) {
        value_start++;
    }
    
    size_t value_len = len - (value_start - line);
    if (value_len >= MAX_HEADER_VALUE_LEN) return -1;
    memcpy(header->value, value_start, value_len);
    header->value[value_len] = '\0';
    
    for (size_t i = 0; i < name_len; i++) {
        header->name[i] = tolower(header->name[i]);
    }
    
    return 0;
}

http_parse_result_t http_parse_request(const char *data, size_t len, http_request_t *req, size_t *bytes_consumed) {
    // Basic bounds check
    if (!data || len == 0 || len > 65536) {
        return HTTP_PARSE_ERROR;
    }
    if (!req || !bytes_consumed) {
        return HTTP_PARSE_ERROR;
    }
    
    const char *data_end = data + len;
    const char *line_start = data;
    
    const char *line_end = find_line_end(line_start, data_end - line_start);
    if (!line_end) return HTTP_PARSE_INCOMPLETE;
    
    if (parse_request_line(line_start, line_end - line_start, req) < 0) {
        return HTTP_PARSE_ERROR;
    }
    
    line_start = line_end + 2;
    req->header_count = 0;
    
    while (1) {
        line_end = find_line_end(line_start, data_end - line_start);
        if (!line_end) return HTTP_PARSE_INCOMPLETE;
        
        if (line_end == line_start) {
            *bytes_consumed = line_end + 2 - data;
            break;
        }
        
        if (req->header_count >= MAX_HEADERS) {
            return HTTP_PARSE_ERROR;
        }
        
        if (parse_header(line_start, line_end - line_start, &req->headers[req->header_count]) < 0) {
            return HTTP_PARSE_ERROR;
        }
        
        const char *name = req->headers[req->header_count].name;
        const char *value = req->headers[req->header_count].value;
        
        if (strcmp(name, "content-length") == 0) {
            req->content_length = (size_t)atoll(value);
        } else if (strcmp(name, "transfer-encoding") == 0) {
            if (strstr(value, "chunked")) {
                req->chunked_encoding = 1;
            }
        } else if (strcmp(name, "connection") == 0) {
            if (strcasecmp(value, "keep-alive") == 0) {
                req->keep_alive = 1;
            } else if (strcasecmp(value, "close") == 0) {
                req->keep_alive = 0;
            }
        }
        
        req->header_count++;
        line_start = line_end + 2;
    }
    
    return HTTP_PARSE_OK;
}

http_parse_result_t http_parse_response(const char *data, size_t len, http_response_t *resp, size_t *bytes_consumed) {
    // Basic bounds check
    if (!data || len == 0 || len > 65536) {
        return HTTP_PARSE_ERROR;
    }
    if (!resp || !bytes_consumed) {
        return HTTP_PARSE_ERROR;
    }
    
    const char *data_end = data + len;
    const char *line_start = data;
    
    const char *line_end = find_line_end(line_start, data_end - line_start);
    if (!line_end) return HTTP_PARSE_INCOMPLETE;
    
    if (parse_status_line(line_start, line_end - line_start, resp) < 0) {
        return HTTP_PARSE_ERROR;
    }
    
    line_start = line_end + 2;
    resp->header_count = 0;
    
    while (1) {
        line_end = find_line_end(line_start, data_end - line_start);
        if (!line_end) return HTTP_PARSE_INCOMPLETE;
        
        if (line_end == line_start) {
            *bytes_consumed = line_end + 2 - data;
            break;
        }
        
        if (resp->header_count >= MAX_HEADERS) {
            return HTTP_PARSE_ERROR;
        }
        
        if (parse_header(line_start, line_end - line_start, &resp->headers[resp->header_count]) < 0) {
            return HTTP_PARSE_ERROR;
        }
        
        const char *name = resp->headers[resp->header_count].name;
        const char *value = resp->headers[resp->header_count].value;
        
        if (strcmp(name, "content-length") == 0) {
            resp->content_length = (size_t)atoll(value);
        } else if (strcmp(name, "transfer-encoding") == 0) {
            if (strstr(value, "chunked")) {
                resp->chunked_encoding = 1;
            }
        } else if (strcmp(name, "connection") == 0) {
            if (strcasecmp(value, "keep-alive") == 0) {
                resp->keep_alive = 1;
            } else if (strcasecmp(value, "close") == 0) {
                resp->keep_alive = 0;
            }
        }
        
        resp->header_count++;
        line_start = line_end + 2;
    }
    
    return HTTP_PARSE_OK;
}

const char* http_get_header(const http_header_t *headers, int count, const char *name) {
    char lower_name[MAX_HEADER_NAME_LEN];
    strncpy(lower_name, name, sizeof(lower_name) - 1);
    lower_name[sizeof(lower_name) - 1] = '\0';
    for (size_t i = 0; lower_name[i]; i++) {
        lower_name[i] = tolower(lower_name[i]);
    }
    
    for (int i = 0; i < count; i++) {
        if (strcmp(headers[i].name, lower_name) == 0) {
            return headers[i].value;
        }
    }
    return NULL;
}
