// USB Ethernet (CDC-NCM) <-> lwIP glue
#include <string.h>

#include "pico/time.h"
#include "pico/unique_id.h"
#include "tusb.h"

#include "lwip/etharp.h"
#include "lwip/pbuf.h"
#include "netif/ethernet.h"

#include "usb_net.h"

// MAC address of the *host* (PC) side interface. Exposed to the host through the
// iMACAddress string descriptor. Filled from the board unique ID in usb_net_init().
uint8_t tud_network_mac_address[6];

static struct netif usb_netif;
static struct pbuf *received_frame; // shared between tud_network_recv_cb() and usb_net_task()

static err_t linkoutput_fn(struct netif *netif, struct pbuf *p) {
    (void)netif;
    absolute_time_t deadline = make_timeout_time_ms(100);
    for (;;) {
        if (!tud_ready()) {
            return ERR_USE;
        }
        if (tud_network_can_xmit(p->tot_len)) {
            tud_network_xmit(p, 0);
            return ERR_OK;
        }
        if (time_reached(deadline)) {
            return ERR_MEM; // host is not reading; drop (TCP will retransmit)
        }
        // let TinyUSB finish the previous transfer
        tud_task();
    }
}

static err_t netif_init_cb(struct netif *netif) {
    netif->mtu = CFG_TUD_NET_MTU - 14; // MTU excludes the Ethernet header
    netif->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP | NETIF_FLAG_LINK_UP | NETIF_FLAG_UP;
    netif->name[0] = 'u';
    netif->name[1] = 's';
    netif->linkoutput = linkoutput_fn;
    netif->output = etharp_output;
    return ERR_OK;
}

bool tud_network_recv_cb(const uint8_t *src, uint16_t size) {
    // previous frame not processed yet -> ask the driver to hold this one
    if (received_frame) {
        return false;
    }
    if (size) {
        struct pbuf *p = pbuf_alloc(PBUF_RAW, size, PBUF_POOL);
        if (p) {
            pbuf_take(p, src, size);
            received_frame = p;
        }
        // if allocation failed the frame is dropped
    }
    return true;
}

uint16_t tud_network_xmit_cb(uint8_t *dst, void *ref, uint16_t arg) {
    (void)arg;
    struct pbuf *p = (struct pbuf *)ref;
    return pbuf_copy_partial(p, dst, p->tot_len, 0);
}

void tud_network_init_cb(void) {
    if (received_frame) {
        pbuf_free(received_frame);
        received_frame = NULL;
    }
}

struct netif *usb_net_init(const ip4_addr_t *ip, const ip4_addr_t *mask) {
    // Derive a stable, locally administered MAC from the board unique ID
    pico_unique_board_id_t id;
    pico_get_unique_board_id(&id);
    tud_network_mac_address[0] = 0x02;
    for (int i = 1; i < 6; i++) {
        tud_network_mac_address[i] = id.id[PICO_UNIQUE_BOARD_ID_SIZE_BYTES - 6 + i];
    }
    tud_network_mac_address[5] &= 0xFE; // host = even, Pico = odd

    tusb_init();

    usb_netif.hwaddr_len = 6;
    memcpy(usb_netif.hwaddr, tud_network_mac_address, 6);
    usb_netif.hwaddr[5] ^= 0x01; // must differ from the host MAC

    netif_add(&usb_netif, ip, mask, IP4_ADDR_ANY4, NULL, netif_init_cb, ethernet_input); // no gateway
    return &usb_netif;
}

void usb_net_task(void) {
    tud_task();

    if (received_frame) {
        struct pbuf *p = received_frame;
        received_frame = NULL;
        // on success lwIP takes ownership of the pbuf
        if (usb_netif.input(p, &usb_netif) != ERR_OK) {
            pbuf_free(p);
        }
        tud_network_recv_renew();
    }
}
