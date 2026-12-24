#ifndef SERVER_H
#define SERVER_H

#include <stddef.h>

extern char *g_doc_root; 
int create_server_socket(int port);
int send_all(int fd, const char *data, size_t len);
int epoll_send(int fd, int statuscode);

#endif