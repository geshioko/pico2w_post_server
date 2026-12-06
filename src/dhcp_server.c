// Minimal DHCP server (DISCOVER/OFFER, REQUEST/ACK|NAK) bound to a single netif.
#include <stdio.h>
#include <string.h>

#include "lwip/pbuf.h"
#include "lwip/sys.h"

#include "dhcp_server.h"

#define PORT_DHCP_SERVER 67
#define PORT_DHCP_CLIENT 68

#define DHCP_DISCOVER 1
#define DHCP_OFFER    2
#define DHCP_REQUEST  3
#define DHCP_ACK      5
#define DHCP_NAK      6
#define DHCP_RELEASE  7

#define OPT_PAD          0
#define OPT_SUBNET_MASK  1
#define OPT_ROUTER       3
#define OPT_REQUESTED_IP 50
#define OPT_LEASE_TIME   51
#define OPT_MSG_TYPE     53
#define OPT_SERVER_ID    54
#define OPT_END          255

#define LEASE_TIME_S (24 * 60 * 60)
#define DHCP_MIN_SIZE 300 // classic BOOTP minimum
#define DHCP_OPT_MAX  312 // options area of a 576-byte DHCP message

typedef struct __attribute__((packed)) {
    uint8_t op, htype, hlen, hops;
    uint32_t xid;
    uint16_t secs, flags;
    uint8_t ciaddr[4], yiaddr[4], siaddr[4], giaddr[4];
    uint8_t chaddr[16];
    uint8_t sname[64];
    uint8_t file[128];
    uint8_t magic[4];
    uint8_t options[DHCP_OPT_MAX];
} dhcp_msg_t;

static const uint8_t dhcp_magic[4] = {99, 130, 83, 99};

// Find option `code` in options[0..len); returns pointer to the option length byte or NULL.
static const uint8_t *find_opt(const uint8_t *opt, size_t len, uint8_t code) {
    size_t i = 0;
    while (i < len) {
        uint8_t c = opt[i];
        if (c == OPT_END) {
            break;
        }
        if (c == OPT_PAD) {
            i++;
            continue;
        }
        if (i + 1 >= len || i + 2 + opt[i + 1] > len) {
            break;
        }
        if (c == code) {
            return &opt[i + 1];
        }
        i += 2 + opt[i + 1];
    }
    return NULL;
}

static uint8_t *put_opt(uint8_t *o, uint8_t code, uint8_t len, const void *data) {
    *o++ = code;
    *o++ = len;
    memcpy(o, data, len);
    return o + len;
}

static int lease_for_mac(dhcp_server_t *d, const uint8_t *mac, bool allocate) {
    uint32_t now = sys_now();
    int free_idx = -1;
    for (int i = 0; i < d->pool_count; i++) {
        dhcps_lease_t *l = &d->leases[i];
        if (memcmp(l->mac, mac, 6) == 0) {
            return i;
        }
        bool expired = l->expiry_ms == 0 || (int32_t)(now - l->expiry_ms) > 0;
        if (free_idx < 0 && expired) {
            free_idx = i;
        }
    }
    if (allocate && free_idx >= 0) {
        memcpy(d->leases[free_idx].mac, mac, 6);
        d->leases[free_idx].expiry_ms = now + 60 * 1000; // short until ACKed
        return free_idx;
    }
    return -1;
}

static void lease_ip(dhcp_server_t *d, int idx, uint8_t out[4]) {
    uint32_t ip = lwip_ntohl(ip4_addr_get_u32(&d->server_ip));
    ip = (ip & 0xFFFFFF00u) | (uint8_t)(d->pool_start + idx);
    out[0] = ip >> 24;
    out[1] = ip >> 16;
    out[2] = ip >> 8;
    out[3] = ip;
}

static void send_reply(dhcp_server_t *d, const dhcp_msg_t *req, uint8_t type, int lease_idx) {
    struct pbuf *p = pbuf_alloc(PBUF_TRANSPORT, sizeof(dhcp_msg_t), PBUF_RAM);
    if (!p) {
        return;
    }
    dhcp_msg_t *m = (dhcp_msg_t *)p->payload;
    memset(m, 0, sizeof(*m));
    m->op = 2; // BOOTREPLY
    m->htype = 1;
    m->hlen = 6;
    m->xid = req->xid;
    m->flags = req->flags;
    memcpy(m->giaddr, req->giaddr, 4);
    memcpy(m->chaddr, req->chaddr, 16);
    memcpy(m->magic, dhcp_magic, 4);
    if (lease_idx >= 0) {
        lease_ip(d, lease_idx, m->yiaddr);
    }
    memcpy(m->siaddr, &d->server_ip.addr, 4);

    uint8_t *o = m->options;
    o = put_opt(o, OPT_MSG_TYPE, 1, &type);
    o = put_opt(o, OPT_SERVER_ID, 4, &d->server_ip.addr);
    if (type != DHCP_NAK) {
        uint32_t lease = lwip_htonl(LEASE_TIME_S);
        o = put_opt(o, OPT_SUBNET_MASK, 4, &d->netmask.addr);
        o = put_opt(o, OPT_LEASE_TIME, 4, &lease);
        if (d->offer_router) {
            o = put_opt(o, OPT_ROUTER, 4, &d->server_ip.addr);
        }
    }
    *o++ = OPT_END;

    size_t used = (size_t)(o - (uint8_t *)m);
    pbuf_realloc(p, (u16_t)(used < DHCP_MIN_SIZE ? DHCP_MIN_SIZE : used));

    // Client has no address yet -> reply via broadcast on this interface only
    udp_sendto_if(d->pcb, p, IP4_ADDR_BROADCAST, PORT_DHCP_CLIENT, d->netif);
    pbuf_free(p);
}

