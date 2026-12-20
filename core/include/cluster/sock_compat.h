/*
 * sock_compat.h - Socket calls that differ between Linux and QNX.
 *
 * Linux and QNX io-sock (FreeBSD based) both accept SOCK_NONBLOCK and
 * SOCK_CLOEXEC in socket(). Where a C library lacks them, cl_socket() sets the
 * same flags with fcntl() after the call. cl_accept() always uses accept()
 * followed by fcntl(), which works everywhere; the cluster never forks, so the
 * short window before FD_CLOEXEC is set does not matter.
 *
 * Internal to the cluster sources; not installed.
 */
#ifndef CLUSTER_SOCK_COMPAT_H
#define CLUSTER_SOCK_COMPAT_H

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <sys/socket.h>
#include <unistd.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0 /* the programs that send also ignore SIGPIPE */
#endif

#define CL_SOCK_NONBLOCK 1
#define CL_SOCK_CLOEXEC 2

/* Sets O_NONBLOCK and/or FD_CLOEXEC on fd. Returns 0, or -1 with errno set. */
static inline int cl_fd_set_flags(int fd, int flags)
{
    if ((flags & CL_SOCK_NONBLOCK) != 0) {
        const int fl = fcntl(fd, F_GETFL);
        if (fl < 0 || fcntl(fd, F_SETFL, fl | O_NONBLOCK) < 0) {
            return -1;
        }
    }
    if ((flags & CL_SOCK_CLOEXEC) != 0) {
        const int fd_fl = fcntl(fd, F_GETFD);
        if (fd_fl < 0 || fcntl(fd, F_SETFD, fd_fl | FD_CLOEXEC) < 0) {
            return -1;
        }
    }
    return 0;
}

/* socket() with CL_SOCK_* flags. Returns the fd, or -1 with errno set. */
static inline int cl_socket(int domain, int type, int protocol, int flags)
{
#if defined(SOCK_NONBLOCK) && defined(SOCK_CLOEXEC)
    if ((flags & CL_SOCK_NONBLOCK) != 0) {
        type |= SOCK_NONBLOCK;
    }
    if ((flags & CL_SOCK_CLOEXEC) != 0) {
        type |= SOCK_CLOEXEC;
    }
    return socket(domain, type, protocol);
#else
    const int fd = socket(domain, type, protocol);
    if (fd >= 0 && cl_fd_set_flags(fd, flags) < 0) {
        const int e = errno;
        close(fd);
        errno = e;
        return -1;
    }
    return fd;
#endif
}

/* accept() with CL_SOCK_* flags on the new socket. Returns the fd, or -1 with errno set. */
static inline int cl_accept(int listen_fd, int flags)
{
    const int fd = accept(listen_fd, NULL, NULL);
    if (fd >= 0 && cl_fd_set_flags(fd, flags) < 0) {
        const int e = errno;
        close(fd);
        errno = e;
        return -1;
    }
    return fd;
}

#endif /* CLUSTER_SOCK_COMPAT_H */
