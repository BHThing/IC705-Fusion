#!/usr/bin/env python3
"""Exercise the actual GPIO software I2C driver in the card's ARM APP.BIN.

The slave decodes the edges on the RZ port, not calls to i2c_read/write.
This checks addresses, repeated starts, endianness, ACK/NACK, power loss
and the actual LED pin. It cannot test analog levels or battery behavior.
"""
import argparse
from pathlib import Path
import struct
from elftools.elf.elffile import ELFFile
from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_WRITE, arm_const as a
import test_target_language as target

PSR1, PM1, PPR1, PIBC1 = 0xfcfe3104, 0xfcfe3304, 0xfcfe3204, 0xfcfe7004
LED, SOCKET, SOCKET_EN = 0xfcfe3128, 0xfcfe320c, 0xfcfe700c
SCL, SDA = 4, 8
R = [getattr(a, "UC_ARM_REG_R"+str(i)) for i in range(16)]


class Wire:
    def __init__(self):
        self.img = im = target.Image("APP")
        self.cpu = cpu = im.cpu
        cpu.mem_map(0xfcfe0000, 0x20000)
        self.ticks = 0xfffffff0
        # The release driver uses a private PMU counter for each bit
        # delay. Feed time only, no hooks on transactions or return codes.
        with (target.ROOT / 'firmware/src/build/app/APP.elf').open('rb') as f:
            table = ELFFile(f).get_section_by_name('.symtab')
            s, = table.get_symbol_by_name("i2c_read")
            end = s['st_value'] + s['st_size']
            start = im.addr['i2c_write'] - 2048
        timers = []
        for pc in range(start, end, 4):
            instr, = im.integers(pc)
            if instr & 0xffff0fff == 0xee190f1d:
                timers.append(pc)
                rd = R[(instr >> 12) & 15]
                cpu.hook_add(UC_HOOK_CODE, self.clock, rd, begin=pc, end=pc)
        assert len(timers) >= 8
        for pin in (PM1, PSR1, LED):
            cpu.hook_add(UC_HOOK_MEM_WRITE, self.write, begin=pin, end=pin)
        self.state = target.MEM + 0x4000
        self.total = self.crises = 0
        self.reset()

    def clock(self, cpu, pc, n, rd):
        self.ticks = (self.ticks + 32) & 0xffffffff
        cpu.reg_write(rd, self.ticks)
        cpu.reg_write(a.UC_ARM_REG_PC, pc+4)

    def put(self, addr, value):
        self.img.put(addr, struct.pack("<H", value))

    def reset(self, *, low=False):
        self.img.put(self.img.addr['i2c_riic1']+4, bytes(8))
        self.led = self.active = self.nack = self.drive = False
        # Simulate both a released bus and preemption with clock held low.
        self.low = low
        self.mode = 0xffff & (~SCL if low else 0xffff)
        self.put(PM1, self.mode)
        self.put(PPR1, self.mode & (SCL|SDA))
        self.put(PIBC1, 0)
        self.put(SOCKET_EN, 512)
        self.put(SOCKET, 512)
        self.reg = {0x2e:0x8840, 0:0x060f, 2:192, 4:8384, 14:0x0a00,
                    0x20:0, 0x26:0, 0x28:1, 0x2c:73, 0x3a:0x20ff}
        self.adc = {0x26:0, 0x28:1, 0x2c:73}
        self.log = []
        self.idle_clocks = self.subaddress = self.acks = 0
        self.fail_ack = None
        self.busy_adc = False

    def latch(self, key, value):
        # The only writable addresses admitted in this mode.
        assert key in (0x00, 0x02, 0x04, 0x0e, 0x3a), hex(key)
        self.log.append(('write',key,value))
        if key == 0:
            assert value in (0x260f, 0x260e)
            if not value & 1:
                assert self.reg[2] == 64 and self.reg[4] == 8128
                assert self.reg[14] == 0x0a00 and self.reg[0x20] == 0x8000
        if key == 2:
            assert value in (0, 64) and self.reg[0] & 0x6000 == 0x2000
        if key == 4:
            assert value == 8128 and self.reg[0] & 1
        if key == 14:
            assert value == 0x0a00 and self.reg[0] & 1
        if key == 0x3a:
            assert value == 0x60ff
            if not self.busy_adc:
                self.reg.update(self.adc)
                value = 0x20ff
        self.reg[key] = value

    def start(self):
        # One partially clocked bit can precede a repeated START.
        if self.active:
            assert len(self.tx) == 2 and self.tx[0] == 0xd6
            self.subaddress = self.tx[1]
        self.repeated = self.active
        self.active = True
        self.tx = []
        self.nack = False
        self.rx = 0
        self.word = self.bit = 0

    def rising(self, high):
        if not self.active:
            self.idle_clocks += 1
            return high
        if self.nack:
            return high
        reading = self.tx and self.tx[0] == 0xd7
        if self.bit < 8:
            if reading and self.rx < 2:
                assert high, "the receiver must release SDA"
                high = (self.reg[self.subaddress] >> (self.rx*8+7-self.bit)) & 1
            self.word = (self.word<<1) | high
            self.bit += 1
            return high
        # Ninth clock. Master accepts first data byte and NACKs the last.
        self.bit = 0
        byte, self.word = self.word, 0
        if reading:
            assert self.rx < 2 and high == self.rx
            assert byte == (self.reg[self.subaddress] >> (8*self.rx)) & 255
            self.rx += 1
            if self.rx == 2:
                self.log.append(('read',self.subaddress,self.reg[self.subaddress]))
            return high
        assert high
        self.acks += 1
        if self.acks == self.fail_ack:
            self.nack = True
            self.crises += 1
            return 1
        if not self.tx:
            assert byte == (0xd7 if self.repeated else 0xd6), byte
        self.tx.append(byte)
        if len(self.tx) == 4:
            self.latch(self.tx[1], self.tx[2] | self.tx[3]<<8)
        return 0

    def write(self, cpu, kind, addr, size, value, arg):
        if addr == PSR1:
            assert value == 0x000c0000 and size == 4
            self.drive = True
        elif addr == LED:
            assert value in (0x00200000, 0x00200020)
            self.led = bool(value & 32)
            if self.led:
                assert self.reg[0] == 0x260e and self.reg[2] == 64
                assert self.reg[0x20] & 0x8400 == 0x8400
        else:
            assert addr == PM1 and size == 2 and self.drive
            assert (self.mode ^ value) & ~(SCL|SDA) == 0
            before, self.mode = self.mode, value
            high = int(bool(value & SDA))
            if value & SCL and before & SCL and (value ^ before) & SDA:
                if not high:
                    self.start()
                elif self.active:
                    if not self.nack:
                        assert (len(self.tx),self.rx) in ((1,2),(4,0)), self.tx
                        self.total += 1
                    self.active = False
            if value & SCL and not before & SCL:
                high = self.rising(high)
            self.put(PPR1, (value & SCL) | (SDA if high else 0))

    def begin(self):
        result = self.img.call("dc_watch_begin", self.state, 0)
        assert not self.led and not self.active
        # Nine releases and a STOP. If SCL was high the first release
        # makes no rising edge. A bus interrupted with SCL low has ten.
        assert self.idle_clocks == 9 + int(self.low), self.idle_clocks
        assert self.mode & (SCL|SDA) == SCL|SDA
        assert struct.unpack("<H", self.img.get(PIBC1, 2))[0] & 12 == 12
        return result

    def step(self, t):
        result = self.img.call("dc_watch_step", self.state, t, 0)
        assert not self.active
        return result

    def running(self, chip):
        self.reset(low=chip == 0x8a40)
        self.reg[0x2e] = chip
        assert self.begin() == 0
        assert self.log[:2] == [('read',0x2e,chip),('read',0,0x060f)]
        assert self.reg[0] == 0x260f and self.reg[2] == 0
        assert self.step(500) == 0 and not self.led
        self.reg[0x20] = 0x8000
        self.adc.update({0x26:0xa500,0x28:0})
        for ms in (1000,1500,2000):
            assert self.step(ms) == 0 and not self.led and self.reg[2] == 0
        assert self.step(2500) == 0 and not self.led and self.reg[0] == 0x260e
        self.adc[0x28] = 0x100
        self.reg[0x20] = 0x8400
        assert self.step(3000) == 0 and not self.led
        assert self.step(3500) == 0 and self.led

    def trial(self, chip):
        self.running(chip)
        self.reg[0x20] = 0
        assert self.step(4000) != 0 and not self.led
        assert self.reg[0] == 0x260f and self.reg[2] == 0
        assert self.log[-2:] == [('write',2,0),('read',2,0)]
        print(hex(chip), len(self.log), "complete bus transactions, LED and unplug confirmed")

    def faults(self):
        self.reset()
        self.reg[0x2e] = 0x8740
        assert self.begin() != 0 and len(self.log) == 1
        for n in range(1,25):
            self.reset()
            self.fail_ack = n
            assert self.begin() != 0, (n,self.acks,self.log)
            assert not self.led and self.reg[0] & 1
            if n>6:
                assert self.reg[2] == 0
        # Inject each possible NACK into an active monitoring pass,
        # including the watchdog refresh and the next ADC trigger.
        self.running(0x8840)
        before = self.acks
        assert self.step(4000) == 0 and self.led
        span = self.acks - before
        assert span == 38
        for n in range(1,span+1):
            self.running(0x8840)
            self.fail_ack = self.acks + n
            assert self.step(4000) != 0, n
            assert not self.led and self.reg[2] == 0 and self.reg[0] & 1
        self.reset()
        self.busy_adc = True
        assert self.begin() == 0 and self.step(500) != 0
        assert not self.led and self.reg[2] == 0 and self.reg[0] & 1


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sd",type=Path,required=True)
    target.SD = parser.parse_args().sd.resolve()
    if not __debug__:
        raise SystemExit("Use Python assertions")
    line = Wire()
    for chip in (0x8840, 0x8a40):
        line.trial(chip)
    line.faults()
    assert line.crises == 24 + 38
    print("PASS", line.total, "successful I2C messages and", line.crises, "NACK injections")

if __name__ == "__main__":
    main()
