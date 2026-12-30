# ESP-IDF Protocols Dashboard

- [x] UART
- [x] SPI
- [ ] I2C
- [ ] CAN
- [ ] I2S

## Wiring

### UART (ESP32 <-> STM32)

The ESP32 uses UART1 on the following pins:

| ESP32 pin | Direction | Connect to STM32 |
| --------- | --------- | ---------------- |
| GPIO32    | TX        | STM32 RX         |
| GPIO33    | RX        | STM32 TX         |
| GND       | -         | STM32 GND        |

Notes:

- TX on one device always connects to RX on the other (cross-connected), and vice versa.
- Both boards must share a common GND connection for the signal levels to be read correctly.
- Default UART settings: 115200 baud, 8 data bits, no parity, 1 stop bit (8N1).
- Data received by the ESP32 is logged over the serial monitor and broadcast live to any
  connected WebSocket clients at `ws://<device-ip>/ws`, displayed on the dashboard page.

### SPI (ESP32 <-> Master)

The ESP32 acts as an SPI slave on `SPI2_HOST`, using the following pins:

| ESP32 pin | Function | Connect to SPI master   |
| --------- | -------- | ----------------------- |
| GPIO13    | MOSI     | Master MOSI             |
| GPIO12    | MISO     | Master MISO             |
| GPIO14    | SCLK     | Master SCLK             |
| GPIO15    | CS       | Master CS (chip select) |
| GND       | -        | Master GND              |

Notes:

- The ESP32 is the SPI **slave**: it does not drive the clock or chip select, and it
  cannot initiate a transaction — the master must clock data for anything to happen.
- Both boards must share a common GND connection for the signal levels to be read correctly.
- GPIO12 is a strapping pin that sets flash voltage at boot (sampled low = 3.3V). Avoid
  driving this line high during reset, or double-check your datasheet before relying on
  this pinout long-term.
- Each transaction is fixed at 128 bytes in both directions (full-duplex): whatever the
  master clocks in is captured, and the ESP32 always replies with `"OK"` (zero-padded to
  128 bytes) in the same transaction.
- Because the reply is prepared before a transaction starts, it reflects a fixed "OK"
  response and does not depend on data received in the same transaction.
- Data received by the ESP32 is logged over the serial monitor and broadcast live to any
  connected WebSocket clients at `ws://<device-ip>/ws`, displayed on the dashboard page.
