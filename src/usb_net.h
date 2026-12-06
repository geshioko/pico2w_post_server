#ifndef USB_NET_H
#define USB_NET_H

#include "lwip/netif.h"

// Initialise TinyUSB (CDC-NCM) and add the USB netif to lwIP (the Pico's side, no gateway).
struct netif *usb_net_init(const ip4_addr_t *ip, const ip4_addr_t *mask);

// Call from the main loop: runs TinyUSB and feeds received frames to lwIP.
void usb_net_task(void);

#endif
