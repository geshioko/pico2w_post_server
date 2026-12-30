# pico_wifi_text_bridge

Firmware for the Raspberry Pi Pico 2 W that relays text between Wi‑Fi devices and a PC connected over USB, in both directions.

- **PC ⇔ Pico**: USB Ethernet (CDC-NCM). The Pico is at **192.168.7.1**
- **Wi‑Fi device ⇔ Pico**: the Pico runs its own Wi‑Fi access point at **192.168.4.1**
- Send UTF-8 text (any language, emoji included) from a device on the Wi‑Fi (a phone, a laptop, ...) and read it in a browser on the PC, or the other way round
- Both sides use a built-in web page, or plain HTTP requests (shortcuts, automation apps, curl, scripts)

```text
 Device ──Wi-Fi(AP "PicoTextBridge")──▶ 192.168.4.1 ┐
                                                    ├─ Pico 2 W  (lwIP + HTTP :80)
 PC ─────USB Ethernet (NCM)───────────▶ 192.168.7.1 ┘
          The PC gets 192.168.7.2 via DHCP (no gateway)
```

The PC keeps its normal internet connection: the USB link offers no gateway, so only traffic to 192.168.7.x goes to the Pico.

## Use case

This project was originally built to get text from a smartphone's voice input onto a PC, entirely over a local link.
Speak into the phone's keyboard dictation (or any speech-to-text app), send the result to the Pico, and it shows up on the PC ready to copy and paste.
The same link works in reverse: paste a URL or a note on the PC and pick it up on the phone.

- **Local transfer**: the text travels phone ⇔ Pico ⇔ PC over the Pico's own Wi‑Fi and a USB cable. The transfer never passes through the internet, a cloud service or your home / office network (whether the speech recognition itself runs on-device depends on the phone's settings)
- **Nothing to install on the PC**: the PC sees the Pico as a USB network adapter and reads and sends text in a browser
- **Automation-friendly**: besides the web page, the phone can post text with an HTTP request (e.g. from a shortcut or automation app)

It works just as well for any other case where you want to move pieces of text between a device and a PC without connecting them to the same network.

## Build

Requires Pico SDK 2.2.0 and an Arm toolchain (`arm-none-eabi-gcc`). With the Raspberry Pi Pico VS Code extension installed, both are found automatically (`~/.pico-sdk`); otherwise set `PICO_SDK_PATH`:

```sh
export PICO_SDK_PATH=/path/to/pico-sdk   # not needed with the VS Code extension
cmake -S . -B build                      # add -G Ninja if ninja is on your PATH
cmake --build build
```

Flashing: hold BOOTSEL while plugging in USB, then copy `build/pico_wifi_text_bridge.uf2` to the drive that appears
(or run `picotool load -x build/pico_wifi_text_bridge.uf2`).

### Configuration

The SSID, password, IP addresses, ports and message limits are all in [`config.h`](config.h) in the project root.
Edit it and rebuild.

| Setting | Default |
| --- | --- |
| `WIFI_SSID` / `WIFI_PASSWORD` | `PicoTextBridge` / `picopico123` (the password must be 8-63 characters, otherwise the build fails) |
| `WIFI_IP` | `192.168.4.1` (netmask is fixed at 255.255.255.0) |
| `WIFI_DHCP_FIRST` / `WIFI_DHCP_COUNT` | Devices get up to 8 addresses starting at `192.168.4.16` |
| `USB_NET_IP` | `192.168.7.1` (netmask is fixed at 255.255.255.0) |
| `USB_DHCP_FIRST` / `USB_DHCP_COUNT` | The PC gets up to 4 addresses starting at `192.168.7.2` |
| `HTTP_PORT` | `80` |
| `MESSAGE_MAX_BYTES` and others | 32 KB per message, 64 KB / 256 messages kept in each direction |

> [!WARNING]
> The default Wi‑Fi password is public in this repository. Change `WIFI_PASSWORD` before real use: anyone who joins the Wi‑Fi can read and clear the texts sent from the PC, and send texts to it.

If you change the IP addresses, substitute them for the ones used in this README. Both networks are /24 and must be different subnets; DHCP pools stay inside the Pico's /24, so only their last octet is configurable. The build fails if the pool overlaps the Pico's own address or the two subnets collide.

## Usage

Open the web page on each side. Both have two tabs in the header: **Write** to send, **Inbox** to read what the other side sent. A number on the Inbox tab shows how many texts arrived that you have not looked at yet.

| What | How |
| --- | --- |
| Open the page on the PC | `http://192.168.7.1/` (starts on Inbox) |
| Open the page on a phone or other device | Join the Wi‑Fi "PicoTextBridge" (password `picopico123`), then open `http://192.168.4.1/` (starts on Write) |
| Send | Type in the Write tab and press "Send" (Ctrl+Enter or ⌘+Enter also works) |
| Read | Received texts stay in the Inbox until you press "Clear". Each text has its own copy button |
| Save to a file | In the Inbox, the ".txt" / ".md" buttons (download icon) save all texts; each text has the same buttons to save just that one (with a mouse, hover the text to see them). The file goes to the browser's download folder |
| Without the web page | `curl http://192.168.7.1/api/message` on the PC, or an HTTP POST to `http://192.168.4.1/api/message` from a device, as JSON or a form with the key `msg`, `text` or `message` (see the HTTP API below) |

