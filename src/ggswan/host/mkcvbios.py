#!/usr/bin/env python3
"""
cvswan: the built-in ColecoVision BIOS, used when there is no
/NILESWAN/COLECO.ROM on the SD card. The Z80 source is core/cv_bios.asm
(written from scratch from the public documentation of the OS 7'
functions and from what they are seen to do, none of the original's
code); this assembles it with z80asm (GNU z80asm: apt install z80asm),
checks that the entry points and the data that games use directly are
where the documentation puts them, puts the font in, and writes the C
array:

    python3 mkcvbios.py ../core/cv_bios.h      (the C array)
    python3 mkcvbios.py out.bin                (the 8 KiB)

The font: characters 1Dh-7Ch at 158Bh, 8 bytes each (games copy the
digits from 1623h and the letters from 16ABh, the addresses at 006Ch and
006Ah). The letters are the 5x7 dot matrix of mksfipl.py, one blank
column on the left; 1Dh is a copyright sign, 1Eh and 1Fh are blank.
"""
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from mksfipl import FONT_5X7  # noqa: E402

ASM = os.path.join(HERE, '..', 'core', 'cv_bios.asm')

# where the documentation puts them (games call or read some of these
# directly, not through the jump table)
FIXED = {
    'rand_gen': 0x003B, 'declsn': 0x0190, 'decmsn': 0x019B, 'msntolsn': 0x01A6,
    'add816': 0x01B1, 'dummy_area': 0x024C, 'px_to_ptrn_pos': 0x07E8,
    'put_frame': 0x080B, 'get_bkgrnd': 0x0898, 'calc_offset': 0x08C0,
    'asc_table': 0x158B,
}
FONT = 0x158B
FONT_FIRST, FONT_COUNT = 0x1D, 0x60


def glyph(c):
    if c == 0x1D:                                   # a copyright sign
        return bytes([0x3C, 0x42, 0x9D, 0xA1, 0xA1, 0x9D, 0x42, 0x3C])
    if c < 0x20:
        return bytes(8)
    cols = FONT_5X7[(c - 0x20) * 5:(c - 0x20) * 5 + 5]
    if c == 0x5C:                                   # a backslash, not the yen sign
        cols = bytes.fromhex('0204081020')
    return bytes(sum(0x40 >> x for x in range(5) if (cols[x] >> row) & 1) for row in range(8))


def build():
    with tempfile.TemporaryDirectory() as d:
        out, lab = os.path.join(d, 'b.bin'), os.path.join(d, 'b.lbl')
        r = subprocess.run(['z80asm', '-i', ASM, '-o', out, '--label=' + lab], capture_output=True, text=True)
        if r.returncode or r.stderr.strip():
            sys.exit('z80asm: ' + (r.stderr or 'failed'))
        b = bytearray(open(out, 'rb').read())
        labels = {}
        for line in open(lab):
            name, _, val = line.partition(':')
            labels[name.strip()] = int(val.split('$')[1], 16)
    assert len(b) == 0x2000, 'the BIOS is %d bytes, not 8192' % len(b)
    for name, addr in FIXED.items():
        assert labels.get(name) == addr, '%s at %04X, not %04X' % (name, labels.get(name, -1), addr)
    assert b[0x1F61] == 0xC3 and b[0x1FFD] == 0xC3, 'the jump table is not at 1F61h-1FFFh'
    assert b[0x1D43] == 0xBF and b[0x1D47] == 0xBE
    assert b[FONT:FONT + FONT_COUNT * 8] == bytes(FONT_COUNT * 8)
    b[FONT:FONT + FONT_COUNT * 8] = b''.join(glyph(c) for c in range(FONT_FIRST, FONT_FIRST + FONT_COUNT))
    return bytes(b)


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    b = build()
    if sys.argv[1].endswith('.h'):
        with open(sys.argv[1], 'w') as f:
            f.write('// cvswan: the built-in ColecoVision BIOS (host/mkcvbios.py made this\n'
                    '// from core/cv_bios.asm: change it there)\n')
            f.write('static const uint8_t GGFAR cv_bios_builtin[%d] = {\n' % len(b))
            for i in range(0, len(b), 16):
                f.write('    ' + ', '.join('0x%02X' % x for x in b[i:i + 16]) + ',\n')
            f.write('};\n')
    else:
        open(sys.argv[1], 'wb').write(b)


if __name__ == '__main__':
    main()