static void dhcp_recv(void *arg, struct udp_pcb *pcb, struct pbuf *p, const ip_addr_t *addr, u16_t port) {
    (void)pcb;
    (void)addr;
    (void)port;
    dhcp_server_t *d = (dhcp_server_t *)arg;
    dhcp_msg_t req;

    if (p->tot_len < 240 + 3) {
        goto done;
    }
    memset(&req, 0, sizeof(req));
    size_t len = pbuf_copy_partial(p, &req, sizeof(req), 0);
    if (req.op != 1 || req.htype != 1 || req.hlen != 6 || memcmp(req.magic, dhcp_magic, 4) != 0) {
        goto done;
    }
    size_t opt_len = len - 240;

    const uint8_t *t = find_opt(req.options, opt_len, OPT_MSG_TYPE);
    if (!t || t[0] != 1) {
        goto done;
    }

    switch (t[1]) {
    case DHCP_DISCOVER: {
        int idx = lease_for_mac(d, req.chaddr, true);
        if (idx >= 0) {
            send_reply(d, &req, DHCP_OFFER, idx);
        }
        break;
    }
    case DHCP_REQUEST: {
        // Ignore requests aimed at a different server
        const uint8_t *sid = find_opt(req.options, opt_len, OPT_SERVER_ID);
        if (sid && (sid[0] != 4 || memcmp(&sid[1], &d->server_ip.addr, 4) != 0)) {
            break;
        }
        uint8_t want[4];
        const uint8_t *rip = find_opt(req.options, opt_len, OPT_REQUESTED_IP);
        if (rip && rip[0] == 4) {
            memcpy(want, &rip[1], 4);
        } else {
            memcpy(want, req.ciaddr, 4);
        }
        int idx = lease_for_mac(d, req.chaddr, true);
        uint8_t ours[4];
        if (idx >= 0) {
            lease_ip(d, idx, ours);
        }
        if (idx < 0 || memcmp(want, ours, 4) != 0) {
            send_reply(d, &req, DHCP_NAK, -1);
            break;
        }
        d->leases[idx].expiry_ms = sys_now() + LEASE_TIME_S * 1000u;
        send_reply(d, &req, DHCP_ACK, idx);
        printf("DHCP[%c%c]: %02x:%02x:%02x:%02x:%02x:%02x -> %u.%u.%u.%u\n", d->netif->name[0],
               d->netif->name[1], req.chaddr[0], req.chaddr[1], req.chaddr[2], req.chaddr[3], req.chaddr[4],
               req.chaddr[5], ours[0], ours[1], ours[2], ours[3]);
        break;
    }
    case DHCP_RELEASE: {
        int idx = lease_for_mac(d, req.chaddr, false);
        if (idx >= 0) {
            d->leases[idx].expiry_ms = 0;
            memset(d->leases[idx].mac, 0, 6);
        }
        break;
    }
    default:
        break;
    }

done:
    pbuf_free(p);
}

bool dhcp_server_init(dhcp_server_t *d, struct netif *netif, uint8_t pool_start, uint8_t pool_count,
                      bool offer_router) {
    memset(d, 0, sizeof(*d));
    d->netif = netif;
    ip4_addr_copy(d->server_ip, *netif_ip4_addr(netif));
    ip4_addr_copy(d->netmask, *netif_ip4_netmask(netif));
    d->pool_start = pool_start;
    d->pool_count = pool_count > DHCPS_MAX_LEASES ? DHCPS_MAX_LEASES : pool_count;
    d->offer_router = offer_router;

    d->pcb = udp_new();
    if (!d->pcb) {
        return false;
    }
    ip_addr_t bind_ip;
    ip_addr_copy_from_ip4(bind_ip, d->server_ip);
    if (udp_bind(d->pcb, &bind_ip, PORT_DHCP_SERVER) != ERR_OK) {
        udp_remove(d->pcb);
        d->pcb = NULL;
        return false;
    }
    udp_bind_netif(d->pcb, netif);
    udp_recv(d->pcb, dhcp_recv, d);
    return true;
}
