# MatterESPPresense

A room presence sensor built from a **Seeed Studio XIAO ESP32-C6** and an **HLK-LD2410C**
24 GHz radar. The end goal is to expose occupancy to Alexa over Matter, so it can switch
other devices in the room on and off.

Built step by step:

| Step | What | Status |
|------|------|--------|
| 1 | Wire the radar and print presence to serial: [guide](docs/step1-presence-serial.md) | ✅ |
| 2 | Wi-Fi setup from your phone + Matter Occupancy Sensor for Alexa: [guide](docs/step2-matter-alexa.md) | ✅ (needs testing on hardware) |
| 3 | Alexa routines: occupied → lights on, vacant → off | planned |

![Wiring](docs/wiring.svg)
