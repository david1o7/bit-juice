#define _GNU_SOURCE

#include "../Header_files/http.h"
#include "../Header_files/server.h"
#include "../Header_files/connection.h"
#include "../Header_files/file_cache.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAX_FILE_SIZE (1024 * 1024)
#define RECV_BUF_SIZE 4096
#define MAX_EVENTS 64

volatile sig_atomic_t running = 1;
volatile int localfd = -1;

static file_cache_t g_cache;
int PORT = 8080;
char *g_doc_root = NULL;
int g_verbose = 0; /* default quiet — good for wrk */

void handle_sig(int val) {
    (void)val;
    running = 0;
    if (localfd != -1) {
        shutdown(localfd, SHUT_RDWR);
    }
}

int parse_req_line(const char *buf, char *method, size_t method_sz, char *path, size_t path_sz) {
    if (method_sz < 16 || path_sz < 256) {
        if (g_verbose) {
            fprintf(stderr, "parse_req_line: buffer sizes too small\n");
        }
        return 0;
    }
    if (sscanf(buf, "%15s %255s", method, path) < 2) {
        return 0;
    }
    return 1;
}

static int want_keep_alive(const char *req) {
    if (strcasestr(req, "Connection: close") != NULL) {
        return 0;
    }
    return 1;
}

static int set_nonblocking(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags == -1) return -1;
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

static const char *cache_key_for_url(const char *url_path) {
    if (strcmp(url_path, "/") == 0) {
        return "/index.html";
    }
    return url_path;
}

