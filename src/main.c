// Pico 2 W: USB Ethernet (CDC-NCM) + Wi-Fi AP, one lwIP stack, one HTTP server.
//
//   PC     --USB-->  USB_NET_IP  (PC gets an address via DHCP)
//   Client --Wi-Fi-> WIFI_IP     (SSID WIFI_SSID)
//
// All addresses, ports and limits are set in config.h.
// A Wi-Fi client sends a UTF-8 string (sender page or HTTP POST); the PC browser reads it.
#include <stdio.h>

#include "pico/cyw43_arch.h"
#include "pico/stdlib.h"

#include "config.h"
#include "dhcp_server.h"
#include "http_server.h"
#include "message.h"
#include "usb_net.h"

_Static_assert(sizeof(WIFI_PASSWORD) - 1 >= 8 && sizeof(WIFI_PASSWORD) - 1 <= 63,
               "WIFI_PASSWORD must be 8-63 characters (WPA2)");
_Static_assert(WIFI_DHCP_COUNT <= DHCPS_MAX_LEASES && USB_DHCP_COUNT <= DHCPS_MAX_LEASES,
               "DHCP pool too large");
_Static_assert(MESSAGE_MAX_BYTES >= 64 && MESSAGE_MAX_BYTES <= MESSAGE_LOG_BYTES,
               "MESSAGE_MAX_BYTES must be between 64 and MESSAGE_LOG_BYTES");

// Address checks: pools are taken from the Pico's /24 (see dhcp_server.c)
// IP_OCT(n, addr): octet n (0-3) of a comma-separated address macro such as WIFI_IP
#define IP_OCT_(n, a, b, c, d) ((n) == 0 ? (a) : (n) == 1 ? (b) : (n) == 2 ? (c) : (d))
#define IP_OCT(n, ...)         IP_OCT_EXPAND_(n, __VA_ARGS__)
#define IP_OCT_EXPAND_(...)    IP_OCT_(__VA_ARGS__)
#define POOL_OK(ip, first, count) \
    ((first) >= 1 && (count) >= 1 && (first) + (count) - 1 <= 254 && \
     (IP_OCT(3, ip) < (first) || IP_OCT(3, ip) > (first) + (count) - 1))
_Static_assert(POOL_OK(WIFI_IP, WIFI_DHCP_FIRST, WIFI_DHCP_COUNT),
               "Wi-Fi DHCP pool must be within .1-.254 and must not include WIFI_IP");
_Static_assert(POOL_OK(USB_NET_IP, USB_DHCP_FIRST, USB_DHCP_COUNT),
               "USB DHCP pool must be within .1-.254 and must not include USB_NET_IP");
_Static_assert(IP_OCT(0, WIFI_IP) != IP_OCT(0, USB_NET_IP) || IP_OCT(1, WIFI_IP) != IP_OCT(1, USB_NET_IP) ||
                   IP_OCT(2, WIFI_IP) != IP_OCT(2, USB_NET_IP),
               "WIFI_IP and USB_NET_IP must be in different /24 subnets");

// expands the comma-separated address macros before IP4_ADDR sees them
#define SET_IP4(dst, ...) IP4_ADDR(dst, __VA_ARGS__)

static dhcp_server_t dhcp_usb;
static dhcp_server_t dhcp_wifi;

int main(void) {
    stdio_init_all();

    // Initialises the CYW43 chip and lwIP (poll mode: everything runs in this loop)
    if (cyw43_arch_init()) {
        printf("cyw43 init failed\n");
        return 1;
    }

    ip4_addr_t wifi_ip, usb_ip, mask;
    SET_IP4(&wifi_ip, WIFI_IP);
    SET_IP4(&usb_ip, USB_NET_IP);
    IP4_ADDR(&mask, 255, 255, 255, 0);

    // Wi-Fi access point for sending clients. cyw43 gives the AP netif its built-in
    // default address once, inside enable_ap_mode; replace it with the one from config.h.
    cyw43_arch_enable_ap_mode(WIFI_SSID, WIFI_PASSWORD, CYW43_AUTH_WPA2_AES_PSK);
    struct netif *wifi_netif = &cyw43_state.netif[CYW43_ITF_AP];
    netif_set_addr(wifi_netif, &wifi_ip, &mask, &wifi_ip);

    // USB Ethernet for the PC
    struct netif *usb_netif = usb_net_init(&usb_ip, &mask);

    // PC: no gateway -> PC keeps using its normal internet connection
    dhcp_server_init(&dhcp_usb, usb_netif, USB_DHCP_FIRST, USB_DHCP_COUNT, false);
    dhcp_server_init(&dhcp_wifi, wifi_netif, WIFI_DHCP_FIRST, WIFI_DHCP_COUNT, true);

    http_server_init(&usb_ip, &wifi_ip);

    printf("pico2w_post_server ready\n");
    printf("  Wi-Fi AP : SSID \"%s\"  http://%s:%d/\n", WIFI_SSID, ip4addr_ntoa(&wifi_ip), HTTP_PORT);
    printf("  USB      : http://%s:%d/\n", ip4addr_ntoa(&usb_ip), HTTP_PORT);

    cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, 1);
    uint32_t last_id = message_last_id();
    absolute_time_t led_on_at = nil_time;

    while (true) {
        usb_net_task();
        cyw43_arch_poll(); // Wi-Fi driver + lwIP timers

        // Blink the LED off briefly whenever a new message arrives
        if (message_last_id() != last_id) {
            last_id = message_last_id();
            cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, 0);
            led_on_at = make_timeout_time_ms(200);
        }
        if (!is_nil_time(led_on_at) && time_reached(led_on_at)) {
            cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, 1);
            led_on_at = nil_time;
        }
    }
}
