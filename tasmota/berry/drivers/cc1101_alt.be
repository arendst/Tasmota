#-------------------------------------------------------------
 - Generic packet-mode CC1101 transport over the Berry `spi` module
 -
 - Variable-length FIFO packets, active-high GDO0 sync/end signal (IOCFG0 = 0x06).
 -
 - Wiring: CSn on a GPIO configured as `Output Hi`, SO on SPI MISO,
 - GDO0 on any GPIO (optionally configured as a Counter, see `counter`).
 -
 - Usage:
 -   var CC1101 = load('cc1101.be')    # or `import cc1101` when in the filesystem root
 -   var radio = CC1101({'cs':5, 'gdo':21})
 -   radio.configure(profile, 0xC0)      # 47 bytes exported from SmartRF Studio, PA value
 -   radio.send(bytes('0102030405'))
 -   var payload = radio.receive()       # call periodically, returns bytes or nil
 -   radio.close()
 -
 - Options for `init(options:map)`:
 -   cs       (required) CSn GPIO, configured as Output Hi
 -   gdo      (required) GDO0 GPIO
 -   miso     SO GPIO used for the CHIP_RDYn wait (default: SPI MISO)
 -   hz       SPI clock (default 1000000)
 -   counter  zero-based Counter index on GDO0 (falling edge, no debounce), or nil (default).
 -            Optional: catches the end of a TX packet even if GDO0 high was not observed.
 -   xosc     crystal frequency in Hz used for airtime computation (default 26000000)
 -
 - When APPEND_STATUS is enabled, `rssi` (dBm) and `lqi` of the last received packet are
 - available. With hardware CRC enabled, bad packets reaching the driver are
 - dropped and counted in stats['crc'].
 -
 - `send()` waits for the end of transmission and blocks Tasmota for the packet airtime.
 -------------------------------------------------------------#

