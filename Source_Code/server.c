#include "../Header_files/server.h"

#include <stdio.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/epoll.h>

int create_server_socket(int port) {
    int sockfd = socket(AF_INET, SOCK_STREAM, 0);
    if (sockfd < 0) {
        perror("socket");
        return -1;
    }

    int opt = 1;
    if (setsockopt(sockfd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) < 0) {
        perror("setsockopt");
        close(sockfd);
        return -1;
    }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = INADDR_ANY;

    if (bind(sockfd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind");
        close(sockfd);
        return -1;
    }

    if (listen(sockfd, 10) < 0) {
        perror("listen");
        close(sockfd);
        return -1;
    }

    return sockfd;
}

int send_all(int fd, const char *data, size_t len) {
    size_t total_sent = 0;

    while (total_sent < len) {
        ssize_t n = send(fd, data + total_sent, len - total_sent, 0);
        if (n < 0) {
            if (errno != EPIPE && errno != ECONNRESET){
            perror("send");
            }
            return -1;
        }
        total_sent += n;
    }
    return 0;
}

int epoll_send(int fd, int statuscode){
    char resp[1024];
    const char *status = "HTTP/1.1 500 Internal Server Error";
    const char *body =  "Internal Server Error";

    if (statuscode == 500){
        status = "HTTP/1.1 500 Internal Server Error";
        body = "Internal Server Error";
    } else if (statuscode == 400){
        status = "HTTP/1.1 400 Bad Request";
        body = "400 Bad Request";
    } else if (statuscode == 414){
        status = "HTTP/1.1 414 URI Too Long";
        body = "URI Too Long";
    } else if (statuscode == 404){
        status = "HTTP/1.1 404 Not Found";
        body = "Not Found";
    } else if (statuscode == 200){
        status = "HTTP/1.1 200 OK";
        body = "OK";
    } else if (statuscode == 405){
        status = "HTTP/1.1 405 Method Not Allowed";
        body = "Method Not Allowed";
    } else if (statuscode == 413){
        status = "HTTP/1.1 413 Content Too Large";
        body = "Content Too Large";
    }


    int s = snprintf(resp, sizeof(resp), 
        "%s\r\n"
        "Content-Type: text/plain\r\n"
        "Content-Length: %zu\r\n"
        "Connection: close\r\n"
        "\r\n"
        "%s\n",
        status,strlen(body), body
    );

    if (s < 0 || s >= (int)sizeof(resp)){
        printf("[fd= %d] Snprintf error or response size larger than allocated buffer size\n", fd);
        return -1;
    }

    size_t len = strlen(resp);
    size_t sent = 0;

    while (sent < len){
        ssize_t n = send(fd, resp + sent, len - sent, 0);
        if (n < 0){
            if (errno == EAGAIN || errno == EWOULDBLOCK){
                printf("[fd=%d] socket not ready to write yet\n", fd);
                return -1;
            }
            if (errno == EPIPE || errno == ECONNRESET){
                return -1;
            }
            perror("send");
            return -1;
        }
        sent += (size_t)n;
    }

    return 0;
}