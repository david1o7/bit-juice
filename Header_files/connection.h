#ifndef CONNECTION_H
#define CONNECTION_H

#include <stddef.h>
#include <sys/types.h>

#define RECV_BUF_SIZE 4096

typedef enum {
    CONN_READING = 0,
    CONN_WRITING = 1
} conn_state_t;

typedef struct {
    int fd;
    conn_state_t state;

    char recv_buf[RECV_BUF_SIZE];
    size_t recv_len;

    char *send_buf;
    size_t send_len;
    size_t send_off;
} connection_t;

void conn_arm_read(int epfd, connection_t *c);
void conn_arm_write(int epfd, connection_t *c);
void conn_close(int epfd, connection_t *c);

/* returns: 1 = still writing, 0 = finished/closed */
int conn_on_writable(int epfd, connection_t *c);

/* prepare full response, switch to WRITING, arm EPOLLOUT */
int conn_start_response(int epfd, connection_t *c,
                        const char *data, size_t len);

#endif