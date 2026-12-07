# Step 1: LD2410C presence detection over serial

Goal: wire the radar to the XIAO ESP32-C6 and print "occupied / vacant" plus what the
radar sees to the Serial Monitor. Matter and Alexa come later.

![Wiring diagram](wiring.svg)

## 1. Meet the two boards

### Seeed Studio XIAO ESP32-C6 (top view, USB-C at the top)

| Left side          | Right side        |
|--------------------|-------------------|
| D0 · GPIO0         | **5V** (USB power out) |
| D1 · GPIO1         | **GND**           |
| D2 · GPIO2         | 3V3               |
| D3 · GPIO21        | **D10 · GPIO18**  |
| D4 · GPIO22 (SDA)  | D9 · GPIO20       |
| D5 · GPIO23 (SCL)  | D8 · GPIO19       |
| **D6 · GPIO16 (TX)** | **D7 · GPIO17 (RX)** |

- The silkscreen says `D6`/`D7`/`D10`; the code uses the GPIO numbers (16/17/18).
- The board has a small yellow user LED (GPIO15). The sketch lights it while the room is occupied.

### HLK-LD2410C (5-pin, 2.54 mm header)

| Name | What it does |
|------|--------------|
| VCC | Power in, **5 V** |
| GND | Ground |
| TX  | The radar **sends** its data out on this pin (3.3 V logic) |
| RX  | The radar **receives** commands on this pin (3.3 V logic) |
| OUT | Goes **HIGH (3.3 V)** while the radar detects a person, LOW otherwise |

**Wire by the names printed on your board.** The header order in the diagram is
drawn for clarity, not to match the physical order. Female-to-female dupont
jumpers plug straight onto the header.

### What the LD2410C can and can't tell you

It's a presence radar, not a tracking radar. For the single strongest target it reports:

- **Moving target**: someone walking or waving. Gives distance in cm and an energy level from 0 to 100.
- **Still target**: someone sitting, typing or sleeping. It picks up breathing and tiny
  movements. Also gives distance and energy.
- It does **not** report left/right position, and it doesn't count people.

The "still" detection is why it's a good fit for room occupancy: a person reading on
the sofa stays detected, while a simple PIR motion sensor would lose them.

```
                  ↑ ~6 m max (9 "gates" × 0.75 m)
           \      |      /
            \     |     /     about ±60° cone
             \    |    /
            [  LD2410C  ]   mount at 1–2 m height, facing the area people use
```

## 2. Wire it (power off, USB unplugged)

| LD2410C | → | XIAO ESP32-C6 | Why |
|---------|---|---------------|-----|
| VCC | → | 5V         | The radar needs 5 V. The 3V3 pin can't power it. |
| GND | → | GND        | Shared ground, needed for the signals to work |
| TX  | → | D7 (GPIO17)  | Radar talks, ESP listens |
| RX  | → | D6 (GPIO16)  | ESP talks, radar listens (not used yet, but wire it now) |
| OUT | → | D10 (GPIO18) | Simple yes/no presence signal, shown next to the UART data |

**TX goes to RX.** A UART has one "mouth" (TX) and one "ear" (RX), so each
side's TX goes to the other side's RX. Wiring TX to TX is the most common mistake.

No level shifter is needed: the LD2410C's signal pins are 3.3 V, the same as the ESP32-C6.

## 3. Set up the Arduino IDE (one time)

1. Install **Arduino IDE 2.x**.
2. Open **Settings → Additional boards manager URLs** and add
   `https://espressif.github.io/arduino-esp32/package_esp32_index.json`
