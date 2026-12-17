#!/usr/bin/env python3
"""
GB2WSC: a Game Boy game as a .wsc of its own, translated for the WonderSwan
before it runs by the gbswan plugin it carries (SwanShellDX, nileswan).
src/ggswan/GB-AOT.md (milestone 1).

    tools/gb2wsc.py --elf build/gbswan.elf --plugin dist/NILESWAN/PLUG_GB.BIN \
        --rom game.gb --dyn run.dyn [--dyn static.dyn ...] -o game.wsc

The blocks: the .dyn files' (tools/gbdyn's run of the game first, then
tools/gb_scan.py's static walk - "--tiers 2 --max 0" - then played ones),
once each, in their order, written as a "GDYA" list. The plugin's .elf is
run in the simulator (src/ggswan/host/gbrun.py) on the game and translates
the whole list (gb_main.c, dyn_read: drc_aot 2 - no flush, nothing taken
for sure of the cartridge's RAM) into the code's first seven segments; a
state is kept before the game's first instruction, and the PSRAM's banks
of that state and of the translation (the linear area's segments
4000h-D000h, banks 74h-7Dh in the simulator) are taken as it was kept.
In the image (drc_aot 1) nothing in the ROM is translated again: a block
the list did not have is the interpreter's; code the game runs from its
RAM is translated in the eighth segment while there is room. A newer
plugin: run this again with it. The .elf and the .BIN must be of the
same build (the state is the plugin's own memory).

The .wsc (its size a power of two, loaded by the menu's bootstub from
PSRAM bank 0):
    bank 0             the game's ROM (where the plugin's load_rom puts it)
    after it           the banks 74h-7Dh as the simulator left them
                       (the translation's table and code, the state)
    the third last     "GB2WSC1", the state's head (16 bytes), the game's
                       size (4), the sections' count, then each section:
                       its first bank in the image, its linear segment
                       (4-Dh), banks
    the end            PLUG_GB.BIN with its aot_tag set (":on"), its
                       footer made this image's (size, the game's battery
                       RAM as 32 KiB of SRAM, checksum)
gb_main.c (aot_find, aot_copy, state_load_x) starts it.
"""
import argparse, os, re, shutil, struct, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
GBRUN = os.path.join(HERE, '..', 'src', 'ggswan', 'host', 'gbrun.py')
ROM_SIZES = [2, 4, 8, 16, 32, 48, 64, 96, 128, 256, 512, 1024]     # (the footer's codes: 64 KiB banks)
LIN_FIRST, LIN_BANKS = 0x74, 10          # PSRAM banks 74h-7Dh: the linear area's segments 4000h-D000h in the simulator
TAG_OFF, TAG_ON = b'GB2WSC1-TAG:off', b'GB2WSC1-TAG:on\0'

