#include "../Header_files/connection.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sys/epoll.h>
#include <sys/socket.h>

void conn_arm_read(int epfd, connection_t *c) {
    struct epoll_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.events = EPOLLIN | EPOLLRDHUP;
    ev.data.ptr = c;
    if (epoll_ctl(epfd, EPOLL_CTL_MOD, c->fd, &ev) < 0) {
        perror("epoll_ctl MOD read");
    }
}

void conn_arm_write(int epfd, connection_t *c) {
    struct epoll_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.events = EPOLLOUT | EPOLLRDHUP;
    ev.data.ptr = c;
    if (epoll_ctl(epfd, EPOLL_CTL_MOD, c->fd, &ev) < 0) {
        perror("epoll_ctl MOD write");
    }
}

void conn_close(int epfd, connection_t *c) {
    if (!c) return;

    if (c->fd >= 0) {
        epoll_ctl(epfd, EPOLL_CTL_DEL, c->fd, NULL);
        close(c->fd);
        c->fd = -1;
    }
    free(c->send_buf);
    c->send_buf = NULL;
    free(c);
}

int conn_on_writable(int epfd, connection_t *c) {
    while (c->send_off < c->send_len) {
        ssize_t n = send(c->fd,
                         c->send_buf + c->send_off,
                         c->send_len - c->send_off,
                         0);
        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                return 1; 
            }
            conn_close(epfd, c);
            return 0;
        }
        c->send_off += (size_t)n;
    }

    free(c->send_buf);
    c->send_buf = NULL;
    c->send_len = 0;
    c->send_off = 0;

    if (!c->keep_alive) {
        conn_close(epfd, c);
        return 0;
    }

    c->recv_len = 0;
    c->recv_buf[0] = '\0';
    c->state = CONN_READING;
    c->keep_alive = 0;
    conn_arm_read(epfd, c);
    return 1;
}

int conn_start_response(int epfd, connection_t *c,
                        const char *data, size_t len) {
    free(c->send_buf);
    c->send_buf = malloc(len);
    if (!c->send_buf) {
        return -1;
    }
    memcpy(c->send_buf, data, len);
    c->send_len = len;
    c->send_off = 0;
    c->state = CONN_WRITING;
    conn_arm_write(epfd, c);

    /* try to send immediately; may finish without waiting */
    conn_on_writable(epfd, c);
    return 0;
}