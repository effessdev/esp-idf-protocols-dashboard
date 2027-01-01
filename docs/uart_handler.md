# uart_handler.c

## uart_init()

### uart_driver_install()

Parameters:

- `uart_num` (`uart_port_t`): Selects the UART hardware controller instance (from `0` up to `UART_NUM_MAX - 1`) to install the driver on.
- `rx_buffer_size` (`int`): Sets the byte size of the driver's RX ring buffer, which must be greater than `UART_HW_FIFO_LEN(uart_num)`.
- `tx_buffer_size` (`int`): Sets the byte size of the driver's TX ring buffer (or `0` to bypass buffering and block TX calls until transmission finishes).
- `queue_size` (`int`): Sets the maximum depth of the FreeRTOS event queue used to post UART events.
- `uart_queue` (`QueueHandle_t *`): Output pointer where the driver writes the created event queue handle, or `NULL` to disable event queuing.
- `intr_alloc_flags` (`int`): Bitwise OR of `ESP_INTR_FLAG_*` flags controlling interrupt allocation, excluding `ESP_INTR_FLAG_IRAM`. Pass `0` to let ESP-IDF pick a normal default slot. 0 is the right default for almost every UART setup in ESP-IDF. Only pass something else if you have a specific reason.

`UART_HW_FIFO_LEN(uart_num)` is an ESP-IDF macro (in `driver/uart.h`) that expands to the hardware FIFO buffer length (`SOC_UART_FIFO_LEN`, typically `128` bytes on ESP32 targets) for UART controller `uart_num`. It replaces the deprecated `UART_FIFO_LEN` macro.

For basic UART use, as long as your current `rx_buffer_size` is already greater than `UART_HW_FIFO_LEN(uart_num)` (`> 128` bytes on most ESP32 targets), you won't need to change it.

Setting `tx_buffer_size` to `0` disables the driver's TX ring buffer and makes `uart_write_bytes()` block until the UART hardware FIFO has finished transmitting all bytes. Here, we aren't transmitting anything (only reading), so this is the best option to save RAM.

When queue_size is 0: No event queue is allocated (uart_queue should be NULL), so you poll or block with uart_read_bytes() instead of xQueueReceive().

### uart_param_config()

#### Parameter 1

UART_PORT_NUM

#### Parameter 2

This contains the configuration.

- baud_rate
- data_bits: length of the data in bits (generally we use 8, for text)
- parity: UART_PARITY_DISABLE means no parity bit. otherwise, a parity bit is added before the stop bit. UART_PARITY_ODD makes total number of 1s in the data bits + parity bit odd. UART_PARITY_EVEN makes it even.
- stop_bits: number of stop bits to add to the end (stops bits have value 1),
- flow_ctrl = UART_HW_FLOWCTRL_DISABLE (use this for most UART setups)
- source_clk = UART_SCLK_DEFAULT (use this for most UART setups)

Each packet starts with the bit 1. Example packet:

```
1111 0 10101010 P 1 1111
^^^^ ^ ^^^^^^^^ ^ ^ ^^^^
idle S data(8)  P T idle
```

S = start, T = stop.

### uart_set_pin()

`uart_set_pin(uart_num, tx_io_num, rx_io_num, rts_io_num, cts_io_num)`:

- `uart_num` — UART port (`UART_NUM_0`, `1`, `2`)
- `tx_io_num` — TX GPIO (or `UART_PIN_NO_CHANGE`)
- `rx_io_num` — RX GPIO (or `UART_PIN_NO_CHANGE`)
- `rts_io_num` — RTS GPIO (or `UART_PIN_NO_CHANGE`)
- `cts_io_num` — CTS GPIO (or `UART_PIN_NO_CHANGE`)

### Tips

On ESP-IDF, you can call uart_set_pin(UART_PORT_NUM, tx_io_num, rx_io_num, rts_io_num, cts_io_num) at runtime to reassign TX, RX, RTS, and CTS to different GPIOs, subject to chip-specific pin constraints (such as input-only GPIOs for TX or RTC/strapping pins).

## uart_read_task()

Filters every byte read from UART before broadcasting it over WebSocket, keeping only:

- printable ASCII: `0x20`-`0x7E`
- newline: `0x0A`
- backspace: `0x08`

Any other byte (other control characters, `DEL` 0x7F, or non-ASCII) is dropped. This keeps the browser terminal simple: it only ever has to handle "append a printable character", "start a new line", or "erase the previous character" (backspace), and it guarantees the WS text frame is always valid UTF-8.

The identical filter is applied in `ws_server.c` on the reverse path (WebSocket -> UART), so only the same three categories of byte are ever written out to the STM32, regardless of what a WS client sends.