static void handle_client_request(int epfd, connection_t *c) {
    char method[16], path[256];
    char stack_resp[1024];
    size_t resp_len = 0;

    c->keep_alive = want_keep_alive(c->recv_buf);

    if (!parse_req_line(c->recv_buf, method, sizeof(method), path, sizeof(path))) {
        c->keep_alive = 0;
        build_simple_response(400, stack_resp, sizeof(stack_resp), &resp_len);
        conn_start_response(epfd, c, stack_resp, resp_len);
        return;
    }

    if (strcmp(method, "GET") != 0) {
        c->keep_alive = 0;
        build_simple_response(405, stack_resp, sizeof(stack_resp), &resp_len);
        conn_start_response(epfd, c, stack_resp, resp_len);
        return;
    }

    const char *key = cache_key_for_url(path);

    /* ----- CACHE HIT: no disk ----- */
    const cache_entry_t *ent = cache_get(&g_cache, key);
    if (ent != NULL) {
        if (g_verbose) {
            printf("cache HIT %s (%zu bytes)\n", key, ent->body_len);
        }

        char header[512];
        int hlen = snprintf(header, sizeof(header),
            "HTTP/1.1 200 OK\r\n"
            "Content-Type: %s\r\n"
            "Content-Length: %zu\r\n"
            "Connection: %s\r\n"
            "\r\n",
            ent->content_type,
            ent->body_len,
            c->keep_alive ? "keep-alive" : "close");

        if (hlen < 0 || hlen >= (int)sizeof(header)) {
            conn_close(epfd, c);
            return;
        }

        size_t total = (size_t)hlen + ent->body_len;
        char *full = malloc(total);
        if (!full) {
            c->keep_alive = 0;
            build_simple_response(500, stack_resp, sizeof(stack_resp), &resp_len);
            conn_start_response(epfd, c, stack_resp, resp_len);
            return;
        }

        memcpy(full, header, (size_t)hlen);
        if (ent->body_len > 0) {
            memcpy(full + hlen, ent->body, ent->body_len);
        }

        if (conn_start_response(epfd, c, full, total) < 0) {
            free(full);
            conn_close(epfd, c);
            return;
        }
        free(full);
        return;
    }

    if (g_verbose) {
        printf("cache MISS %s\n", key);
    }

    /* ----- CACHE MISS: disk, then put ----- */
    char safe_path[4096];
    int st = 200;
    if (build_safe_path(path, safe_path, sizeof(safe_path), &st) != 0) {
        c->keep_alive = 0;
        build_simple_response(st, stack_resp, sizeof(stack_resp), &resp_len);
        conn_start_response(epfd, c, stack_resp, resp_len);
        return;
    }

    FILE *f = fopen(safe_path, "rb");
    if (!f) {
        c->keep_alive = 0;
        build_simple_response(404, stack_resp, sizeof(stack_resp), &resp_len);
        conn_start_response(epfd, c, stack_resp, resp_len);
        return;
    }

    struct stat file_stat;
    if (fstat(fileno(f), &file_stat) < 0 || !S_ISREG(file_stat.st_mode)) {
        fclose(f);
        c->keep_alive = 0;
        build_simple_response(404, stack_resp, sizeof(stack_resp), &resp_len);
        conn_start_response(epfd, c, stack_resp, resp_len);
        return;
    }

    if (file_stat.st_size < 0 || file_stat.st_size > MAX_FILE_SIZE) {
        fclose(f);
        c->keep_alive = 0;
        build_simple_response(413, stack_resp, sizeof(stack_resp), &resp_len);
        conn_start_response(epfd, c, stack_resp, resp_len);
        return;
    }

    size_t fsz = (size_t)file_stat.st_size;
    char *file_buf = malloc(fsz ? fsz : 1);
    if (!file_buf || (fsz > 0 && fread(file_buf, 1, fsz, f) != fsz)) {
        free(file_buf);
        fclose(f);
        c->keep_alive = 0;
        build_simple_response(500, stack_resp, sizeof(stack_resp), &resp_len);
        conn_start_response(epfd, c, stack_resp, resp_len);
        return;
    }
    fclose(f);

    const char *ctype = content_type(safe_path);
    if (cache_put(&g_cache, key, file_buf, fsz, ctype) == 0) {
        if (g_verbose) {
            printf("cache PUT %s (%zu bytes)\n", key, fsz);
        }
    }

    char header[512];
    int hlen = snprintf(header, sizeof(header),
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: %s\r\n"
        "Content-Length: %zu\r\n"
        "Connection: %s\r\n"
        "\r\n",
        ctype,
        fsz,
        c->keep_alive ? "keep-alive" : "close");

    if (hlen < 0 || hlen >= (int)sizeof(header)) {
        free(file_buf);
        conn_close(epfd, c);
        return;
    }

    size_t total = (size_t)hlen + fsz;
    char *full = malloc(total);
    if (!full) {
        free(file_buf);
        c->keep_alive = 0;
        build_simple_response(500, stack_resp, sizeof(stack_resp), &resp_len);
        conn_start_response(epfd, c, stack_resp, resp_len);
        return;
    }

    memcpy(full, header, (size_t)hlen);
    if (fsz > 0) {
        memcpy(full + hlen, file_buf, fsz);
    }
    free(file_buf);

    if (conn_start_response(epfd, c, full, total) < 0) {
        free(full);
        conn_close(epfd, c);
        return;
    }
    free(full);
}