- Texts sent from the PC go to **every** device on the Wi‑Fi; there is no way to pick one. The devices share one inbox, so "Clear" on one of them clears it for all
- Texts arrive while the page is open (it checks once per second). A phone pauses this while it is locked or another app is in front, and catches up when you return to the page; there are no push notifications

### HTTP API

The paths are the same on both sides. The Pico tells the sides apart by the connection a request arrives on (USB = the PC, Wi‑Fi = the devices): a `POST` goes to the other side, `GET` and `DELETE` act on the texts sent to your own side.

| Method and path | Description |
| --- | --- |
| `GET /` | The PC page when opened over USB, the phone page when opened over Wi‑Fi |
| `GET /view`, `GET /send` | The PC / phone page layout, whichever side you connect from |
| `GET /api/message` | All texts sent to your side, newline-separated (`text/plain; charset=utf-8`) |
| `GET /api/messages.json` | `{"gen","last_id","count","trimmed","full","items":[{"id","age_ms","text"}]}`. With `?gen=G&since=ID`, only messages newer than ID are returned |
| `POST /api/message` | Send one message to the other side. The body may be raw UTF-8 (`text/plain`), a form (`msg=`) or JSON (`{"msg":"..."}`); the key may be `msg`, `text` or `message`. An empty body returns 400 |
| `DELETE /api/message` | Clear all messages sent to your side |
| `GET /api/info` | `{"ssid","wifi_ip","send_url","max_bytes"}` |

- Messages accumulate until cleared. The two directions are stored separately; beyond 64 KB or 256 messages in one direction, its oldest are dropped
- Each message is limited to 32 KB = 32768 **bytes** (`MESSAGE_MAX_BYTES` in `config.h`), e.g. about 10,900 Japanese characters. Longer messages return 413. The limit applies to the decoded text, so a form or `\u`-escaped JSON body may be up to 3× larger on the wire
- Long texts need no special handling on the sender's side: the request is split into packets on the way and the Pico reassembles it into one message
- Invalid UTF-8 is rejected with 400
- Other web sites open in a browser cannot read, send or clear texts: a request whose `Origin` is not the Pico itself, or whose `Host` is not the Pico's IP address, returns 403. curl, scripts and automation apps are not affected as long as they use the IP address

```sh
# On a Wi-Fi device: send to the PC as raw UTF-8 (without the Content-Type header, curl sends it as a form)
curl -X POST -H 'Content-Type: text/plain; charset=utf-8' --data-binary 'Hello, world 👋' http://192.168.4.1/api/message
# As a form
curl -X POST --data-urlencode 'msg=Hello, world 👋' http://192.168.4.1/api/message
# On the PC: read, clear, and send to the Wi-Fi devices
curl http://192.168.7.1/api/message
curl -X DELETE http://192.168.7.1/api/message
curl -X POST --data-urlencode 'msg=Hello, phone' http://192.168.7.1/api/message
```

### Saved files

- `.txt`: the texts one after another, the same as "Copy all"
- `.md`: one section per text, headed with the time it was received and its number (`## 2026-12-14 08:12:03 · #12`)
- File names: `pico-messages-<save time>` for all texts, `pico-message-<number>-<received time>` for one
- The Pico has no clock, so received times are worked out in the browser from how long ago each text arrived. They can be off by a second or so

### LED and reset

- The on-board LED is on while the server is running (it stays off if the HTTP server fails to start), and blinks off briefly whenever a new message arrives, in either direction
- Press and release the BOOTSEL button to reset the Pico: the LED goes off while the button is held, the reset happens on release, and the LED comes back on once the server is up again. Stored texts are lost, and the PC sees the USB adapter disconnect and reconnect
- Holding BOOTSEL while plugging in USB still enters flashing mode as usual

## Debugging

USB is used for networking, so logs go to UART0 (GP0 = TX, GP1 = RX, 115200 bps).

## Project layout

| File | Purpose |
| --- | --- |
| `config.h` | Settings: SSID, password, IP addresses, ports, limits |
| `src/main.c` | Initialization and the main loop (cyw43 poll mode) |
| `src/usb_net.c` | Glue between TinyUSB CDC-NCM and the lwIP netif |
| `src/usb_descriptors.c` | USB descriptors (including MS OS 2.0 for Windows) |
| `src/dhcp_server.c` | Minimal DHCP server (one instance per netif) |
| `src/http_server.c` | HTTP server |
| `src/body_parse.c` | Pulls the text out of JSON / form POST bodies |
| `src/message.c` | Message storage (one log per direction) and UTF-8 validation |
| `web/viewer.html` | Page for the PC (embedded into the firmware at build time) |
| `web/sender.html` | Page for Wi‑Fi devices (embedded into the firmware at build time) |
| `cmake/embed.cmake` | Script that turns the HTML files into C arrays |
| `cmake/tinyusb_ncm_fix.cmake` | Builds the SDK's TinyUSB NCM driver with the fix Windows 11 needs (KB5124008 and later; without it the adapter fails with Code 10) |

To change how the pages look, edit `web/*.html` and rebuild.

## Development

Most of the code in this project was written with [Claude Code](https://claude.com/claude-code) (Anthropic's AI coding assistant), then reviewed and tested on real hardware before being committed.
Commits made with Claude Code carry a `Co-Authored-By: Claude` trailer.
