"""Cycle model of the WonderSwan's V30MZ for wsrun.py (WSRUN_HW=1).

Two clocks: the bus unit (biu_t) and the execution unit (eu_t), with a
prefetch queue of 8 bytes. Code and data share one 16-bit bus: a word of
code is fetched in 1 cycle (an odd address: 1 byte), a data access takes
1 bus cycle (8 bits per cycle through the RAM window at 1000h, plus its
wait with port 60h bit 1), a read-modify-write 2. A taken jump empties the
queue. Execution cycles: Mednafen's table, with a taken jump's first fetch
left to the bus unit.

Checked against BUSTEST 3 on a WonderSwan Color with nileswan (port A0h
87h, port 60h 00h and 0Ah): every case within 2%, but code run from the
RAM window (not used by the plugins).
"""
SEG_PREFIX = {0x26: "ES", 0x2E: "CS", 0x36: "SS", 0x3E: "DS"}

def _modrm(code, idx):
    m = code[idx]
    mod, reg, rm = m >> 6, (m >> 3) & 7, m & 7
    if mod == 3:
        return 1, False, False, reg
    uses_bp = (rm in (2, 3)) or (rm == 6 and mod != 0)
    if mod == 0:
        return (3 if rm == 6 else 1), True, uses_bp, reg
    return (2 if mod == 1 else 3), True, uses_bp, reg

