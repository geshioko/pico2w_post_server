// All user settings for pico2w_post_server live in this file.
// Rebuild after changing anything (cmake --build build).
#ifndef CONFIG_H
#define CONFIG_H

// Both networks are /24 (netmask 255.255.255.0) and must be different subnets.
// The build fails if the addresses below don't fit together.

// ---- Wi-Fi access point (where sending devices connect) ---------------------
#define WIFI_SSID       "PicoPostServer"
#define WIFI_PASSWORD   "picopico123"     // WPA2: 8-63 characters
#define WIFI_IP         192, 168, 4, 1    // the Pico's address
#define WIFI_DHCP_FIRST 16                // last octet of the first leased address (16 -> 192.168.4.16..)
#define WIFI_DHCP_COUNT 8                 // number of leases (max 8)

// ---- USB Ethernet (the PC that views received text) -------------------------
#define USB_NET_IP      192, 168, 7, 1    // the Pico's address
#define USB_DHCP_FIRST  2                 // last octet of the address leased to the PC (2 -> 192.168.7.2..)
#define USB_DHCP_COUNT  4                 // number of leases (max 8)

// ---- Ports ------------------------------------------------------------------
#define HTTP_PORT       80

// ---- Messages ---------------------------------------------------------------
#define MESSAGE_MAX_BYTES      (32 * 1024)    // limit per message (UTF-8 bytes; ~10900 CJK characters)
#define MESSAGE_LOG_BYTES      (64 * 1024)    // total text kept (RAM); the oldest is dropped beyond this
#define MESSAGE_LOG_ENTRIES    256            // max number of messages kept

#endif
