// All user settings for pico_wifi_text_bridge live in this file.
// Rebuild after changing anything (cmake --build build).
#ifndef CONFIG_H
#define CONFIG_H

// Both networks are /24 (netmask 255.255.255.0) and must be different subnets.
// The build fails if the addresses below don't fit together.

// ---- Wi-Fi access point (phones and other devices connect here) -------------
#define WIFI_SSID       "PicoTextBridge"
#define WIFI_PASSWORD   "picopico123"     // WPA2: 8-63 characters
#define WIFI_IP         192, 168, 4, 1    // the Pico's address
#define WIFI_DHCP_FIRST 16                // last octet of the first leased address (16 -> 192.168.4.16..)
#define WIFI_DHCP_COUNT 8                 // number of leases (max 8)

// ---- USB Ethernet (the PC) --------------------------------------------------
#define USB_NET_IP      192, 168, 7, 1    // the Pico's address
#define USB_DHCP_FIRST  2                 // last octet of the address leased to the PC (2 -> 192.168.7.2..)
#define USB_DHCP_COUNT  4                 // number of leases (max 8)

// ---- Ports ------------------------------------------------------------------
#define HTTP_PORT       80

// ---- Messages ---------------------------------------------------------------
// Texts to the PC and texts to the Wi-Fi devices are kept separately; the MESSAGE_LOG_
// limits apply to each of the two (so RAM use is twice MESSAGE_LOG_BYTES).
#define MESSAGE_MAX_BYTES      (32 * 1024)    // limit per message (UTF-8 bytes; ~10900 CJK characters)
#define MESSAGE_LOG_BYTES      (64 * 1024)    // total text kept (RAM); the oldest is dropped beyond this
#define MESSAGE_LOG_ENTRIES    256            // max number of messages kept

#endif
