/* platform.h - small POSIX helpers shared by the core daemon and bench tools */
#ifndef CLUSTER_PLATFORM_H
#define CLUSTER_PLATFORM_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Monotonic milliseconds (wraps at 2^32, use unsigned differences). */
uint32_t cl_now_ms(void);
/* Sleeps until the absolute monotonic deadline *next_ns, then advances it by
 * period_ns. If more than one period late, the schedule is re-based. */
void cl_sleep_period(uint64_t *next_ns, uint64_t period_ns);
uint64_t cl_now_ns(void);

/* Minimal sd_notify(3) replacement (no libsystemd dependency).
 * Returns >0 if sent, 0 if NOTIFY_SOCKET is unset, <0 on error. */
int cl_sd_notify(const char *state);
/* Watchdog interval from WATCHDOG_USEC in ms, or 0 if not enabled. */
uint32_t cl_sd_watchdog_ms(void);

/* Strict numeric argument parsing: whole string must be a number within
 * [min, max]. Return 0 on success, -EINVAL otherwise. */
int cl_parse_long(const char *s, long min, long max, long *out);
int cl_parse_double(const char *s, double min, double max, double *out);

typedef enum { CL_LOG_ERR = 3, CL_LOG_WARN = 4, CL_LOG_INFO = 6, CL_LOG_DEBUG = 7 } cl_log_level_t;
void cl_log_set_level(cl_log_level_t lvl);
/* Logs to stderr with an sd-daemon "<N>" priority prefix so journald keeps
 * the level when the process runs under systemd. */
void cl_log(cl_log_level_t lvl, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

#ifdef __cplusplus
}
#endif

#endif /* CLUSTER_PLATFORM_H */
