# homelab

[![Firmware](https://github.com/patodelao/homelab/actions/workflows/firmware.yml/badge.svg)](https://github.com/patodelao/homelab/actions/workflows/firmware.yml)
[![Home Assistant](https://github.com/patodelao/homelab/actions/workflows/homeassistant.yml/badge.svg)](https://github.com/patodelao/homelab/actions/workflows/homeassistant.yml)
[![Scripts](https://github.com/patodelao/homelab/actions/workflows/scripts.yml/badge.svg)](https://github.com/patodelao/homelab/actions/workflows/scripts.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)

**A cloud-free smart home, built end to end.** It covers custom ESP32 firmware, a
round touchscreen controller on my desk, local bridges for off-the-shelf lights,
an agent for my gaming PC, and a Mac mini that runs Home Assistant and an MQTT
broker. Nothing depends on a vendor's cloud. Remote access goes through
Tailscale, and the router has zero ports open.

🇪🇸 [Leer en español](README.es.md)

<p align="center">
  <img src="docs/img/homedeck-herramientas.png" alt="Six screens of the HomeDeck: home overview, lights, PC control, a game running at 60 fps, PC resources, and scenes" width="760">
</p>
<p align="center"><sub>
  The <b>HomeDeck</b>: an ESP32-S3 with a 240×240 round touchscreen that sits on my desk.
  These are real screens, captured from the device itself over HTTP.
</sub></p>

## What it does

- **Lights that run themselves.** They follow the sunset and only turn on if
  someone is home. The LED strip on the desk ramps up over the evening, and
  turns into a red beacon while the PC's shutdown countdown runs.
- **Three ways to control the house.** The HomeDeck on the desk, a homemade
  16-key keypad (MK-16), and the Home Assistant app on the phone.
- **The desktop PC is part of the house.** It reports whether it's on within
  seconds. It can be woken from the HomeDeck and logs itself in only when that
  wake-up carried a signed, single-use permit. It can also be locked, unlocked
  or scheduled to shut down. When a game starts, the house switches to game
  mode: the desk LED strip turns purple, and the HomeDeck opens a live view of
  the game's FPS and the PC's CPU, GPU and temperature by itself.
- **A focus timer with company.** Pick a work session on the HomeDeck: the
  mascot concentrates, non-urgent alerts wait, the desk strip turns blue, and a
  break follows on its own.
- **Keeps working when parts fail.** The desk lamp answers the HomeDeck over
  ESP-NOW even with the router or the broker down. The "all lights off" gesture
  goes straight to MQTT, so it doesn't need Home Assistant.
- **Watches itself.** The server publishes its own temperature, CPU and disk
  usage, and tapping a gauge on the HomeDeck shows its last 24 hours. Alerts reach the phone through ntfy. Configuration changes are checked
  in CI before they ship, and backups run every week to an external disk.

## Architecture

```mermaid
flowchart TB
  subgraph control["Control"]
    direction LR
    HD["HomeDeck<br/>ESP32-S3 touchscreen"]
    MK["MK-16 keypad<br/>Arduino, OLED, IR"]
    PHONE["Phone<br/>HA app, ntfy"]
  end
  subgraph server["Mac mini, Debian 13"]
    direction LR
    HA["Home Assistant<br/>Docker"]
    MQ(("MQTT<br/>broker"))
    BR["Bridges<br/>Tuya, BLE, keypad"]
    SVC["Health monitor,<br/>logger, push"]
  end
  subgraph devices["Devices"]
    direction LR
    BULB["Tuya bulb<br/>and wall switch"]
    LED["BLE<br/>LED strip"]
    LAMP["Desk lamp<br/>ESP-01S relay"]
    PC["Gaming PC<br/>agent"]
  end

  HD <--> MQ
  MK <-->|"USB or Bluetooth"| BR
  PHONE <-->|Tailscale| HA
  HA <--> MQ
  BR <--> MQ
  SVC <--> MQ
  BR -->|"Tuya local protocol"| BULB
  BR -->|BLE| LED
  MQ <--> LAMP
  MQ <--> PC
  HD -.->|"ESP-NOW, no router"| LAMP
```

**MQTT is the backbone.** Every device, bridge and agent talks to the broker,
and so does Home Assistant. That is why the HomeDeck and the keypad keep working
when HA restarts. Each light publishes its real state and availability, and
announces itself to HA through MQTT Discovery. Topics, the data flows and the
security model are described in [`docs/arquitectura.md`](docs/arquitectura.md).

## Components

| | What it is | Built with |
|---|---|---|
| [**HomeDeck**](firmware/homedeck/README.md) | Desk controller with a round touchscreen. It has one screen per area of the house, a mascot, and an HTTP server for OTA updates and remote testing | ESP32-S3, ESP-IDF 5.3, LVGL 8, C |
| [**Lamp relay**](firmware/esp01_relay/README.md) | ESP-01S that switches the desk lamp, over MQTT and over a signed ESP-NOW link to the HomeDeck | ESP8266, PlatformIO/Arduino, C++ |
| [**Irrigation** *(in progress)*](firmware/riego/README.md) | NodeMCU that measures air and soil moisture and runs a small pump. The automatic watering runs on the board, so the plant keeps being watered if the network goes down. Firmware and host tests are written; the hardware is not assembled yet | ESP8266, PlatformIO/Arduino, C++ |
| [**PC agent**](pc/README.md) | Presence through an MQTT Last Will, remote commands, a signed login permit, and an on-demand resource monitor that includes FPS | Python, ctypes on Win32 (PDH, DXGI, D3DKMT), RTSS shared memory |
| [**MK-16 bridge**](servidor/teclado/README.md) | Connects a homemade 16-key keypad to the house. It also drives the two monitors over infrared | Python asyncio, USB serial or Bluetooth RFCOMM |
| [**Tuya bridges**](servidor/tuya/README.md) | A smart bulb and a wall switch, controlled locally without the vendor's cloud | Python, tinytuya (protocols 3.3 and 3.5) |
| [**LED strip bridge**](servidor/led/led_ble.py) | A cheap BLE LED strip, exposed as a normal light | Python, bleak |
| [**Bluetooth-only bulb**](servidor/tuya_beacon/README.md) | A Smart Life bulb with no Wi-Fi, which never accepts a connection. The server sends it the same encrypted BLE advertisements the phone app does | Python, raw HCI, Tuya Beacon Mesh |
| [**Home Assistant**](servidor/homeassistant/README.md) | Dashboard, automations, presence from the phone's Wi-Fi, scenes | YAML, Jinja templates, GitHub Actions |
| [**Broker**](servidor/mosquitto/README.md) | Mosquitto, with an ACL that locks only the topics that can do real harm | Mosquitto |
| [**Server**](servidor/README.md) | Mac mini Late 2014 on Debian 13: systemd units, key-only SSH, weekly backups, restore from scratch | Debian, Docker, systemd, Tailscale |

## Engineering highlights

**An embedded UI you can test from a laptop.** The HomeDeck serves its own
framebuffer at `/captura` and accepts synthetic touches at `/toque`. It can also
jump to any screen (`/abrir`) and update itself (`/update`). Every screenshot in
this README came from those endpoints, and the same loop (build, OTA, capture,
check) is how the UI gets verified.
→ [`firmware/homedeck`](firmware/homedeck/README.md#ver-y-tocar-la-pantalla-desde-la-computadora)

**Two radio paths to the lamp.** Every command goes out over MQTT and over
ESP-NOW at the same time. Commands say "on" or "off", never "toggle", so a
duplicate is harmless. Frames are signed with HMAC-SHA256 and carry a session,
a counter and a nonce, so a recorded command can't be replayed. Getting an
ESP8266 and an ESP32-S3 to hear each other took some debugging: the HomeDeck has
to transmit at 6 Mbps, because the relay, forced into 802.11g, can't hear
802.11b frames.
→ [`firmware/comun/rele_directo_trama.h`](firmware/comun/rele_directo_trama.h)

**Presence without ping.** Windows' Fast Startup keeps the network card
answering pings for minutes after shutdown, so a ping sensor took about 13
minutes to notice the PC was off. With an MQTT *Last Will*, the broker announces
`offline` about 20 seconds after a hard cut, and immediately after a clean
shutdown. It also doesn't depend on the PC's IP address.
→ [`pc/README.md`](pc/README.md#por-qué-no-por-ping)

**A signed, single-use permit to log in.** Waking the PC from the HomeDeck
publishes a permit signed with HMAC-SHA256. The PC logs in automatically, and a
guard script checks the permit's signature, its age (under 3 minutes) and that
it hasn't been used before. Then it deletes the permit from the broker. In any
other case it locks the session: no permit, a bad signature, no network, an
exception, or no verdict within 8 seconds.
→ [`pc/README.md`](pc/README.md#entrar-a-la-sesión-al-encenderlo-desde-el-homedeck)

**A resource monitor that costs nothing when nobody's looking.** The HomeDeck
asks for data every 5 seconds while its Rendimiento screen is open. Only then
does the agent publish CPU, GPU, VRAM, temperature, disk, network and the FPS
of the game in front, once per second. Each sample takes about 20 ms. The data
comes from the same sources Task Manager uses (PDH, DXGI, D3DKMT), plus RTSS's
shared memory for FPS. When the gaming PC turned out to be missing Windows' older
performance counters, disk, network and process count moved to direct Win32
calls.
→ [`pc/README.md`](pc/README.md#el-monitor-de-recursos)

**The threat model is written down.** The trust boundary is the Wi-Fi password.
Inside the LAN the broker accepts anonymous clients on purpose: there are nine
clients, four of them firmware. The ACL locks only what can do real harm, which
is shutting down a PC and the login permits. The README explains the trade-off
and what to change if the LAN stops being trusted.
→ [`servidor/mosquitto`](servidor/mosquitto/README.md)

**Local Tuya, and it heals itself.** Re-pairing a Tuya bulb rotates both its
local key and its MAC address. The bridges rediscover a device when it moves to
another IP, and a helper script refreshes the key.
→ [`servidor/tuya`](servidor/tuya/README.md)

**Operations.** Every service runs as a systemd unit. Backups go to an external
disk every week, and the script refuses to run if the disk isn't mounted, so it
never fills the disk it's supposed to protect. The Mac powers itself back on
after an outage. GitHub Actions validates the Home Assistant configuration in
the same container image the server runs, and builds both firmwares and runs
the HomeDeck's host tests on every push that touches them.
→ [`servidor`](servidor/README.md), [`.github/workflows`](.github/workflows)

## A few bugs worth telling

- **The Wi-Fi 6 router lost about half the packets from the ESP8266 nodes.** The
  fix was to force 802.11g and lower the transmit power to 14 dBm.
- **One long swipe sent the HomeDeck "back" three times.** Deleting an LVGL
  screen resets the input device, so the same finger kept producing new
  gestures. The fix was to wait for the release.
- **The relay's ESP-NOW replies reached the HomeDeck and were thrown away.**
  Listening to the air in promiscuous mode showed why. The ESP8266 puts the
  destination MAC where ESP-NOW expects `ff:ff:ff:ff:ff:ff`, and ESP-IDF 5
  drops those frames. Now the relay replies by broadcast, and the signature
  still says who each reply is for.
- **Without a router, the ESP8266 scans all 13 channels** looking for it, and
  ESP-NOW only works on a shared channel. Both devices now store the router's
  channel and wait there.

## Mascots

<p align="center">
  <img src="docs/img/homedeck-mascotas.png" alt="The three HomeDeck mascots on the rest screen: a salmon nigiri, a frog hugging a nigiri, and a Chilean completo" width="640">
</p>

The rest screen has a mascot whose mood comes from the house. It gets lost
without Wi-Fi, worries when the server reaches 70 °C, falls asleep late at night
and smiles when lights are on. It also reacts to the device's IMU: it looks the
way the HomeDeck is tilted and gets dizzy when shaken. Each body is original
vector art (SVG), converted into an LVGL image. The face is drawn on top with
small LVGL objects that animate at 30 fps, so every expression works on every
mascot.
→ [`firmware/homedeck`](firmware/homedeck/README.md#la-mascota)

## Repository layout

```
homelab/
├── firmware/            Firmware for the devices
│   ├── homedeck/        Desk controller: ESP32-S3, ESP-IDF, LVGL
│   ├── esp01_relay/     Lamp relay: ESP-01S, PlatformIO
│   ├── riego/           Irrigation node (in progress): ESP8266, PlatformIO
│   └── comun/           ESP-NOW frame format shared by both
├── servidor/            Everything that runs on the Mac mini
│   ├── homeassistant/   Configuration, automations, dashboard
│   ├── mosquitto/       Broker configuration and ACL
│   ├── tuya/  led/      Light bridges: Tuya (local) and BLE
│   ├── tuya_beacon/     Bluetooth-only Tuya bulb (BLE advertisements)
│   ├── teclado/         MK-16 keypad bridge
│   ├── push/  monitor/  logger/   Alerts to the phone, server health, sensor log
│   ├── obsidian/        CouchDB for Obsidian sync over Tailscale
│   └── systemd/  ssh/   Service units, SSH hardening, backup and restore scripts
├── pc/                  Windows agent
├── docs/                Architecture notes and images
└── COMANDOS.md          Terminal cheat sheet: check and fix each part
```

## Documentation

Each folder has its own README, **in Spanish**. They explain why each decision
was made, what went wrong along the way, and how to rebuild that part from
scratch. A good place to start is [`docs/arquitectura.md`](docs/arquitectura.md).
For day-to-day operation, [`COMANDOS.md`](COMANDOS.md) collects the commands to
check and fix every part from a terminal, by device and by symptom.

## Using it on your own network

The code keeps the real addresses of my home network: `192.168.1.x` IPs (the
server, the HomeDeck, the relay) and a few device MACs (the LED strip, the
keypad, the PC for Wake-on-LAN). They are private LAN addresses, not reachable
from the internet. To run any part elsewhere, change them to match your network:
`grep -rn "192\.168\." .` lists them. Passwords and keys are never in the repo;
each one has a `.example` file to copy.

## By the numbers

About 11,600 lines of C in the HomeDeck, 5,500 of Python, 900 of C++ in the
relay and 1,000 of Home Assistant YAML, plus 4,800 lines of documentation. In
daily use since September 2026.

## License

[MIT](LICENSE).
