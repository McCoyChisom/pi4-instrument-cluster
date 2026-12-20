/* platform.c - see platform.h */
#define _GNU_SOURCE
#include "cluster/platform.h"

#include <errno.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include "cluster/sock_compat.h"

uint64_t cl_now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

uint32_t cl_now_ms(void)
{
    return (uint32_t)(cl_now_ns() / 1000000ull);
}

void cl_sleep_period(uint64_t *next_ns, uint64_t period_ns)
{
    *next_ns += period_ns;
    const uint64_t now = cl_now_ns();
    if (now > *next_ns + period_ns) {
        *next_ns = now; /* overrun: re-base instead of bursting */
        return;
    }
    struct timespec ts = {.tv_sec = (time_t)(*next_ns / 1000000000ull),
                          .tv_nsec = (long)(*next_ns % 1000000000ull)};
    /* The cast is for QNX, where TIMER_ABSTIME is an unsigned 0x80000000. */
    while (clock_nanosleep(CLOCK_MONOTONIC, (int)TIMER_ABSTIME, &ts, NULL) == EINTR) {
        /* retry; signal handlers only set flags */
    }
}

int cl_sd_notify(const char *state)
{
    const char *path = getenv("NOTIFY_SOCKET");
    if (path == NULL || path[0] == '\0') {
        return 0;
    }
    struct sockaddr_un sa;
    memset(&sa, 0, sizeof sa);
    sa.sun_family = AF_UNIX;
    const size_t len = strlen(path);
    if (len >= sizeof sa.sun_path) {
        return -EINVAL;
    }
    memcpy(sa.sun_path, path, len);
    if (sa.sun_path[0] == '@') {
        sa.sun_path[0] = '\0'; /* abstract namespace */
    }
    const int fd = cl_socket(AF_UNIX, SOCK_DGRAM, 0, CL_SOCK_CLOEXEC);
    if (fd < 0) {
        return -errno;
    }
    const socklen_t sl = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + len);
    const ssize_t n = sendto(fd, state, strlen(state), MSG_NOSIGNAL, (struct sockaddr *)&sa, sl);
    const int e = errno;
    close(fd);
    return (n < 0) ? -e : 1;
}

uint32_t cl_sd_watchdog_ms(void)
{
    const char *s = getenv("WATCHDOG_USEC");
    if (s == NULL) {
        return 0;
    }
    const unsigned long long us = strtoull(s, NULL, 10);
    return (uint32_t)(us / 1000ull);
}

static cl_log_level_t g_level = CL_LOG_INFO;

void cl_log_set_level(cl_log_level_t lvl)
{
    g_level = lvl;
}

void cl_log(cl_log_level_t lvl, const char *fmt, ...)
{
    if (lvl > g_level) {
        return;
    }
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    (void)vsnprintf(buf, sizeof buf, fmt, ap); /* NOLINT(clang-analyzer-valist.Uninitialized): va_start above; analyzer false positive */
    va_end(ap);
    fprintf(stderr, "<%d>%s\n", (int)lvl, buf);
}

int cl_parse_long(const char *s, long min, long max, long *out)
{
    if (s == NULL || *s == '\0') {
        return -EINVAL;
    }
    char *end = NULL;
    errno = 0;
    const long v = strtol(s, &end, 0);
    if (errno != 0 || end == s || *end != '\0' || v < min || v > max) {
        return -EINVAL;
    }
    *out = v;
    return 0;
}

int cl_parse_double(const char *s, double min, double max, double *out)
{
    if (s == NULL || *s == '\0') {
        return -EINVAL;
    }
    char *end = NULL;
    errno = 0;
    const double v = strtod(s, &end);
    if (errno != 0 || end == s || *end != '\0' || !(v >= min && v <= max)) {
        return -EINVAL;
    }
    *out = v;
    return 0;
}
