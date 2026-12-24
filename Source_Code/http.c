#define _GNU_SOURCE
#include "../Header_files/http.h"
#include "../Header_files/server.h"

#include <sys/time.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <sys/sendfile.h>
#include <fcntl.h>
#include <limits.h>
#include <sys/stat.h>

static int ends_with(const char *str, const char *suffix) {
    if (!str || !suffix){
        return -1;
    }

    size_t str_length = strlen(str);
    size_t suffix_length = strlen(suffix);

    if (suffix_length > str_length){ 
        return 0;
    }

    return strcmp(str + str_length - suffix_length, suffix) == 0;
}

const char *content_type(const char *path) {
    if (ends_with(path, ".html") || ends_with(path, ".htm")) return "text/html; charset=UTF-8";

    if (ends_with(path, ".css"))  return "text/css";

    if (ends_with(path, ".js"))   return "application/javascript";

    if (ends_with(path, ".png"))  return "image/png";

    if (ends_with(path, ".jpg") || ends_with(path, ".jpeg")) return "image/jpeg";

    if (ends_with(path, ".txt"))  return "text/plain"; 
    
    return "application/octet-stream";
}

int build_safe_path(const char *url_path, char *out, size_t out_sz, int *http_status) {
    if (!url_path || url_path[0] != '/' || strstr(url_path, "..")) {
        *http_status = 400;
        return -1;
    }

    const char *rel = (strcmp(url_path, "/") == 0) ? "/index.html" : url_path;

    char candidate[PATH_MAX];

    if (snprintf(candidate, sizeof(candidate), "%s%s", g_doc_root, rel) >= (int)sizeof(candidate)) {
        *http_status = 414;
        return -1;
    }

    char file_real[PATH_MAX];
    if (!realpath(candidate, file_real)) {
        *http_status = 404;
        return -1;
    }

    size_t root_len = strlen(g_doc_root);
    if (strncmp(file_real, g_doc_root, root_len) != 0 ||
        (file_real[root_len] != '\0' && file_real[root_len] != '/')) {
        *http_status = 404;
        return -1;
    }

    if (strlen(file_real) >= out_sz) {
        *http_status = 500;
        return -1;
    }
    strcpy(out, file_real);
    *http_status = 200;
    return 0;
}

int build_simple_response(int status, char *out, size_t out_sz, size_t *out_len) {
    const char *line;
    const char *body;

    switch (status) {
        case 400: line = "HTTP/1.1 400 Bad Request"; body = "Bad Request\n"; break;
        case 404: line = "HTTP/1.1 404 Not Found"; body = "Not Found\n"; break;
        case 405: line = "HTTP/1.1 405 Method Not Allowed"; body = "Method Not Allowed\n"; break;
        case 413: line = "HTTP/1.1 413 Content Too Large"; body = "Content Too Large\n"; break;
        case 414: line = "HTTP/1.1 414 URI Too Long"; body = "URI Too Long\n"; break;
        default:  line = "HTTP/1.1 500 Internal Server Error"; body = "Internal Server Error\n"; break;
    }

    int n = snprintf(out, out_sz,
        "%s\r\n"
        "Content-Type: text/plain\r\n"
        "Content-Length: %zu\r\n"
        "Connection: close\r\n"
        "\r\n"
        "%s",
        line, strlen(body), body);

    if (n < 0 || (size_t)n >= out_sz) return -1;
    *out_len = (size_t)n;
    return 0;
}