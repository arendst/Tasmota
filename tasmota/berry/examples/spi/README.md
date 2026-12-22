# Berry hardware SPI

The `spi` module is available in every Tasmota32 build with `USE_SPI`. It uses
the configured bus 1 CLK/MISO/MOSI pins; both MOSI and MISO are required.
Configure each CS as **Output Hi**; `ready_pin` may be SPI MISO or a GPIO
configured as Input.

```berry
import spi
import gpio
var device = spi.device(5, 1000000)        # cs, hz [, mode]
print(device.transfer(bytes('F100'))[1])   # CC1101 VERSION; no RF transmission
device.close()

# all options, as a map
device = spi.device({'cs':5, 'ready_pin':gpio.pin(gpio.SPI_MISO), 'hz':1000000})
```

`spi.device(cs [, hz, mode])` or `spi.device(options)`:

| Option | Default | Allowed |
| --- | --- | --- |
| bus | 1 | Only 1 |
| cs | Required | Physical GPIO, Output Hi |
| hz | 1000000 | 100000..40000000 |
| mode | 0 | 0..3 |
| lsb_first | false | Boolean |
| ready_pin | -1 | -1 disables waiting; otherwise MISO or Input |
| ready_level | 0 | 0 or 1 |
| ready_timeout_us | 2000 | 1..10000 |

`transfer(bytes) -> bytes` selects CS, waits for ready if configured, exchanges
the bytes and releases CS. The reply has the same length, including command
bytes; append dummy bytes for reads. Empty input performs no I/O.
A ready timeout releases CS and the transaction before raising `timeout_error`.
Argument/pin conflicts are rejected; electrical disconnection is not detected.

`close()` is idempotent. GC and Berry VM restart also release the CS claim.
The module initializes the configured SPI bus on demand, never ends it and
never reinitializes a running bus.

Shared peripherals must use SPI transactions on the Arduino `SPI` object.
Transfers are not serialized with drivers that use the ESP-IDF `spi_master`
driver on the same host, like uDisplay with DMA enabled: do not share bus 1
with such a display.

### CC1101 packet transport

Upload `tasmota/berry/drivers/cc1101.be` to the filesystem root, then:

```berry
var CC1101 = load('cc1101.be')
var radio = CC1101({'cs':5, 'gdo':21})
radio.configure(profile, 0xC0)    # 47 configuration bytes and a PA value
```

`cs` and `gdo` are required; `miso` defaults to SPI MISO. Optionally configure
GDO0 as a Tasmota Counter (falling edge, no debounce) and pass its zero-based
index as `counter`: it catches the end of a short TX packet even if the high
level of GDO0 was not observed.

Use variable-length FIFO packets, PKTLEN 1–60 and active-high GDO0 sync/end
(0x06). With CRC enabled, set APPEND_STATUS (bad packets are dropped and
`rssi`/`lqi` are updated) or CRC_AUTOFLUSH. `send(payload)` adds the packet
length and blocks for the packet airtime; the timeout is derived from the data
rate in the profile (`xosc` option, default 26 MHz). `receive()` returns a
payload or `nil` while waiting. Call `close()` to power down the radio and
release CS.
