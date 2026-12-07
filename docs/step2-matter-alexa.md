# Step 2: Wi-Fi setup + Matter occupancy sensor for Alexa (or SmartThings)

Goal: the same radar and the same wiring as [step 1](step1-presence-serial.md). The XIAO
now:

1. joins your Wi-Fi, which you pick from a small setup page on your phone, then
2. shows up as a **Matter Occupancy Sensor**. Alexa sees it as a motion sensor, and
   you can use it in routines.

No wiring changes. Everything in this step is firmware and setup.

## How it fits together

```
LD2410C --UART--> XIAO ESP32-C6 --Wi-Fi (Matter)--> Echo (Matter hub) --> Alexa app & routines
                  occupied? true/false              Occupancy Sensing cluster      "motion detected"
```

- **Matter** is a smart-home standard. One device works with Alexa, SmartThings,
  Google and Apple, with no vendor cloud or skill needed.
- The device exposes the standard **Occupancy Sensing** cluster. Alexa supports this as a
  Matter occupancy sensor and shows it as a **motion sensor**.

### What you need
- An **Echo that works as a Matter hub**. Most recent Echo, Echo Dot, Echo Show and
  Echo Hub models do.
- **2.4 GHz Wi-Fi**. The ESP32-C6 can't join 5 GHz-only networks.

## The LED and the BOOT button

| LED (yellow, next to USB-C) | Meaning |
|---|---|
| Blinking 2× per second | **Wi-Fi pairing mode**: join its hotspot from your phone |
| Solid on | Trying to connect to your Wi-Fi |
| Off | Connected, or offline after pairing mode timed out |

| Hold BOOT, then release | Action |
|---|---|
| 3 s | Enter Wi-Fi pairing mode, to change networks. The old network is kept until you save a new one. |
| 10 s | **Factory reset**: forgets Wi-Fi *and* the Alexa/Matter pairing |

The Serial Monitor tells you when you've held it long enough for each action.

## 1. Arduino IDE settings

The same as step 1, plus one new setting:

| Setting | Value |
|---|---|
| Board | XIAO_ESP32C6 (esp32 core **3.x**, latest recommended) |
| USB CDC On Boot | Enabled |
| **Partition Scheme** | **Huge APP (3MB No OTA/1MB SPIFFS)**. The Matter stack doesn't fit the default partition. |

Open [`firmware/02_matter_occupancy/02_matter_occupancy.ino`](../firmware/02_matter_occupancy/02_matter_occupancy.ino)
and upload. The first build takes several minutes, because Matter is large.

## 2. Connect it to your Wi-Fi

On first boot no network is saved, so the board goes straight into **Wi-Fi pairing
mode** and the LED blinks. The Serial Monitor shows:

```
================ WI-FI PAIRING MODE ================
1. On your phone, join Wi-Fi "PresenceSensor-A1B2" (no password)
2. A setup page should open. If not, browse to http://192.168.4.1
3. Pick your network, enter the password, tap Save.
Pairing mode ends after 10 min if no phone connects.
====================================================
```

1. On your phone, open Wi-Fi settings and join **PresenceSensor-XXXX**.
2. A "Sign in to network" page should pop up. If it doesn't, open a browser and go to
   `http://192.168.4.1`.
3. Nearby networks are listed **strongest first**, with signal bars and a 🔒 for
   password-protected ones. Tap yours, type the password, and tap **Save & restart**.
4. The board saves the network in flash, reboots, and connects. The LED is solid while
   it connects and turns **off** once it's on Wi-Fi.
5. Reconnect your phone to your normal Wi-Fi.

### When things go wrong
- **Wrong password or router down:** the board makes **4 attempts** of 20 s each. If all
  4 fail, it goes back into pairing mode (LED blinking).
- **Nobody joins the hotspot for 10 minutes:** pairing mode ends.
  - If a network is saved, the board tries it again (4 more attempts), and the cycle
    repeats. So if your router reboots, the sensor reconnects by itself.
  - If no network is saved, the board stays offline with the LED off. The radar still
    runs and prints to serial. Hold BOOT 3 s, or power-cycle it, to try again.
