#ifndef HTTP_H
#define HTTP_H

#include <sys/types.h>
#include <sys/socket.h>

const char *content_type(const char *path);
int build_safe_path(const char *url_path, char *out, size_t out_sz, int *http_status);
int build_simple_response(int status_code, char *buf, size_t buf_sz, size_t *out_len);

#endif