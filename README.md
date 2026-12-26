# ESP-IDF Protocols Dashboard

- [x] UART
- [ ] SPI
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
