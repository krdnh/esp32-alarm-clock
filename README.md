# ESP32 Alarm Clock

A simple alarm clock for the ESP32 with a 4-digit TM1637 display, two buttons,
a status LED and a passive buzzer. Written with the Arduino framework in
PlatformIO. The code never blocks: buttons, display, clock and melody are all
driven by `millis()`.

## Features

- 24-hour clock (HH:MM) with a blinking colon
- One alarm that you can switch on and off, with an LED showing when it is on
- Setting the time and the alarm with two buttons; the digits being edited blink
- Holding **+** repeats the increment
- Leaves edit mode without saving after 10 s of inactivity
- Shows the alarm time for 5 s, then returns to the clock
- Plays a melody (Tárrega's "Gran Vals", known as the Nokia tune) until any button is pressed
- While the alarm rings, the display alternates between the time and `AL`

## Hardware

| Part               | ESP32 pin |
|--------------------|-----------|
| TM1637 CLK         | GPIO 18   |
| TM1637 DIO         | GPIO 19   |
| SET button         | GPIO 21   |
| + button           | GPIO 22   |
| Alarm LED          | GPIO 23   |
| Passive buzzer     | GPIO 26   |

The buttons connect the pin to GND; the internal pull-ups are used
(`INPUT_PULLUP`). The LED needs a series resistor (about 220–330 Ω).

### Wiring

![Wiring diagram](docs/wiring.png)

```text
ESP32                          Component
──────────────────────────────────────────────────────────
3V3      ───────────────────── TM1637 VCC
GND      ───────────────────── TM1637 GND
GPIO 18  ───────────────────── TM1637 CLK
GPIO 19  ───────────────────── TM1637 DIO

GPIO 21  ────── [ SET ] ────── GND
GPIO 22  ────── [  +  ] ────── GND

GPIO 23  ── 220 Ω ── (A) LED (K) ── GND
GPIO 26  ── (+) Buzzer (−) ──────── GND
```

## Controls

| Where                 | Action           | Result                                       |
|-----------------------|------------------|----------------------------------------------|
| Clock                 | SET click        | Show the alarm time                          |
| Clock                 | SET hold (1.2 s) | Set the time (hours → minutes)               |
| Alarm screen          | SET hold (1.2 s) | Set the alarm (hours → minutes)              |
| Clock / alarm screen  | + click          | Switch the alarm on or off                   |
| Editing               | + click / hold   | Increase hours or minutes                    |
| Editing               | SET click        | Next field; after the minutes, save          |
| Alarm ringing         | any button       | Stop the alarm                               |

## Build and upload

You need [PlatformIO](https://platformio.org/) (the VS Code extension or the CLI).

```
pio run              # build
pio run -t upload    # upload to the board
```

The project uses `espressif32@^6.x`, which ships Arduino-ESP32 core 2.0.x
(the `ledcSetup` / `ledcAttachPin` API). The TM1637 library
(`smougenot/TM1637`) is installed automatically.

## Limitations

- There is no RTC or NTP, so the time resets to 12:00 after a power loss
  and slowly drifts over time.