3. In **Boards Manager**, install **esp32 by Espressif Systems**, version **3.x**
   (3.x supports the C6 and includes the Matter library we'll use later).
4. **Tools → Board → esp32 → XIAO_ESP32C6**
5. **Tools → USB CDC On Boot → Enabled** ← required (the sketch refuses to compile without it)
6. **Tools → Port →** the `/dev/cu.usbmodem…` port that appears when you plug in the XIAO.

> Why is "USB CDC On Boot" required? On the ESP32-C6, the chip's first UART
> uses GPIO16/17 by default, the same pins we gave the radar. With this
> option on, `Serial` goes over USB, and GPIO16/17 are free for the radar,
> which runs on a second UART (`Serial1`).

## 4. Upload and watch

1. Open `firmware/01_presence_serial/01_presence_serial.ino`. The IDE also picks
   up `LD2410.h`/`.cpp` from the same folder.
2. Click **Upload**. If it can't connect, hold **BOOT**, tap **RESET**,
   release **BOOT**, and upload again.
3. Open **Serial Monitor** at **115200** baud.

Expected output:

```
=== LD2410C presence — step 1 (serial only) ===
Radar UART1 @ 256000 baud, RX=GPIO17 (D7), TX=GPIO16 (D6), OUT=GPIO18 (D10)
Range limit 400 cm, hold time 5 s
Waiting for radar frames...

>>> ROOM OCCUPIED <<<
[  12034 ms] OCCUPIED | 10 fps | radar: moving+still | OUT pin: HIGH
    moving:  145 cm  energy  62
    still :  150 cm  energy  48
...
>>> ROOM VACANT (no one seen for hold time) <<<
[  58210 ms] vacant   | 10 fps | radar: nobody       | OUT pin: low
```

Try this:
- Walk toward and away from the sensor and watch the **moving** distance change.
- Sit down and stay still. The state should settle on **still**, and the room should stay **OCCUPIED**.
- Leave the room. The radar holds its own presence for about 5 s
  ("unmanned duration"), then the sketch holds 5 s more before it prints **VACANT**.
- Compare the **OUT pin** with the UART state. They should agree, because OUT is the
  radar's own yes/no answer.

## 5. How the code works

```
LD2410C --(report frame, ~10x/sec)--> UART1 --> Parser --> Report{state, distances, energies}
                                                              |
                 moving or still target within 4 m? --yes--> lastSeen = now
                                                              |
                 occupied = (now - lastSeen) < 5 s  --> LED + serial print
```

- [`LD2410.h`/`.cpp`](../firmware/01_presence_serial/LD2410.h) decodes the radar's binary frame:
  - header `F4 F3 F2 F1`
  - 2-byte length
  - the data: `02 AA state movDist movEnergy stillDist stillEnergy detectDist 55 00`
  - tail `F8 F7 F6 F5`

  Distances are little-endian 16-bit values in centimetres. Bytes that don't form a
  valid frame are skipped.
- [`01_presence_serial.ino`](../firmware/01_presence_serial/01_presence_serial.ino) holds the
  occupancy logic. Edit these knobs at the top of the file:
  - `kMaxRangeCm`: ignore targets farther than this, such as a hallway seen through a doorway.
  - `kHoldMs`: extra time after the last detection before the room is declared vacant.
  - `kPrintEveryMs`: how often the status line is printed (10 s). Changes between
    OCCUPIED and VACANT are always printed immediately.

The radar has its own settings too: per-gate sensitivity, max distance, and unmanned
duration. You can change them later with HLKRadarTool, the phone app (the LD2410C has
Bluetooth), or with UART commands from the ESP32. The D6 → RX wire is there for that.

The parser has a host-side test that needs no hardware:

```bash
c++ -std=c++17 -I firmware/01_presence_serial test/test_ld2410.cpp firmware/01_presence_serial/LD2410.cpp -o /tmp/test_ld2410 && /tmp/test_ld2410
```

## 6. Troubleshooting

| Symptom | Likely cause |
|---------|--------------|
| `WARNING: no frames from radar` | Radar TX isn't on D7, VCC/GND is loose, or TX and RX are swapped |
| Compile error about "USB CDC On Boot" | Set **Tools → USB CDC On Boot → Enabled** |
| Serial Monitor is blank | Wrong port or baud (use 115200), or press RESET once the monitor is open |
| OUT always `low` but UART shows a person | OUT wire not on D10, or it's on the wrong header pin |
| Detects people when the room is empty | Fans, curtains or a moving reflection. Lower `kMaxRangeCm`, or lower gate sensitivity in HLKRadarTool. |
| Room goes vacant while someone is sitting still | Person is too far away, or the sensor isn't facing them. Aim it at the seating area. |
