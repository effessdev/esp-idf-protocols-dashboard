# ESP-IDF UART Terminal

A browser-based terminal for talking to any microcontroller over UART, bridged through the ESP32's Wi-Fi and WebSocket connection.

## Wiring

The ESP32 uses UART1 on the following pins:

| ESP32 pin | Direction |
| --------- | --------- |
| GPIO32    | TX        |
| GPIO33    | RX        |
| GND       | -         |

Notes:

- TX on one device always connects to RX on the other (cross-connected), and vice versa.
- Both boards must share a common GND connection for the signal levels to be read correctly.
- Default UART settings: 115200 baud, 8 data bits, no parity, 1 stop bit (8N1).
- Data received by the ESP32 over UART is broadcast live to any connected WebSocket clients at `ws://<device-ip>/ws` and shown in the browser terminal.
- Keystrokes typed in the browser are sent back over the same connection and forwarded out over UART to the STM32.
- Only printable ASCII (0x20-0x7E), newline (`\n`, 0x0A), and backspace (0x08) are supported, in both directions; everything else is dropped by the ESP32 firmware, not the browser.
- A backspace moves the terminal cursor back **and** deletes the character there, rather than just moving back.
- Pressing Enter sends a newline (`\n`) over UART; pressing Backspace sends a backspace (0x08).