- **Wi-Fi drops while running:** the board reconnects by itself. After 4 failed attempts,
  it reboots into pairing mode.

> The pairing hotspot is open (no password), and only while pairing mode is on. To
> require a password, set `cfg.hotspotPassword = "atleast8chars";` in `setup()`.
> The Wi-Fi password is stored in the ESP32's flash. It isn't encrypted, so treat a
> lost board like a lost key.

## 3. Get the Matter pairing code

Once the board is on Wi-Fi, Matter starts. While it's unpaired, the Serial Monitor
prints this, and repeats it every minute:

```
------------- MATTER: NOT PAIRED YET -------------
Add it in the Alexa app: Devices -> + -> Add Device -> Matter.
Manual pairing code : 34970112332
QR code (open in a browser, then scan it with the app):
  https://project-chip.github.io/connectedhomeip/qrcode.html?data=MT:Y.K9042C00KA0648G00
--------------------------------------------------
```

Open the QR link on your computer to show a QR code, or use the 11-digit code.

## 4. Pair with Alexa

1. Alexa app → **Devices** → **+** → **Add Device**.
2. Pick **Matter** if it's listed. Otherwise choose **Other**, then **Matter**.
3. When asked "Does your device have a Matter logo?", answer **Yes**.
4. Scan the QR code on your computer screen, or tap **Try another way** and enter
   the 11-digit manual code.
5. Keep the phone near the XIAO, with Bluetooth on. This takes about 1–2 minutes.
6. If the app warns that the device isn't certified, continue. It's your own device,
   built with Matter's development identity.

When pairing succeeds, the Serial Monitor shows:

```
*** Paired with a Matter hub! Occupancy is now visible in the app. ***
```

Give it a friendly name, for example "Office Presence", and assign it to the room.

## 5. Turn devices on and off with routines

Alexa app → **More** → **Routines** → **+**:

| Routine | When this happens | Action |
|---|---|---|
| Lights on | Smart Home → *Office Presence* → **Detects motion** | Turn on the room light or plug |
| Lights off | Smart Home → *Office Presence* → **No motion** (pick a wait, e.g. 5 min) | Turn off the room light or plug |

"Detects motion" here means the room is occupied. Because the LD2410C sees still
people (breathing), the room stays "motion detected" while someone sits quietly.
That's the big advantage over a normal PIR motion sensor.

Delays add up before lights go off:

1. The radar keeps reporting presence for about 5 s after you leave.
2. The firmware holds `kHoldMs` (5 s) more.
3. Then the "No motion for…" wait in your Alexa routine applies.

Set the routine wait to whatever feels right; 2–5 minutes is typical.

## 6. Also want SmartThings? (optional)

Matter allows **multi-admin**, so the same sensor can be in Alexa *and* SmartThings
at once:

1. Alexa app → the device → **Settings** → **Other assistants and apps** →
   **Add another**. Alexa shows a new pairing code.
2. SmartThings app → **+** → **Add device** → **Scan** / **Matter** → enter that code.

If you'd rather use only SmartThings, pair it there directly with the code from the
Serial Monitor.

## 7. Troubleshooting

| Symptom | Likely cause / fix |
|---|---|
| Sketch too big / won't link | Partition Scheme isn't "Huge APP" |
| Hotspot doesn't appear | The LED must be blinking. If it's solid, the board is still trying the saved network (up to 4 × 20 s). Or hold BOOT 3 s. |
| Setup page doesn't pop up | Browse to `http://192.168.4.1`. Some phones also need mobile data switched off while on the hotspot. |
| Your network isn't listed | It's 5 GHz only or out of range. Tap **Rescan**, or type the name in yourself. |
| After saving, the LED goes solid, then blinks again | 4 attempts failed: wrong password, or the network uses WPA3-only / enterprise security |
| Alexa can't find the device | Phone Bluetooth off or too far away. Or it was already paired: factory reset (hold BOOT 10 s) and remove the old device in the app. |
| Paired, but Alexa says "device unresponsive" | Echo and XIAO are on different networks or VLANs, or the router blocks IPv6/multicast between them |
| Room never goes vacant in Alexa | Check the Serial Monitor. If it says "vacant" there, the routine's "No motion" wait is just longer than you expect. |