int main(int argc, char *argv[]) {
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "--verbose") == 0) {
            g_verbose = 1;
        }
    }

    signal(SIGINT, handle_sig);
    signal(SIGTERM, handle_sig);
    signal(SIGPIPE, SIG_IGN);

    int server_fd = create_server_socket(PORT);
    if (server_fd < 0) {
        return 1;
    }

    const char *doc_root = "../public";
    g_doc_root = realpath(doc_root, NULL);
    if (!g_doc_root) {
        perror("realpath(doc_root)");
        close(server_fd);
        return 1;
    }

    cache_init(&g_cache);

    if (g_verbose) {
        printf("serving from %s\n", g_doc_root);
    }
    localfd = server_fd;

    if (set_nonblocking(server_fd) < 0) {
        perror("set_nonblocking");
        cache_free(&g_cache);
        free(g_doc_root);
        close(server_fd);
        return 1;
    }

    int epfd = epoll_create1(0);
    if (epfd < 0) {
        perror("epoll_create1");
        cache_free(&g_cache);
        free(g_doc_root);
        close(server_fd);
        return 1;
    }

    struct epoll_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.events = EPOLLIN;
    ev.data.ptr = &server_fd;

    if (epoll_ctl(epfd, EPOLL_CTL_ADD, server_fd, &ev) < 0) {
        perror("epoll_ctl");
        close(epfd);
        cache_free(&g_cache);
        free(g_doc_root);
        close(server_fd);
        return 1;
    }

    printf("server listening on port %d%s\n",
           PORT, g_verbose ? " (verbose)" : "");

    struct epoll_event events[MAX_EVENTS];

    while (running) {
        int n = epoll_wait(epfd, events, MAX_EVENTS, 1000);
        if (n < 0) {
            if (errno == EINTR) continue;
            perror("epoll_wait");
            break;
        }

        for (int i = 0; i < n; i++) {
            if (events[i].data.ptr == &server_fd) {
                for (;;) {
                    struct sockaddr_in addr;
                    socklen_t len = sizeof(addr);
                    int cfd = accept(server_fd, (struct sockaddr *)&addr, &len);

                    if (cfd < 0) {
                        if (errno == EAGAIN || errno == EWOULDBLOCK) break;
                        if (errno == EINTR) continue;
                        perror("accept");
                        break;
                    }

                    if (set_nonblocking(cfd) < 0) {
                        perror("cfd_nonblocking");
                        close(cfd);
                        continue;
                    }

                    connection_t *c = calloc(1, sizeof(*c));
                    if (!c) {
                        close(cfd);
                        continue;
                    }

                    c->fd = cfd;
                    c->state = CONN_READING;
                    c->recv_len = 0;
                    c->send_buf = NULL;
                    c->keep_alive = 0;

                    struct epoll_event cfd_ev;
                    memset(&cfd_ev, 0, sizeof(cfd_ev));
                    cfd_ev.events = EPOLLIN | EPOLLRDHUP;
                    cfd_ev.data.ptr = c;

                    if (epoll_ctl(epfd, EPOLL_CTL_ADD, cfd, &cfd_ev) < 0) {
                        perror("epoll_ctl ADD client");
                        close(cfd);
                        free(c);
                        continue;
                    }

                    if (g_verbose) {
                        printf("accepted [fd=%d] from %s\n",
                               cfd, inet_ntoa(addr.sin_addr));
                    }
                }
                continue;
            }

            connection_t *c = events[i].data.ptr;
            uint32_t what = events[i].events;

            if (what & (EPOLLERR | EPOLLHUP)) {
                conn_close(epfd, c);
                continue;
            }

            if ((what & EPOLLIN) && c->state == CONN_READING) {
                if (c->recv_len >= RECV_BUF_SIZE - 1) {
                    char resp[256];
                    size_t rlen = 0;
                    c->keep_alive = 0;
                    if (build_simple_response(413, resp, sizeof(resp), &rlen) == 0)
                        conn_start_response(epfd, c, resp, rlen);
                    else
                        conn_close(epfd, c);
                    continue;
                }

                ssize_t r = recv(c->fd, c->recv_buf + c->recv_len,
                                 RECV_BUF_SIZE - 1 - c->recv_len, 0);

                if (r < 0) {
                    if (errno == EAGAIN || errno == EWOULDBLOCK) continue;
                    conn_close(epfd, c);
                    continue;
                }
                if (r == 0) {
                    conn_close(epfd, c);
                    continue;
                }

                c->recv_len += (size_t)r;
                c->recv_buf[c->recv_len] = '\0';

                if (strstr(c->recv_buf, "\r\n\r\n") != NULL) {
                    handle_client_request(epfd, c);
                }
                continue;
            }

            if ((what & EPOLLOUT) && c->state == CONN_WRITING) {
                conn_on_writable(epfd, c);
                continue;
            }

            if (what & EPOLLRDHUP) {
                conn_close(epfd, c);
            }
        }
    }

    printf("Shutting down\n");
    cache_free(&g_cache);
    close(epfd);
    free(g_doc_root);
    close(server_fd);
    return 0;
}