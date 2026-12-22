# DeskBuddy with UNIHIKER K10 – Air Quality Monitor Pet Robot

My latest and most advanced **DeskBuddy pet robot**, built on the **DFRobot UNIHIKER K10**. I made it to keep an eye on my room's air quality, because I use 3D printers and soldering irons for hours. It shows TVOC, eCO2, temperature, humidity and light on a neon dashboard, and when the air or the temperature gets dangerous it warns me with **sound and red light** – and the robot turns red with a danger sign.

![DeskBuddy K10 pet robot](DeskBuddy_ESP32-S3_Pet_Robot.jpg.jpeg)

## 🎥 Watch the video

[![Watch the build video on YouTube](https://img.youtube.com/vi/jUn23jhSjs8/maxresdefault.jpg)](https://youtu.be/jUn23jhSjs8)

▶️ **https://youtu.be/jUn23jhSjs8**

## ✨ Features

- **Air quality dashboard** – AQI, TVOC and eCO2 (ENS160) with a live chart, plus temperature, humidity and light intensity, and a small DeskBuddy eye
- **Weather page** – weather forecast from OpenWeatherMap with animated plants that sway with the wind
- **DeskBuddy faces** – animated robot eyes with moods
- **Retro game clock** – Mario, Pac-Man, Tetris, Pong, Space Invaders, Snake, Dino, Asteroids and a standard clock
- **Danger alarm** – beeps, flashes the RGB LEDs red and turns DeskBuddy red with a danger sign when:
  - temperature goes above 36 °C (or below 5 °C)
  - AQI is 4 or 5
  - eCO2 is 1500 ppm or more
  - TVOC is 2200 ppb or more
- **Dark / light mode** – hold button B
- **Battery powered** with an on/off switch, in a 3D-printed desk case

![Weather dashboard](weather%20dash.jpeg)

## 🧰 Parts used

| Part | Link |
| --- | --- |
| DFRobot UNIHIKER K10 (ESP32-S3) | [DFRobot](https://www.dfrobot.com/product-2904.html?tracking=XZvOz5z3NEqW1r78PKacowLPodJzloxpVgerUnLJM9RHX6DTAlGdHR2fSbrLOfiF) |
| DFRobot ENS160 Air Quality Sensor (SEN0515) | [DFRobot](https://www.dfrobot.com/product-2623.html?tracking=XZvOz5z3NEqW1r78PKacowLPodJzloxpVgerUnLJM9RHX6DTAlGdHR2fSbrLOfiF) |
| Ufine Battery 3.8V 2100mAh LiPo | [Ufine Battery](https://www.ufinebattery.com/products/3-8-v-2100mah-lithium-ion-battery-122460/) |
| On/off slide switch | – |
| 3D-printed enclosure | files in [`3d file`](3d%20file) |

## 🔌 Wiring

The ENS160 connects to the K10's **Gravity I2C** port (address `0x53`):

| ENS160 | UNIHIKER K10 |
| --- | --- |
| 3V3 | + (3.3 V) |
| GND | − (GND) |
| SCL | C (SCL) |
| SDA | D (SDA) |

The battery's red (+) wire goes through the on/off switch (middle pin + one side pin).

## 🖨️ 3D-printed case

| File | Print orientation |
| --- | --- |
| `K10_Desk_Back.stl` | flat back face on the bed |
| `K10_Desk_Front.stl` | screen face down |
| `K10_Landscape_Buttons.stl` | flange down (2 + 1 spare) |

PLA or PETG, 0.2 mm layers, 3 walls, 15 % infill, **no supports**.

**Assembly**
1. Push the K10 into the front bezel from behind (screen first, USB-C on the left) – the hooks click over the board.
2. Drop the two button plungers into the holes in the top of the back part.
3. Glue the switch and the ENS160 into their frames on the inside of the back.
4. Place the battery flat against the back wall.
5. Close the case with **4 × M2 × 12 mm** countersunk screws from the front.

## 💻 Software setup

1. Install the **Arduino IDE** and add the **UNIHIKER** board package, then select the board **UNIHIKER K10**.
2. Install these libraries from the Library Manager:
   - `DFRobot_ENS160`
   - `Adafruit GFX Library` (and `Adafruit BusIO`)
   - `Arduino_JSON`
3. **File → Preferences → Compiler warnings: `Default`** (on "All" the K10 package turns warnings into errors).
4. If you have your own copy of `TFT_eSPI` in your Arduino libraries folder, move it out – the K10 package already includes it.
5. Open the sketch and fill in your Wi-Fi name and password, your OpenWeatherMap API key and your city at the top.
6. Upload!

## 🎮 Buttons

| Button | Tap | Hold |
| --- | --- | --- |
| A | next page | back to the dashboard |
| B | change mood / next clock face | dark / light mode |

When the alarm is beeping, press A or B once to silence it.

## 🙏 Credits

- Retro Game Clock faces by [TechTalkies](https://github.com/TechTalkies/Retro-Game-Clock)
- DeskBuddy by Edison Science Corner

## ☕ Support

If you like this project, please subscribe to my channel and consider buying me a coffee!

- YouTube: [Edison Science Corner](https://www.youtube.com/@EDISON_SCIENCE_CORNER)
- Buy Me a Coffee: **https://buymeacoffee.com/esclabs**

[![Buy Me a Coffee](https://img.shields.io/badge/Buy%20Me%20a%20Coffee-support-yellow?logo=buymeacoffee)](https://buymeacoffee.com/esclabs)
