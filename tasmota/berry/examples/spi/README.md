# Berry hardware SPI

Enable `USE_BERRY_SPI` in a Tasmota32 build with `USE_SPI`:

```ini
[env:tasmota32-berry-spi]
extends = env:tasmota32
build_flags = ${env:tasmota32.build_flags}
              -DUSE_BERRY_SPI
```

Add this to `platformio_tasmota_cenv.ini`; build with
`pio run -e tasmota32-berry-spi`. SPI is opt-in and uses the configured
bus 1 CLK/MISO/MOSI pins. Both MOSI and MISO are required. Configure each CS
as **Output Hi**; ready_pin may be SPI MISO or a GPIO configured as Input.

```berry
import spi
var device = spi.device({'cs':5, 'ready_pin':19, 'hz':1000000})
print(device.transfer(bytes('F100'))[1])  # CC1101 VERSION; no RF transmission
device.close()
```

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
up to 256 bytes and releases CS. The reply has the same length, including
command bytes; append dummy bytes for reads. Empty input performs no I/O.
A ready timeout releases CS and the transaction before raising `timeout_error`.
Argument/pin conflicts are rejected; electrical disconnection is not detected.

`close()` is idempotent. GC and Berry VM restart also release the CS claim.
The module initializes the configured SPI bus on demand, never ends it and
never reinitializes a running bus. Shared peripherals must use SPI transactions.

### CC1101 packet transport

Upload `tasmota/berry/drivers/cc1101.be` to the filesystem root. Connect
GDO0 to a Tasmota Counter configured for falling edges without debounce.
Pass its physical GPIO as `gdo` and its zero-based Counter index as `counter`;
`cs` and `miso` select CSn and SO. Requires `USE_COUNTER`.

`configure(registers, pa)` takes the 47 configuration bytes and a PA value.
Use normal variable-length FIFO packets, PKTLEN 1–60, APPEND_STATUS off and
active-high GDO0 sync/end (0x06). `send(payload)` adds the packet length;
`receive()` returns a payload or `nil` while waiting. Call `close()` to release CS.