def decode_v30mz(code, cx=1, first=True):
    """Return (ilen, eu, taken_eu, dops, branch, is_io, io_port)."""
    i, seg_ovr, rep, n = 0, None, 0, len(code)
    while i < n:
        b = code[i]
        if b in SEG_PREFIX:
            seg_ovr = SEG_PREFIX[b]; i += 1
        elif b in (0xF2, 0xF3):
            rep = b; i += 1
        elif b == 0xF0:
            i += 1
        else:
            break
    op = code[i]; i += 1
    dops, eu, taken_eu, branch, is_io, io_port = [], 1, 0, "none", False, None

    def mseg(bp):
        return seg_ovr if seg_ovr else ("SS" if bp else "DS")

    if (op & 0xC4) == 0x00 and (op & 0x07) < 6:          # ALU 00-3B
        sz = 2 if (op & 1) else 1
        if (op & 0x07) < 4:
            ml, mem, bp, _ = _modrm(code, i); i += ml
            if mem:
                if (op & 2) == 0 and (op & 0x38) != 0x38:
                    dops.append(("RMW", sz, mseg(bp))); eu = 3
                else:
                    dops.append(("R", sz, mseg(bp)))
        else:
            i += sz
    elif op in (0x06, 0x0E, 0x16, 0x1E):                 # PUSH sreg
        dops.append(("W", 2, "SS")); eu = 2
    elif op in (0x07, 0x17, 0x1F):                       # POP sreg
        dops.append(("R", 2, "SS")); eu = 3
    elif op in (0x27, 0x2F, 0x37, 0x3F):                 # DAA/DAS/AAA/AAS
        eu = 10 if op in (0x27, 0x2F) else 9
    elif 0x40 <= op <= 0x4F:                             # INC/DEC r16
        eu = 1
    elif 0x50 <= op <= 0x57:                             # PUSH r16
        dops.append(("W", 2, "SS"))
    elif 0x58 <= op <= 0x5F:                             # POP r16
        dops.append(("R", 2, "SS"))
    elif op == 0x60:                                     # PUSHA
        dops.extend([("W", 2, "SS")] * 8); eu = 9
    elif op == 0x61:                                     # POPA
        dops.extend([("R", 2, "SS")] * 8); eu = 8
    elif op in (0x68, 0x6A):                             # PUSH imm
        i += 2 if op == 0x68 else 1; dops.append(("W", 2, "SS"))
    elif op in (0x69, 0x6B):                             # IMUL r,r/m,imm
        ml, mem, bp, _ = _modrm(code, i); i += ml + (2 if op == 0x69 else 1)
        if mem: dops.append(("R", 2, mseg(bp)))
        eu = 4
    elif 0x70 <= op <= 0x7F:                             # Jcc short
        i += 1; branch = "cond"; taken_eu = 2
    elif 0x80 <= op <= 0x83:                             # Grp1 r/m, imm
        sz = 2 if (op & 1) else 1
        ml, mem, bp, reg = _modrm(code, i); i += ml + (2 if op == 0x81 else 1)
        if mem:
            if reg == 7: dops.append(("R", sz, mseg(bp)))
            else: dops.append(("RMW", sz, mseg(bp))); eu = 3
    elif op in (0x84, 0x85):                             # TEST r/m, r
        ml, mem, bp, _ = _modrm(code, i); i += ml
        if mem: dops.append(("R", 2 if (op & 1) else 1, mseg(bp)))
    elif op in (0x86, 0x87):                             # XCHG r, r/m
        ml, mem, bp, _ = _modrm(code, i); i += ml
        if mem: dops.append(("RMW", 2 if (op & 1) else 1, mseg(bp))); eu = 5
        else: eu = 3
    elif 0x88 <= op <= 0x8B:                             # MOV r/m, r / r, r/m
        ml, mem, bp, _ = _modrm(code, i); i += ml
        if mem: dops.append(("W" if (op & 2) == 0 else "R", 2 if (op & 1) else 1, mseg(bp)))
    elif op in (0x8C, 0x8D, 0x8E, 0x8F):                 # MOV sreg / LEA / POP m
        ml, mem, bp, _ = _modrm(code, i); i += ml
        if op == 0x8C:
            if mem: dops.append(("W", 2, mseg(bp)))
            eu = 2
        elif op == 0x8E:
            if mem: dops.append(("R", 2, mseg(bp)))
            eu = 2
        elif op == 0x8F:
            dops.append(("R", 2, "SS"))
            if mem: dops.append(("W", 2, mseg(bp)))
            eu = 3
    elif 0x90 <= op <= 0x97:                             # NOP / XCHG AX, r16
        eu = 1 if op == 0x90 else 3
    elif op in (0x98, 0x99):                             # CBW / CWD
        eu = 1
    elif op == 0x9A:                                     # CALL far
        i += 4; dops.extend([("W", 2, "SS")] * 2); eu = 9; branch = "always"
    elif op == 0x9C:
        dops.append(("W", 2, "SS")); eu = 2
    elif op == 0x9D:
        dops.append(("R", 2, "SS")); eu = 3
    elif op in (0x9E, 0x9F):                             # SAHF / LAHF
        eu = 4 if op == 0x9E else 2
    elif 0xA0 <= op <= 0xA3:                             # MOV AL/AX, [moffs]
        i += 2; dops.append(("R" if op < 0xA2 else "W", 2 if (op & 1) else 1, seg_ovr or "DS"))
    elif op in (0xA4, 0xA5, 0xA6, 0xA7, 0xAA, 0xAB, 0xAC, 0xAD, 0xAE, 0xAF):
        sz = 2 if (op & 1) else 1
        s = seg_ovr or "DS"
        if rep and not first:
            i = 0                                        # REP re-execution does not re-fetch
        if rep and cx == 0 and first:
            eu = 5
        elif op in (0xA4, 0xA5):
            dops.extend([("R", sz, s), ("W", sz, "ES")])
            eu = (9 if first else 4) if rep else 5
        elif op in (0xAA, 0xAB):
            dops.append(("W", sz, "ES")); eu = (8 if first else 3) if rep else 3
        elif op in (0xAC, 0xAD):
            dops.append(("R", sz, s)); eu = (8 if first else 3) if rep else 3
        elif op in (0xA6, 0xA7):
            dops.extend([("R", sz, s), ("R", sz, "ES")])
            eu = (11 if first else 6) if rep else 6
        else:
            dops.append(("R", sz, "ES")); eu = (9 if first else 4) if rep else 4
    elif op in (0xA8, 0xA9):                             # TEST AL/AX, imm
        i += 2 if (op & 1) else 1
    elif 0xB0 <= op <= 0xBF:                             # MOV r, imm
        i += 2 if op >= 0xB8 else 1
    elif op in (0xC0, 0xC1):                             # shift/rot r/m, imm8
        ml, mem, bp, _ = _modrm(code, i); i += ml + 1
        if mem: dops.append(("RMW", 2 if (op & 1) else 1, mseg(bp))); eu = 5
        else: eu = 3
    elif op in (0xC2, 0xC3):                             # RET near
        if op == 0xC2: i += 2
        dops.append(("R", 2, "SS")); eu = 5; branch = "always"
    elif op in (0xC4, 0xC5):                             # LES / LDS
        ml, mem, bp, _ = _modrm(code, i); i += ml
        dops.extend([("R", 2, mseg(bp))] * 2); eu = 6
    elif op in (0xC6, 0xC7):                             # MOV r/m, imm
        sz = 2 if (op & 1) else 1
        ml, mem, bp, _ = _modrm(code, i); i += ml + sz
        if mem: dops.append(("W", sz, mseg(bp)))
    elif op in (0xCA, 0xCB):                             # RETF
        if op == 0xCA: i += 2
        dops.extend([("R", 2, "SS")] * 2); eu = 8; branch = "always"
    elif 0xD0 <= op <= 0xD3:                             # shift/rot by 1 / CL
        ml, mem, bp, _ = _modrm(code, i); i += ml
        if mem:
            dops.append(("RMW", 2 if (op & 1) else 1, mseg(bp)))
            eu = 3 if op < 0xD2 else 5
        else:
            eu = 1 if op < 0xD2 else 3
    elif op == 0xD7:                                     # XLAT
        dops.append(("R", 1, seg_ovr or "DS")); eu = 5
    elif 0xE0 <= op <= 0xE3:                             # LOOPcc / JCXZ
        i += 1; eu = 2 if op == 0xE3 else 3; branch = "cond"; taken_eu = 2
    elif 0xE4 <= op <= 0xE7:                             # IN / OUT imm8
        io_port = code[i]; i += 1; is_io = True; eu = 7
    elif op == 0xE8:                                     # CALL near
        i += 2; dops.append(("W", 2, "SS")); eu = 4; branch = "always"
    elif op == 0xE9:                                     # JMP near
        i += 2; eu = 4; branch = "always"
    elif op == 0xEA:                                     # JMP far
        i += 4; eu = 9; branch = "always"
    elif op == 0xEB:                                     # JMP short
        i += 1; eu = 3; branch = "always"
    elif 0xEC <= op <= 0xEF:                             # IN / OUT DX
        is_io = True; eu = 7
    elif op in (0xF5, 0xF8, 0xF9, 0xFA, 0xFB, 0xFC, 0xFD):
        eu = 4
    elif op in (0xF6, 0xF7):                             # Grp3
        sz = 2 if (op & 1) else 1
        ml, mem, bp, reg = _modrm(code, i); i += ml + (sz if reg in (0, 1) else 0)
        if mem:
            if reg in (2, 3): dops.append(("RMW", sz, mseg(bp))); eu = 3
            else:
                dops.append(("R", sz, mseg(bp)))
                eu = 1 if reg in (0, 1) else (4 if reg in (4, 5) else 16)
        else:
            eu = 1 if reg <= 3 else (3 if reg in (4, 5) else 15)
    elif op in (0xFE, 0xFF):                             # Grp4/5
        sz = 2 if (op & 1) else 1
        ml, mem, bp, reg = _modrm(code, i); i += ml
        s = mseg(bp) if mem else None
        if reg in (0, 1):
            if mem: dops.append(("RMW", sz, s)); eu = 3
        elif reg == 2:
            if mem: dops.append(("R", 2, s))
            dops.append(("W", 2, "SS")); eu = 5; branch = "always"
        elif reg == 3:
            dops.extend([("R", 2, s)] * 2 + [("W", 2, "SS")] * 2); eu = 10; branch = "always"
        elif reg == 4:
            if mem: dops.append(("R", 2, s))
            eu = 4; branch = "always"
        elif reg == 5:
            dops.extend([("R", 2, s)] * 2); eu = 10; branch = "always"
        elif reg == 6:
            if mem: dops.append(("R", 2, s))
            dops.append(("W", 2, "SS")); eu = 1
    return i, eu, taken_eu, dops, branch, is_io, io_port