class CC1101

  var bus, gdo, counter, xosc
  var configured, packet_limit, status_len, crc_check
  var byte_us, tx_overhead        # airtime of one byte in us, and bytes added around the payload
  var rx_length, rx_deadline
  var rssi, lqi
  var stats

  def init(options)
    import spi
    import gpio
    var cs = options.find('cs')
    var gdo = options.find('gdo')
    if cs == nil || gdo == nil
      raise 'value_error', "CC1101 requires 'cs' and 'gdo' options"
    end
    self.gdo = gdo
    self.counter = options.find('counter')
    self.xosc = options.find('xosc', 26000000)
    self.configured = false
    self.stats = {'tx':0, 'rx':0, 'overflow':0, 'errors':0, 'crc':0, 'rearm':0}
    self.bus = spi.device({'cs':cs, 'ready_pin':options.find('miso', gpio.pin(gpio.SPI_MISO)), 'hz':options.find('hz', 1000000)})
    try
      var partnum = self.read_status(0x30 #-PARTNUM-#)
      var version = self.read_status(0x31 #-VERSION-#)
      if partnum != 0x00 || version == 0x00 || version == 0xFF
        raise 'io_error', format("CC1101 not detected (PARTNUM 0x%02X VERSION 0x%02X)", partnum, version)
      end
    except .. as e, m
      # Do not send radio commands to an unidentified SPI device.
      self.bus.close()
      self.bus = nil
      raise e, m
    end
  end

  def close()
    self.configured = false
    if self.bus != nil
      try
        self.strobe(0x36 #-SIDLE-#)
        self.strobe(0x39 #-SPWD-#)          # power down when CSn goes high
      except ..
      end
      self.bus.close()
      self.bus = nil
    end
  end

  #############################################################
  # Low-level register access
  def strobe(command)
    return self.bus.transfer(bytes().add(command))[0]
  end
  def read_reg(address)
    return self.bus.transfer(bytes().add(address | 0x80 #-READ-#).add(0))[1]
  end
  def read_status(address)
    return self.bus.transfer(bytes().add(address | 0xC0 #-READ|BURST-#).add(0))[1]
  end
  def write_reg(address, value)
    self.bus.transfer(bytes().add(address).add(value))
  end
  def write_burst(address, data)
    self.bus.transfer(bytes().add(address | 0x40 #-BURST-#) + data)
  end
  def read_burst(address, length)
    var b = bytes()
    b.resize(length + 1)
    b[0] = address | 0xC0 #-READ|BURST-#
    return self.bus.transfer(b)[1..length]
  end

  # RXBYTES/TXBYTES may be read wrong while they change (errata): read until two values agree
  def stable_status(address)
    var previous = self.read_status(address)
    if previous & 0x80  return previous end
    var minimum = previous & 0x7F
    for i: 0..5
      var current = self.read_status(address)
      if current & 0x80  return current end
      if current == previous  return current end
      if (current & 0x7F) < minimum  minimum = current & 0x7F end
      previous = current
    end
    # RXBYTES can increase while bytes arrive. An underestimate is safe:
    # leave data in FIFO and inspect it again rather than flushing a valid frame.
    return minimum
  end

  def wait_idle(ms)
    var until = tasmota.millis(ms)
    while !tasmota.time_reached(until)
      if (self.read_status(0x35 #-MARCSTATE-#) & 0x1F) == 0x01 #-STATE_IDLE-#  return end
    end
    raise 'timeout_error', 'CC1101 did not enter IDLE'
  end

  def idle()
    self.strobe(0x36 #-SIDLE-#)
    self.wait_idle(15)
  end

  # flush both FIFOs, must be in IDLE
  def flush_fifos()
    self.strobe(0x3A #-SFRX-#)
    self.strobe(0x3B #-SFTX-#)
    self.rx_length = nil
  end

  def recover()
    self.idle()
    self.flush_fifos()
    self.strobe(0x34 #-SRX-#)
  end

  #############################################################
  # Configuration
  def configure(registers, pa)
    if !isinstance(registers, bytes) || size(registers) != 47
      raise 'value_error', 'profile must contain 47 bytes'
    end
    if (registers[0x08 #-PKTCTRL0-#] & 0x33) != 0x01
      raise 'value_error', 'expected variable-length FIFO packets'
    end
    if (registers[0x02 #-IOCFG0-#] & 0x7F) != 0x06 || registers[0x06 #-PKTLEN-#] < 1 || registers[0x06 #-PKTLEN-#] > 60
      raise 'value_error', 'expected active-high GDO0 sync/end and PKTLEN 1..60'
    end
    var append_status = (registers[0x07 #-PKTCTRL1-#] & 0x04) != 0
    var crc_en = (registers[0x08 #-PKTCTRL0-#] & 0x04) != 0
    var crc_autoflush = (registers[0x07 #-PKTCTRL1-#] & 0x08) != 0
    if crc_en && !append_status && !crc_autoflush
      raise 'value_error', 'CRC enabled: set APPEND_STATUS or CRC_AUTOFLUSH to drop bad packets'
    end
    self.configured = false
    self.idle()
    self.write_burst(0x00, registers)
    self.write_reg(0x3E #-PATABLE-#, pa)
    for address: 0 .. 46
      if self.read_reg(address) != registers[address]
        raise 'io_error', format("CC1101 profile mismatch at 0x%02X", address)
      end
    end
    self.status_len = append_status ? 2 : 0
    self.crc_check = crc_en && append_status
    self.compute_airtime(registers)
    self.strobe(0x33 #-SCAL-#)
    self.wait_idle(20)
    self.flush_fifos()
    self.strobe(0x34 #-SRX-#)
    self.packet_limit = registers[0x06 #-PKTLEN-#]
    self.rssi = nil
    self.lqi = nil
    self.configured = true
  end

  # Derive the on-air duration of a byte and the packet overhead from the profile
  def compute_airtime(registers)
    var drate_e = registers[0x10 #-MDMCFG4-#] & 0x0F
    var drate_m = registers[0x11 #-MDMCFG3-#]
    var rate = (256.0 + drate_m) * (1 << drate_e) * self.xosc / 268435456.0    # baud
    var bit_factor = 1
    if registers[0x12 #-MDMCFG2-#] & 0x08  bit_factor *= 2 end      # Manchester
    # FEC only applies to fixed-length packets (CC1101 datasheet, section 18.1).
    self.byte_us = 8000000.0 * bit_factor / rate
    var preamble = [2, 3, 4, 6, 8, 12, 16, 24][(registers[0x13 #-MDMCFG1-#] >> 4) & 0x07]
    var sync_mode = registers[0x12 #-MDMCFG2-#] & 0x07
    var sync = (sync_mode == 0 || sync_mode == 4) ? 0 : ((sync_mode == 3 || sync_mode == 7) ? 4 : 2)
    var crc = (registers[0x08 #-PKTCTRL0-#] & 0x04) ? 2 : 0
    self.tx_overhead = preamble + sync + 1 + crc                # + length byte
  end

  #############################################################
  # Transmit, blocking for the packet airtime
  def send(payload)
    import gpio
    if !self.configured || size(payload) < 1 || size(payload) > self.packet_limit
      raise 'value_error', 'radio not configured or invalid packet length'
    end
    self.idle()
    self.strobe(0x33 #-SCAL-#)
    self.wait_idle(20)
    self.flush_fifos()
    self.write_burst(0x3F #-FIFO-#, bytes().add(size(payload)) + payload)
    var edge = (self.counter != nil) ? gpio.counter_read(self.counter) : nil
    var started = false
    var done = false
    # twice the airtime, plus calibration and settling margin
    var airtime_ms = (self.tx_overhead + size(payload)) * self.byte_us / 1000
    var timeout = int(2 * airtime_ms) + 20
    var until = tasmota.millis(timeout)
    self.strobe(0x35 #-STX-#)
    var check_at = tasmota.millis(int(airtime_ms))
    # Tight, bounded TX turnaround; do not wait a 50 ms scheduler tick.
    while !tasmota.time_reached(until)
      var level = gpio.digital_read(self.gdo)
      if level == 1  started = true end
      if started && level == 0
        done = true
        break
      end
      if edge != nil && gpio.counter_read(self.counter) != edge
        done = true
        break
      end
      # If the entire GDO0 pulse was missed, an empty FIFO alone is insufficient.
      if !started && tasmota.time_reached(check_at)
        var state = self.read_status(0x35 #-MARCSTATE-#) & 0x1F
        if state == 0x01 #-IDLE-# || state == 0x0D #-RX-# || state == 0x12 #-FSTXON-#
          if self.stable_status(0x3A #-TXBYTES-#) == 0
            done = true
            break
          end
        end
        check_at = tasmota.millis(1)
      end
    end
    var txbytes = self.stable_status(0x3A #-TXBYTES-#)
    if !done || txbytes != 0
      self.stats['errors'] += 1
      self.recover()
      raise 'timeout_error', 'CC1101 TX did not complete'
    end
    self.strobe(0x34 #-SRX-#)
    self.stats['tx'] += 1
  end

  #############################################################
  # Receive, non-blocking: returns the payload as bytes or nil
  def receive()
    import gpio
    if !self.configured  raise 'io_error', 'radio not configured' end
    # A completed packet is retained in FIFO even after GDO0 goes low.
    var available = self.stable_status(0x3B #-RXBYTES-#)
    if available & 0x80
      self.stats['overflow'] += 1
      self.recover()
      raise 'io_error', 'CC1101 RX overflow'
    end
    if available == 0
      if self.rx_length != nil && tasmota.time_reached(self.rx_deadline)
        self.stats['errors'] += 1
        self.recover()
        raise 'timeout_error', 'incomplete CC1101 FIFO packet'
      end
      return nil
    end
    if gpio.digital_read(self.gdo) != 0  return nil end      # packet still being received
    if self.rx_length == nil
      self.rx_length = self.bus.transfer(bytes().add(0xBF #-FIFO|READ-#).add(0))[1]
      self.rx_deadline = tasmota.millis(100)    # ms to complete a partially read FIFO packet
      available -= 1
      if self.rx_length < 1 || self.rx_length > self.packet_limit
        self.stats['errors'] += 1
        var bad = self.rx_length
        self.recover()
        raise 'io_error', 'invalid CC1101 packet length ' + str(bad)
      end
    end
    # Preserve the consumed length if a status snapshot preceded packet completion.
    var needed = self.rx_length + self.status_len
    if available < needed
      if tasmota.time_reached(self.rx_deadline)
        self.stats['errors'] += 1
        self.recover()
        raise 'timeout_error', 'incomplete CC1101 FIFO packet'
      end
      return nil
    end
    var frame = self.read_burst(0x3F #-FIFO-#, needed)
    var length = self.rx_length
    self.rx_length = nil
    # Re-arm if RXOFF_MODE left the receiver in IDLE.
    if (self.read_status(0x35 #-MARCSTATE-#) & 0x1F) == 0x01 #-STATE_IDLE-#
      self.strobe(0x34 #-SRX-#)
      self.stats['rearm'] += 1
    end
    if self.status_len > 0
      var raw = frame[length]
      self.rssi = ((raw >= 128) ? raw - 256 : raw) / 2.0 - 74
      self.lqi = frame[length + 1] & 0x7F
      if self.crc_check && (frame[length + 1] & 0x80) == 0
        self.stats['crc'] += 1
        return nil
      end
    end
    self.stats['rx'] += 1
    return frame[0 .. length - 1]
  end
end

return CC1101
