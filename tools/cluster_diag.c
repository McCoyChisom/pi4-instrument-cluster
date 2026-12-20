/*
 * cluster-diag - sends one request to cluster-core's diagnostics socket.
 *
 *   cluster-diag [--socket PATH] REQUEST...
 *   e.g. cluster-diag STATUS
 *        cluster-diag SET debounce_ms=30
 *
 * Prints the reply. Exit 0 for "OK ...", 1 for "ERR ...", 2 on transport errors.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "cluster/diag.h"
#include "cluster/sock_compat.h"

int main(int argc, char **argv)
{
    const char *path = "/run/cluster/core.sock";
    int i = 1;
    if (i + 1 < argc && strcmp(argv[i], "--socket") == 0) {
        path = argv[i + 1];
        i += 2;
    }
    if (i >= argc) {
        fprintf(stderr, "usage: %s [--socket PATH] REQUEST...\n", argv[0]);
        return 2;
    }
    char req[CL_DIAG_MAX_REQUEST];
    size_t len = 0;
    for (; i < argc; i++) {
        const size_t n = strlen(argv[i]);
        if (len + n + 2u > sizeof req) {
            fprintf(stderr, "request too long\n");
            return 2;
        }
        if (len > 0) {
            req[len++] = ' ';
        }
        memcpy(req + len, argv[i], n);
        len += n;
    }
    req[len] = '\0';

    signal(SIGPIPE, SIG_IGN); /* in case MSG_NOSIGNAL is not available */
    const int fd = cl_socket(AF_UNIX, SOCK_SEQPACKET, 0, CL_SOCK_CLOEXEC);
    struct sockaddr_un sa;
    memset(&sa, 0, sizeof sa);
    sa.sun_family = AF_UNIX;
    if (fd < 0 || strlen(path) >= sizeof sa.sun_path) {
        fprintf(stderr, "socket: %s\n", strerror(errno));
        return 2;
    }
    memcpy(sa.sun_path, path, strlen(path) + 1u);
    if (connect(fd, (struct sockaddr *)&sa, sizeof sa) < 0) {
        fprintf(stderr, "cannot connect to %s: %s\n", path, strerror(errno));
        close(fd);
        return 2;
    }
    if (send(fd, req, len, MSG_NOSIGNAL) < 0) {
        fprintf(stderr, "send: %s\n", strerror(errno));
        close(fd);
        return 2;
    }
    struct pollfd p = {.fd = fd, .events = POLLIN};
    if (poll(&p, 1, 2000) <= 0) {
        fprintf(stderr, "no reply within 2 s\n");
        close(fd);
        return 2;
    }
    char resp[CL_DIAG_MAX_RESPONSE + 1u];
    const ssize_t n = recv(fd, resp, sizeof resp - 1u, 0);
    close(fd);
    if (n <= 0) {
        fprintf(stderr, "connection closed\n");
        return 2;
    }
    resp[n] = '\0';
    printf("%s\n", resp);
    return strncmp(resp, "OK", 2) == 0 ? 0 : 1;
}
