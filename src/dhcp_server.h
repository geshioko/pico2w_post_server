#ifndef DHCP_SERVER_H
#define DHCP_SERVER_H

#include <stdbool.h>
#include <stdint.h>

#include "lwip/ip_addr.h"
#include "lwip/netif.h"
#include "lwip/udp.h"

#define DHCPS_MAX_LEASES 8

typedef struct {
    uint8_t mac[6];
    uint32_t expiry_ms; // 0 = free
} dhcps_lease_t;

typedef struct {
    struct udp_pcb *pcb;
    struct netif *netif;
    ip4_addr_t server_ip;
    ip4_addr_t netmask;
    uint8_t pool_start;  // last octet of the first address handed out
    uint8_t pool_count;  // <= DHCPS_MAX_LEASES
    bool offer_router;   // advertise server_ip as default gateway?
    dhcps_lease_t leases[DHCPS_MAX_LEASES];
} dhcp_server_t;

// One instance per netif. The UDP pcb is bound to the netif's own IP and to the
// netif itself, so several instances can coexist on port 67.
bool dhcp_server_init(dhcp_server_t *d, struct netif *netif, uint8_t pool_start, uint8_t pool_count,
                      bool offer_router);

#endif