def build_date(data):
    m = re.search(rb'[A-Z][a-z]{2} [ \d]\d \d{4}\d\d:\d\d:\d\d', data)
    return m.group(0) if m else None

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--elf', required=True)
    ap.add_argument('--plugin', required=True)
    ap.add_argument('--rom', required=True)
    ap.add_argument('--dyn', action='append', default=[])
    ap.add_argument('-o', '--out', required=True)
    ap.add_argument('--keep', help='a folder to keep the simulator\'s files in (in a new folder inside it)')
    a = ap.parse_args()

    plugin = open(a.plugin, 'rb').read()
    elf = open(a.elf, 'rb').read()
    if build_date(plugin) is None or build_date(plugin) != build_date(elf):
        sys.exit('the .elf and the .BIN are not of the same build')
    if len(plugin) > 0x20000:
        sys.exit('the plugin is over 128 KiB')
    if plugin.count(TAG_OFF) != 1:
        sys.exit('no aot_tag in the plugin (a plugin before GB2WSC?)')
    plugin = plugin.replace(TAG_OFF, TAG_ON)
    rom = open(a.rom, 'rb').read()

    # the .dyn files' blocks, once each, in their order
    seen, blocks = set(), []
    for d in a.dyn:
        b = open(d, 'rb').read()
        if b[:4] not in (b'GDY1', b'GDYA'):
            sys.exit('%s: not a gbswan .dyn' % d)
        if (len(b) - 4) % 4:
            sys.exit('%s: cut short' % d)
        for i in range(4, len(b) - 3, 4):
            if b[i:i + 4] not in seen:
                seen.add(b[i:i + 4]); blocks.append(b[i:i + 4])

    # (a folder of its own: inside --keep, never the files already there)
    if a.keep:
        os.makedirs(a.keep, exist_ok=True)
        tmp = tempfile.mkdtemp(prefix='gb2wsc-', dir=a.keep)
    else:
        tmp = tempfile.mkdtemp(prefix='gb2wsc')
    dyn = os.path.join(tmp, 'game.dyn')
    # ("GDYA": the builder's list - gb_main.c translates it all, to the
    # code's last segment, nothing taken for sure of the cartridge's RAM)
    open(dyn, 'wb').write(b'GDYA' + b''.join(blocks))
    env = {k: v for k, v in os.environ.items() if not k.startswith('GBRUN_')}
    env.update(GBRUN_GBTIME='1', GBRUN_DYNFILE=dyn, GBRUN_STREQ='0',
               GBRUN_STFILE=os.path.join(tmp, 'game.st0'), GBRUN_PSDUMP=os.path.join(tmp, 'psram.bin'))
    env['GBRUN_SHOTS'] = ''       # (no pictures: the screen may not be set up yet)
    r = subprocess.run([sys.executable, GBRUN, a.elf, a.rom, '1', os.path.join(tmp, 'shot')],
                       env=env, capture_output=True, text=True)
    open(os.path.join(tmp, 'gbrun.txt'), 'w').write(r.stdout + r.stderr)
    if r.returncode or not os.path.exists(env['GBRUN_PSDUMP']):
        sys.exit('the simulator failed: %s' % os.path.join(tmp, 'gbrun.txt'))
    ps = open(env['GBRUN_PSDUMP'], 'rb').read()      # (banks 70h-7Fh)
    if len(ps) != 0x100000:
        sys.exit('the PSRAM dump is cut short')
    lin = ps[(LIN_FIRST - 0x70) << 16:(LIN_FIRST - 0x70 + LIN_BANKS) << 16]
    # (the table, bank 74h: 8192 places of pc, key, off, seg)
    done = sum(1 for i in range(0, 0x10000, 8) if lin[i + 2] | lin[i + 3])
    st = open(env['GBRUN_STFILE'], 'rb').read()
    if st[:4] != b'GBST':
        sys.exit('no state was kept: %s' % os.path.join(tmp, 'gbrun.txt'))
    head = st[:16]

    rom_banks = (len(rom) + 0xFFFF) >> 16
    need = rom_banks + LIN_BANKS + 3
    n = next((x for x in ROM_SIZES if x >= need and not (x & (x - 1))), None)
    if n is None or n > 128:
        sys.exit('the game is too big for an image of 8 MiB')
    img = bytearray(b'\xFF' * (n << 16))
    img[:len(rom)] = rom
    img[rom_banks << 16:(rom_banks + LIN_BANKS) << 16] = lin
    desc = b'GB2WSC1\0' + head + struct.pack('<I', len(rom)) + bytes([1, rom_banks, LIN_FIRST - 0x70, LIN_BANKS])
    img[(n - 3) << 16:((n - 3) << 16) + len(desc)] = desc
    img[len(img) - len(plugin):] = plugin
    # the footer: this image's size, SRAM for a game with a battery
    # (gb.h: the cartridge types with one), the checksum
    batt = rom[0x147] in (0x03, 0x06, 0x09, 0x0D, 0x0F, 0x10, 0x13, 0x1B, 0x1E, 0x22, 0xFF)
    f = len(img) - 16
    img[f + 10] = ROM_SIZES.index(n)
    img[f + 11] = 0x02 if batt else 0x00
    s = sum(img[:-2]) & 0xFFFF
    img[-2:] = struct.pack('<H', s)
    assert len(img) == n << 16
    open(a.out, 'wb').write(img)
    print('%s: %d KiB, the game %d KiB, %d blocks given, %d translated' % (a.out, len(img) >> 10, len(rom) >> 10, len(blocks), done))
    if not a.keep:
        shutil.rmtree(tmp)

if __name__ == '__main__':
    main()
