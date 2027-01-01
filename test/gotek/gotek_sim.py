"""Runs the real FlashFloppy main firmware (STM32F105) in a CPU emulator, with
iGotek's virtual stick in its USB port. Hardware is absent: the display, timers
and the floppy interface do nothing, and time passes as the firmware asks for it."""
import struct
from elftools.elf.elffile import ELFFile
from unicorn import *
from unicorn.arm_const import *

FLASH, MAIN, RAM = 0x08000000, 0x08008000, 0x20000000
SKIP = '''link_init get_reset_cause time_init console_init board_init console_crash_on_input display_init
    speaker_init usbh_msc_init usbh_msc_buffer_set usbh_msc_process board_get_rotary
    set_rotary_exti timer_init timer_set timer_cancel floppy_ribbon_is_reversed fpec_init
    speaker_notify_insert speaker_notify_eject speaker_pulse lcd_write lcd_sync lcd_clear lcd_on
    lcd_backlight led_7seg_write_string led_7seg_write_decimal led_7seg_display_setting
    led_7seg_update_track canary_init canary_check maybe_show_version check_buttons
    usb_disk_initialize usb_disk_status usb_disk_ioctl'''.split()


class Gotek:
    def __init__(self, build, stick, stop_on_error=True, ram_kb=64):
        """With 32 KB it is an AT32F415, which many newer Goteks have"""
        elf = ELFFile(open(build + '/target.elf', 'rb'))
        self.sym = {}
        for s in elf.get_section_by_name('.symtab').iter_symbols():
            fn = s['st_info']['type'] == 'STT_FUNC'
            if s.name:
                self.sym.setdefault(s.name.split('.')[0], s['st_value'] & ~1 if fn else s['st_value'])
        self.image = bytearray(open(stick, 'rb').read())
        self.ticks = 9e6 if ram_kb == 64 else 18e6         # per second
        self.time, self.writes, self.reads, self.on_write = 0.0, [], 0, None
        self.log, self.end = [], None
        u = self.u = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
        u.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M3)
        u.mem_map(FLASH, 0x20000)
        u.mem_write(FLASH, b'\xff' * 0x20000)
        code = open(build + '/target.bin', 'rb').read()
        u.mem_write(MAIN, code)
        u.mem_map(RAM, ram_kb * 1024)
        for a, n in ((0x40000000, 0x40000), (0x42000000, 0x2000000), (0x50000000, 0x40000), (0xe0000000, 0x100000)):
            u.mem_map(a, n)
        u.mmio_map(0x22000000, 0x200000, self._bit_read, None, self._bit_write, None)
        u.mem_write(0xe000ed00, struct.pack('<I', 0x412fc231 if ram_kb == 64 else 0x410fc241))
        for name in SKIP:
            self.hook(name, lambda: 0)
        self.hook('stm32_init', lambda: self._other_chip(ram_kb) if ram_kb != 64 else 0)
        self.hook('time_now', self._time_now)
        self.hook('delay_ms', lambda: self._delay(1e-3))
        self.hook('delay_us', lambda: self._delay(1e-6))
        self.hook('delay_ticks', lambda: self._delay(1 / self.ticks))
        self.hook('usbh_msc_connected', lambda: 1)
        self.hook('usbh_msc_inserted', lambda: 1)
        self.hook('usbh_msc_readonly', lambda: 0)
        self.hook('volume_connected', lambda: 1)
        self.on_read = self._read
        self.hook('usb_disk_read', lambda: self.on_read())
        self.hook('usb_disk_write', self._write)
        self.hook('fpec_page_erase', self._erase)
        self.hook('fpec_write', self._program)
        self.restarts = 0
        self.hook('system_reset', lambda: self.stop('restart'))
        self.disk_fails = False
        if stop_on_error: self.hook('handle_errors', lambda: self.stop('error %d' % self.arg(0)) if self.arg(0) else 0)
        if 'cancel_call' in self.sym:
            u.hook_add(UC_HOOK_CODE, self._cancel, None, self.sym['cancel_call'], self.sym['cancel_call'])
        u.hook_add(UC_HOOK_MEM_INVALID, self._bad_memory)
        self.start = struct.unpack('<II', code[:8])

    def arg(self, n): return self.u.reg_read(UC_ARM_REG_R0 + n)
    def ram(self, name, n, at=0): return bytes(self.u.mem_read(self.sym[name] + at, n))
    def poke(self, name, data, at=0): self.u.mem_write(self.sym[name] + at, data)

    def hook(self, name, action):
        """Replaces a function. Those that the compiler merged away are ignored."""
        def call(u, *_):
            r = action()
            if self.end is None:
                if r is not None: u.reg_write(UC_ARM_REG_R0, r)
                u.reg_write(UC_ARM_REG_PC, u.reg_read(UC_ARM_REG_LR) | 1)
        if name in self.sym:
            self.u.hook_add(UC_HOOK_CODE, call, None, self.sym[name], self.sym[name])

    def _other_chip(self, ram_kb):
        for name, value in (('ram_kb', ram_kb), ('is_artery_mcu', 1), ('sysclk_mhz', 144), ('apb1_mhz', 72)):
            self.poke(name, struct.pack('<I' if name != 'is_artery_mcu' else '<B', value))

    def stop(self, why):
        self.end = why
        self.u.emu_stop()

    # Each bit of RAM also has a word of its own
    def _bit_read(self, u, offset, *_):
        return u.mem_read(RAM + (offset >> 5), 1)[0] >> (offset >> 2 & 7) & 1

    def _bit_write(self, u, offset, size, value, *_):
        at, bit = RAM + (offset >> 5), 1 << (offset >> 2 & 7)
        old = u.mem_read(at, 1)[0]
        u.mem_write(at, bytes([old | bit if value & 1 else old & ~bit]))

    def _bad_memory(self, u, access, address, *_):
        self.stop('bad access to %#x from %#x' % (address, u.reg_read(UC_ARM_REG_PC)))
        return False

    def _time_now(self):
        self.time += 1e-4
        return int(self.time * self.ticks) & 0xffffffff

    def _delay(self, unit): self.time += self.arg(0) * unit

    def _read(self):
        at, n = self.arg(2) * 512, self.arg(3) * 512
        self.reads += 1
        self.time += .001
        if self.disk_fails: return 1
        self.u.mem_write(self.arg(1), bytes(self.image[at:at + n]))
        return 0

    def _write(self):
        sector, n = self.arg(2), self.arg(3) * 512
        self.time += .002
        data = bytes(self.u.mem_read(self.arg(1), n))
        self.image[sector * 512:sector * 512 + n] = data
        self.writes.append((self.time, sector, data))
        if self.on_write: self.on_write(self, sector, data)
        return 0

    def _erase(self): self.u.mem_write(self.arg(0) & ~2047, b'\xff' * 2048)
    def _program(self): self.u.mem_write(self.arg(2), bytes(self.u.mem_read(self.arg(0), self.arg(1))))

    def _cancel(self, u, *_):
        c = self.arg(0)
        sp, = struct.unpack('<I', u.mem_read(c, 4))
        u.mem_write(c, bytes(4))
        u.reg_write(UC_ARM_REG_SP, sp)
        u.reg_write(UC_ARM_REG_R0, 0xffffffff)
        u.reg_write(UC_ARM_REG_PC, self.sym['do_cancel'] | 1)

    def run(self, seconds=20):
        """Runs until something calls stop(). The firmware may restart itself."""
        sp, pc = self.start
        while self.end is None:
            self.u.reg_write(UC_ARM_REG_SP, sp)
            try:
                self.u.emu_start(pc | 1, 0, timeout=int(seconds * 1e6))
            except UcError as e:
                self.end = self.end or str(e)
            if self.end != 'restart' or self.restarts == 5: break
            self.restarts += 1
            self.end = None
        return self.end or 'still running at %#x' % self.u.reg_read(UC_ARM_REG_PC)
