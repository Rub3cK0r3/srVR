#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>

#include "../include/event_loop/ev.h"

int ev_loop_init(ev_loop_srvr *loop) {
    loop->event_count = 0;
    loop->fd = epoll_create1(0);
    return loop->fd == -1 ? -1 : 0;
}

static int ev_loop_control(ev_loop_srvr *loop, int operation, int fd,
                           uint32_t events, void *data) {
    struct epoll_event event = {.events = events, .data.ptr = data};
    return epoll_ctl(loop->fd, operation, fd, &event);
}

int ev_loop_add(ev_loop_srvr *loop, int fd, uint32_t events, void *data) {
    return ev_loop_control(loop, EPOLL_CTL_ADD, fd, events, data);
}

int ev_loop_modify(ev_loop_srvr *loop, int fd, uint32_t events, void *data) {
    return ev_loop_control(loop, EPOLL_CTL_MOD, fd, events, data);
}

int ev_loop_remove(ev_loop_srvr *loop, int fd) {
    return epoll_ctl(loop->fd, EPOLL_CTL_DEL, fd, NULL);
}

int ev_loop_wait(ev_loop_srvr *loop, int timeout_ms) {
    int count = epoll_wait(loop->fd, loop->kernel_events,
                           SRVR_EPOLL_MAX_EVENTS, timeout_ms);
    if (count < 0) {
        loop->event_count = 0;
        return count;
    }

    loop->event_count = count;
    for (int i = 0; i < count; ++i) {
        loop->events[i].events = loop->kernel_events[i].events;
        loop->events[i].data = loop->kernel_events[i].data.ptr;
    }
    return count;
}

const ev_event_srvr *ev_loop_event(const ev_loop_srvr *loop, int index) {
    if (index < 0 || index >= loop->event_count) {
        return NULL;
    }
    return &loop->events[index];
}

void ev_loop_close(ev_loop_srvr *loop) {
    if (loop->fd >= 0) {
        close(loop->fd);
        loop->fd = -1;
    }
}

int ev_set_nonblocking(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags == -1) {
        return -1;
    }
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

int is_http_request_complete(const char *buffer, size_t len) {
    if (len < 4) {
        return 0;
    }
    for (size_t i = 0; i <= len - 4; ++i) {
        if (memcmp(buffer + i, "\r\n\r\n", 4) == 0) {
            return 1;
        }
    }
    return 0;
}
