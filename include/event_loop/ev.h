/*
 * Epoll wrapper interfaces and configuration.
 * ev.h
 */

#ifndef SRVR_EPOLL_WRAPPER_H
#define SRVR_EPOLL_WRAPPER_H

#include <stdint.h>
#include <sys/epoll.h>

#include "../net/http.h"

/* Client states in the epoll event loop */
#define SRVR_EPOLL_CLIENT_READING 0
#define SRVR_EPOLL_CLIENT_WRITING 1
#define SRVR_EPOLL_CLIENT_CLOSING 2
#define SRVR_EPOLL_MAX_EVENTS 64

/*
 * State container for an epoll-managed client connection.
 * 
 * Tracks:
 *  - Socket file descriptor
 *  - Receive buffer and its current length
 *  - Parsed HTTP request (when available)
 *  - Current state (reading, writing, or closing)
 *  - Response data and write position (for streaming)
 */
typedef struct epoll_client_srvr_s {
    int clientfd;                    /* client socket file descriptor */
    char buff[4097];                 /* 4KB request buffer plus terminator */
    int buffer_len;                  /* bytes currently in buff */
    int state;                       /* EPOLL_CLIENT_* state */
    http_request_srvr req;           /* parsed HTTP request */
    int request_parsed;              /* 1 if req has been parsed */
    char *response_body;             /* dynamically allocated response data */
    size_t response_size;            /* size of response_body */
    size_t response_written;         /* bytes already sent */
} epoll_client_srvr;

typedef struct ev_event_srvr_s {
    uint32_t events;
    void *data;
} ev_event_srvr;

typedef struct ev_loop_srvr_s {
    int fd;
    int event_count;
    struct epoll_event kernel_events[SRVR_EPOLL_MAX_EVENTS];
    ev_event_srvr events[SRVR_EPOLL_MAX_EVENTS];
} ev_loop_srvr;

int ev_loop_init(ev_loop_srvr *loop);
int ev_loop_add(ev_loop_srvr *loop, int fd, uint32_t events, void *data);
int ev_loop_modify(ev_loop_srvr *loop, int fd, uint32_t events, void *data);
int ev_loop_remove(ev_loop_srvr *loop, int fd);
int ev_loop_wait(ev_loop_srvr *loop, int timeout_ms);
const ev_event_srvr *ev_loop_event(const ev_loop_srvr *loop, int index);
void ev_loop_close(ev_loop_srvr *loop);
int ev_set_nonblocking(int fd);

/*
 * Check if an HTTP request is complete (headers terminated by \r\n\r\n).
 *
 * @param buffer Pointer to the HTTP request buffer.
 * @param len    Length of data in the buffer.
 *
 * @return 1 if the request headers are complete, 0 otherwise.
 */
int is_http_request_complete(const char *buffer, size_t len);

#endif
