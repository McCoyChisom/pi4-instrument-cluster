/* diag_server.c - see diag_server.h */
#define _GNU_SOURCE
#include "cluster/diag_server.h"

#include <errno.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include "cluster/platform.h"
#include "cluster/sock_compat.h"

int cl_diag_server_open(cl_diag_server_t *s, const char *path)
{
    memset(s, 0, sizeof *s);
    s->listen_fd = -1;
    for (int i = 0; i < CL_DIAG_MAX_CLIENTS; i++) {
        s->clients[i] = -1;
    }
    const size_t len = strlen(path);
    if (len == 0u || len >= sizeof s->path) {
        return -ENAMETOOLONG;
    }
    memcpy(s->path, path, len + 1u);

    const int fd = cl_socket(AF_UNIX, SOCK_SEQPACKET, 0, CL_SOCK_NONBLOCK | CL_SOCK_CLOEXEC);
    if (fd < 0) {
        return -errno;
    }
    struct sockaddr_un sa;
    memset(&sa, 0, sizeof sa);
    sa.sun_family = AF_UNIX;
    memcpy(sa.sun_path, path, len + 1u);
    struct stat st;
    if (lstat(path, &st) == 0 && S_ISSOCK(st.st_mode)) {
        (void)unlink(path); /* stale socket from a previous run */
    }
    if (bind(fd, (struct sockaddr *)&sa, sizeof sa) < 0 || listen(fd, CL_DIAG_MAX_CLIENTS) < 0) {
        const int e = -errno;
        close(fd);
        return e;
    }
    (void)chmod(path, 0660); /* owner + group (the someip adapter's group) */
    s->listen_fd = fd;
    return 0;
}

static void drop(cl_diag_server_t *s, int i)
{
    close(s->clients[i]);
    s->clients[i] = -1;
}

void cl_diag_server_poll(cl_diag_server_t *s, cl_diag_t *d, uint32_t now_ms)
{
    if (s->listen_fd < 0) {
        return;
    }
    for (;;) {
        const int c = cl_accept(s->listen_fd, CL_SOCK_NONBLOCK | CL_SOCK_CLOEXEC);
        if (c < 0) {
            break;
        }
        int slot = -1;
        for (int i = 0; i < CL_DIAG_MAX_CLIENTS; i++) {
            if (s->clients[i] < 0) {
                slot = i;
                break;
            }
        }
        if (slot < 0) {
            static const char busy[] = "ERR busy too many clients";
            (void)send(c, busy, sizeof busy - 1u, MSG_NOSIGNAL);
            close(c);
            cl_log(CL_LOG_WARN, "diag: rejected client (limit %d)", CL_DIAG_MAX_CLIENTS);
            continue;
        }
        s->clients[slot] = c;
        cl_log(CL_LOG_DEBUG, "diag: client connected (slot %d)", slot);
    }
    for (int i = 0; i < CL_DIAG_MAX_CLIENTS; i++) {
        if (s->clients[i] < 0) {
            continue;
        }
        for (int k = 0; k < 8; k++) { /* bounded work per tick */
            char req[CL_DIAG_MAX_REQUEST + 1u];
            /* One request per SEQPACKET record. The buffer is one byte larger than the
             * limit, so an oversize request fills it (the rest of the record is
             * dropped) and is answered with too_long. No MSG_TRUNC: QNX may not
             * support it as an input flag. */
            const ssize_t n = recv(s->clients[i], req, sizeof req, 0);
            if (n < 0) {
                if (errno != EAGAIN && errno != EWOULDBLOCK) {
                    drop(s, i);
                }
                break;
            }
            if (n == 0) {
                drop(s, i);
                break;
            }
            char resp[CL_DIAG_MAX_RESPONSE];
            const size_t len = cl_diag_handle(d, req, (size_t)n > sizeof req - 1u ? CL_DIAG_MAX_REQUEST : (size_t)n,
                                              now_ms, resp, sizeof resp);
            if (send(s->clients[i], resp, len, MSG_NOSIGNAL) < 0) {
                drop(s, i);
                break;
            }
        }
    }
}

void cl_diag_server_close(cl_diag_server_t *s)
{
    for (int i = 0; i < CL_DIAG_MAX_CLIENTS; i++) {
        if (s->clients[i] >= 0) {
            drop(s, i);
        }
    }
    if (s->listen_fd >= 0) {
        close(s->listen_fd);
        s->listen_fd = -1;
        (void)unlink(s->path);
    }
}
