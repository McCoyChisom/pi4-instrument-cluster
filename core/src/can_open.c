/*
 * can_open.c - picks the CAN transport backend from the bus name.
 *
 * "udp" and "udp:PORT" select the simulated bus over loopback UDP
 * (can_udp.c); any other name is a SocketCAN interface (can_socketcan.c).
 */
#include <string.h>

#include "cluster/can_transport.h"

int cl_can_open(cl_can_transport_t *t, const char *name, const uint32_t *rx_ids, size_t n_rx_ids)
{
    if (cl_can_name_is_udp(name)) {
        return cl_udpcan_open(t, name, rx_ids, n_rx_ids);
    }
    return cl_socketcan_open(t, name, rx_ids, n_rx_ids);
}

int cl_can_fd(const cl_can_transport_t *t)
{
    if (t->name != NULL && strcmp(t->name, "udp") == 0) {
        return cl_udpcan_fd(t);
    }
    return cl_socketcan_fd(t);
}
