# Generic packet-mode CC1101 transport over the native Berry SPI module.
# Variable-length FIFO packets, active-high GDO0 sync/end signal.
class CC1101
  var bus, gdo, counter, stats, configured, packet_limit, rx_length, rx_deadline
  def init(options)
    import spi
    self.bus = spi.device({'cs':options.find('cs',5), 'ready_pin':options.find('miso',19), 'hz':options.find('hz',1000000)})
    self.gdo = options.find('gdo',21)
    self.counter = options.find('counter',0)
    self.configured = false
    self.stats = {'tx':0, 'rx':0, 'overflow':0, 'errors':0, 'rearm':0}
    self.rx_length=nil
    if self.read_status(0x30) != 0
      self.close()
      raise 'io_error', 'CC1101 PARTNUM mismatch'
    end
  end
  def close()
    self.configured=false
    if self.bus != nil
      self.bus.close()
      self.bus = nil
    end
  end
  def strobe(command)
    var b=bytes()
    b.add(command)
    return self.bus.transfer(b)[0]
  end
  def read_reg(address)
    var b=bytes()
    b.add(address | 0x80)
    b.add(0)
    return self.bus.transfer(b)[1]
  end
  def read_status(address)
    var b=bytes()
    b.add(address | 0xC0)
    b.add(0)
    return self.bus.transfer(b)[1]
  end
  def stable_status(address)
    var previous=self.read_status(address)
    var minimum=previous&127
    if previous&128 return previous end
    for i:0..5
      var current=self.read_status(address)
      if current&128 return current end
      if current==previous return current end
      if (current&127)<minimum minimum=current&127 end
      previous=current
    end
    # RXBYTES can increase while bytes arrive. An underestimate is safe:
    # leave data in FIFO and inspect it again rather than flushing a valid frame.
    return minimum
  end
  def write_reg(address,value)
    var b=bytes()
    b.add(address)
    b.add(value)
    self.bus.transfer(b)
  end
  def write_burst(address,data)
    var b=bytes()
    b.add(address | 0x40)
    b += data
    self.bus.transfer(b)
  end
  def read_burst(address,length)
    var b=bytes()
    b.resize(length+1)
    b[0]=address | 0xC0
    var r=self.bus.transfer(b)
    return r[1..length]
  end
  def wait_idle(ms)
    var until=tasmota.millis(ms)
    while !tasmota.time_reached(until)
      if (self.read_status(0x35)&31)==1 return end
    end
    raise 'timeout_error','CC1101 did not enter IDLE'
  end
  def idle()
    self.strobe(0x36)
    self.wait_idle(15)
  end
  def configure(registers,pa)
    if !isinstance(registers,bytes) || size(registers)!=47 raise 'value_error','profile must contain 47 bytes' end
    if (registers[0x08]&0x33)!=1 || (registers[0x07]&4)!=0
      raise 'value_error','expected variable-length FIFO packets without appended status'
    end
    if (registers[0x02]&0x7F)!=6 || registers[0x06]<1 || registers[0x06]>60
      raise 'value_error','expected active-high GDO0 sync/end and PKTLEN 1..60'
    end
    self.configured=false
    self.idle()
    self.write_burst(0,registers)
    self.write_reg(0x3E,pa)
    for address:0..46
      if self.read_reg(address)!=registers[address]
        raise 'io_error','CC1101 profile mismatch at '+str(address)
      end
    end
    self.strobe(0x33)
    self.wait_idle(20)
    self.strobe(0x3A)
    self.rx_length=nil
    self.strobe(0x3B)
    self.strobe(0x34)
    self.packet_limit=registers[0x06]
    self.configured=true
  end
  def recover()
    self.idle()
    self.strobe(0x3A)
    self.rx_length=nil
    self.strobe(0x3B)
    self.strobe(0x34)
  end
  def send(payload)
    import gpio
    if !self.configured || size(payload)<1 || size(payload)>self.packet_limit
      raise 'value_error','radio not configured or invalid packet length'
    end
    self.idle()
    self.strobe(0x33)
    self.wait_idle(20)
    self.strobe(0x3A)
    self.rx_length=nil
    self.strobe(0x3B)
    var frame=bytes()
    frame.add(size(payload))
    frame+=payload
    self.write_burst(0x3F,frame)
    var edge=gpio.counter_read(self.counter)
    var started=false
    var done=false
    var until=tasmota.millis(100)
    self.strobe(0x35)
    # Tight, bounded TX turnaround; do not wait a 50 ms scheduler tick.
    while !tasmota.time_reached(until)
      if gpio.digital_read(self.gdo)==1 started=true end
      var current=gpio.counter_read(self.counter)
      if current!=nil && current!=edge
        done=true
        break
      end
      if started && gpio.digital_read(self.gdo)==0
        done=true
        break
      end
    end
    if !done || (self.read_status(0x3A)&0x80)!=0
      self.stats['errors']+=1
      self.recover()
      raise 'timeout_error','CC1101 TX did not complete'
    end
    self.strobe(0x34)
    self.stats['tx']+=1
  end
  def receive()
    import gpio
    if !self.configured raise 'io_error','radio not configured' end
    # A completed packet is retained in FIFO even after GDO0 goes low.
    # Also inspect FIFO as a fallback; an IRQ count is not packet storage.
    var available=self.stable_status(0x3B)
    if available&0x80
      self.stats['overflow']+=1
      self.recover()
      raise 'io_error','CC1101 RX overflow'
    end
    if available==0
      if self.rx_length!=nil && tasmota.time_reached(self.rx_deadline)
        self.stats['errors']+=1
        self.recover()
        raise 'timeout_error','incomplete CC1101 FIFO packet'
      end
      return nil
    end
    if gpio.digital_read(self.gdo)!=0 return nil end
    if self.rx_length==nil
      self.rx_length=self.bus.transfer(bytes('BF00'))[1]
      self.rx_deadline=tasmota.millis(100)
      available-=1
      if self.rx_length<1 || self.rx_length>self.packet_limit
        self.stats['errors']+=1
        var bad=self.rx_length
        self.recover()
        raise 'io_error','invalid CC1101 packet length '+str(bad)
      end
    end
    # Preserve the consumed length if a status snapshot preceded packet completion.
    if available<self.rx_length
      if tasmota.time_reached(self.rx_deadline)
        self.stats['errors']+=1
        self.recover()
        raise 'timeout_error','incomplete CC1101 FIFO packet'
      end
      return nil
    end
    var payload=self.read_burst(0x3F,self.rx_length)
    self.rx_length=nil
    # Re-arm if an exceptional packet path left the receiver in IDLE.
    if (self.read_status(0x35)&31)==1
      self.strobe(0x34)
      self.stats['rearm']+=1
    end
    self.stats['rx']+=1
    return payload
  end
end
return CC1101