class V30MZTimer:
    """Stateful drop-in cycle model for wsrun.py (default: A0h=87h, 60h=00h)."""
    def __init__(self, rom_16bit=True, rom_wait=0, sram_wait=0, io_wait=0, q_size=8):
        self.rom_16bit = rom_16bit
        self.rom_wait = rom_wait
        self.sram_wait = sram_wait
        self.io_wait = io_wait
        self.q_size = q_size
        self.reset()

    def reset(self):
        self.biu_t = self.eu_t = self.q = self.fetch_ip = 0
        self.expected_addr = None
        self.pending_taken_eu = 0
        self.last_addr = None
        self.dec = {}

    def set_ports(self, port_a0=None, port_60=None):
        if port_a0 is not None:
            self.rom_16bit = bool(port_a0 & 0x04)
            self.rom_wait = 1 if (port_a0 & 0x08) else 0
        if port_60 is not None:
            self.sram_wait = 1 if (port_60 & 0x02) else 0
            self.io_wait = 1 if (port_60 & 0x08) else 0

    def _bus(self, seg):
        top = (seg >> 12) & 0xF
        if top == 0: return 2, 0
        if top == 1: return 1, self.sram_wait
        return (2 if self.rom_16bit else 1), self.rom_wait

    def _fetch_one(self, cw, cwait):
        got = (1 if (self.fetch_ip & 1) else 2) if cw == 2 else 1
        self.biu_t += 1 + cwait
        self.q += got
        self.fetch_ip = (self.fetch_ip + got) & 0xFFFF

    def _fill_until(self, t, cw, cwait):
        thresh = self.q_size - cw
        while self.biu_t < t and self.q <= thresh:
            self._fetch_one(cw, cwait)

    def _data_cycles(self, sz, seg, odd):
        dw, dwait = self._bus(seg)
        n = sz if dw == 1 else (2 if (sz == 2 and odd) else 1)
        return n * (1 + dwait)

    def cost_m(self, code, cx=1, first=True, addr=None, cs=0x4000,
               ds=0x0000, es=0x0000, ss=0x0000, data_odd=False):
        rep_more = addr is not None and addr == self.last_addr and not first
        self.last_addr = addr
        if rep_more:
            # (another turn of a REP: nothing fetched, the queue goes on)
            ip = self.fetch_ip
        elif addr is not None:
            ip = (addr - (cs << 4)) & 0xFFFF
            if self.expected_addr is None or addr != self.expected_addr:
                self.eu_t += self.pending_taken_eu
                if self.biu_t > self.eu_t: self.eu_t = self.biu_t
                else: self.biu_t = self.eu_t
                self.q = 0
                self.fetch_ip = ip
        else:
            ip = self.fetch_ip

        self.pending_taken_eu = 0
        t_before = self.eu_t
        cw, cwait = self._bus(cs)
        key = (code, first, cx == 0)
        d = self.dec.get(key)
        if d is None:
            d = self.dec[key] = decode_v30mz(code, cx, first)
        ilen, eu_c, taken_eu, dops, branch, is_io, io_port = d

        self._fill_until(self.eu_t, cw, cwait)
        while self.q < ilen:
            if self.biu_t < self.eu_t: self.biu_t = self.eu_t
            self._fetch_one(cw, cwait)
        self.q -= ilen
        if self.biu_t > self.eu_t:
            self.eu_t = self.biu_t

        segs = {"DS": ds, "ES": es, "SS": ss, "CS": cs}
        if is_io:
            iw = self.io_wait if (io_port is None or io_port >= 0xC0) else 0
            self._fill_until(self.eu_t, cw, cwait)
            if self.biu_t < self.eu_t: self.biu_t = self.eu_t
            self.biu_t += 1 + iw
            self.eu_t = max(self.eu_t + eu_c + iw, self.biu_t)
        elif dops:
            self._fill_until(self.eu_t, cw, cwait)
            if self.biu_t < self.eu_t: self.biu_t = self.eu_t
            for kind, sz, srole in dops:
                odd = data_odd if (sz == 2 and srole != "SS") else False
                dc = self._data_cycles(sz, segs[srole], odd)
                self.biu_t += (dc + dc) if kind == "RMW" else dc
            self.eu_t = max(self.eu_t + eu_c, self.biu_t)
        else:
            self.eu_t += eu_c

        if branch == "always":
            self.expected_addr = None
            extra = 0
        elif branch == "cond":
            self.expected_addr = (addr + ilen) if addr is not None else None
            self.pending_taken_eu = taken_eu
            extra = taken_eu
        else:
            self.expected_addr = (addr + len(code)) if addr is not None else None
            extra = 0

        return (self.eu_t - t_before), extra
