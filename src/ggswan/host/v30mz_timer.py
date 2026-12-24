"""Cycle model of the WonderSwan's V30MZ for wsrun.py (WSRUN_HW=1), gbrun.py
(GBRUN_HW=1) and benchmodel.py.

Three stages, a cycle at a time:
  - the bus unit: code and data share one 16-bit bus. A word of code is
    fetched in 1 cycle (to an odd address after a jump: 1 byte) while the
    queue of 8 bytes has room; a data access takes 1 bus cycle (a word at an
    odd address 2; 8 bits a cycle through the RAM window at 1000h, plus its
    wait with port 60h bit 1) and goes before the fetches;
  - the decoder: 2 bytes of an instruction a cycle, and it holds one decoded
    instruction: it starts the next one when the execution unit takes that;
  - the execution unit: Mednafen's table (decode_v30mz), a jump's fetches left
    to the bus unit.

Fitted to ggswan's long bench on a WonderSwan Color with nileswan, 2026-12-24
(/NILESWAN/BENCH.TXT, patch 520: 107 loops; host/benchmodel.py compares):
103 of them within 0.2 cycles a body, the four REP ones within 0.7 in
58-122. What the bench showed, against the model there was (two clocks, a
queue: everything fetched was decoded at once):
  - an instruction of 3 bytes on registers takes 2 cycles in a row of them
    (mov r16, imm16; add r16, imm8; lea r, [bx + d8]): the decoder's 2 bytes
    a cycle. After a slower instruction it takes 1: it was decoded meanwhile;
  - a conditional jump not taken costs 2 fetches: the bus unit stops for 2
    cycles when one is decoded (sub [m], n; jle: 11.4 cycles, not 9.5);
  - a jump taken, conditional or not, executes for 2 cycles, then the fetch
    and the decoding of what it lands on: 4 in all to an even address, 5 for
    a jmp near (its third byte). To an odd address the first fetch brings
    one byte and the decoder waits for two: 1 more;
  - an address with two registers ([bx + si]) takes 2 cycles more;
  - REP MOVS 2 + 7 a turn, REP STOS 2 + 6 a turn (the table: 5 + 4, 5 + 3);
    MOVS, STOS, LODS alone a cycle less than the table; RET 4, RETF 5;
  - after a jump, a first instruction of the "slow" kinds (nop, cbw, lahf,
    sahf, shifts, xchg, mov and push/pop of segment registers, pushf/popf,
    pusha/popa, in/out, the string ones, ret) takes a cycle more.
The bench's second round (patch 522, BENCH-522.TXT: 74 more loops, the first
108 again - 91 with the same lines, 17 a line apart) had 52 of the new ones
within 0.1 cycles of what this model said before seeing them. The others:
  - jumps and calls that are not near and direct: jmp r 3 execute cycles,
    jmp [m] 5, jmp far [m] 9, call r 4, call far 10, call far [m] 11;
  - the slow first instruction is the first of that kind among the first
    two after a jump, not the very first only (mov ax, n; nop - sahf after a
    mov - a nop after what an odd address has);
  - ALU r, [m] executes a cycle more than mov r, [m] (the bus hid it), and
    so does mov es, [m] at a fixed address; lea with two registers 1 more,
    not 2; mov r, sreg 1; imul r, r, n 3; jcxz not taken 3; AAM 16; ENTER
    and LEAVE 11 together; a REP whose prefix is at an odd address 1 more.
A prefix alone and a memory operand cost the execution nothing.
On the two files: 181 loops, 173 within 0.07 cycles a body; the others are
the six with REP (0.2 in 15-122), LOOP to itself (1.4 in 52: the odd
address counts less there) and the cycles' count (0.07).
Not explained: a cycle or two a turn of some thirty loops (under 1.5%).

The model runs behind the caller by what is decoded and not yet executed:
cost_m() returns the cycles gone by since its last call, which are those of
the instruction before, more or less. The sums are right.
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


_MODRM_OPS = frozenset([0x62, 0x63, 0x69, 0x6B, 0xC0, 0xC1, 0xC4, 0xC5, 0xC6, 0xC7, 0xD0, 0xD1, 0xD2, 0xD3,
                        0xF6, 0xF7, 0xFE, 0xFF] + list(range(0x80, 0x90)) + list(range(0xD8, 0xE0))
                       + [o for o in range(0x40) if (o & 7) < 4])
_EA_REGS = (("BX", "SI"), ("BX", "DI"), ("BP", "SI"), ("BP", "DI"), ("SI",), ("DI",), ("BP",), ("BX",))
_STR = {0xA4: ("SI", "DI"), 0xA5: ("SI", "DI"), 0xA6: ("SI", "DI"), 0xA7: ("SI", "DI"), 0xAA: ("DI",), 0xAB: ("DI",),
        0xAC: ("SI",), 0xAD: ("SI",), 0xAE: ("DI",), 0xAF: ("DI",)}
# (the kinds that take a cycle more when they are the first after a jump)
_SLOW_FIRST = frozenset([0x90, 0x98, 0x99, 0x9E, 0x9F, 0xD7, 0xF5, 0xF8, 0xF9, 0xFA, 0xFB, 0xFC, 0xFD, 0x86, 0x87,
                         0xD0, 0xD1, 0xD2, 0xD3, 0xC0, 0xC1, 0xF6, 0xF7, 0x8E, 0x8C, 0x06, 0x07, 0x0E, 0x16, 0x17,
                         0x1E, 0x1F, 0xC4, 0xC5, 0x60, 0x61, 0x9C, 0x9D, 0xE4, 0xE5, 0xE6, 0xE7, 0xC3, 0xCB]
                        + list(range(0xA4, 0xA8)) + list(range(0xAA, 0xB0)))
# execute cycles of a REP's turn, of its start, and of the string instructions alone
_REP_TURN = {0xA4: 7, 0xA5: 7, 0xAA: 6, 0xAB: 6, 0xAC: 6, 0xAD: 6, 0xA6: 9, 0xA7: 9, 0xAE: 7, 0xAF: 7}
_REP_START = 2

def decode_pipe(code):
    """What the model needs of an instruction: (n, execute cycles, taken's cycles more, data accesses, branch, is_io,
    io_port, opcode, rep, slow_first). A data access: (kind, size, segment's role, address) with address None (the
    stack, a byte's does not matter), (registers, displacement) or a register's name (the string instructions)."""
    n, eu, taken_eu, dops, branch, is_io, io_port = decode_v30mz(code, 1, True)
    k = 0
    rep = False
    while code[k] in (0x26, 0x2E, 0x36, 0x3E, 0xF2, 0xF3, 0xF0):
        if code[k] in (0xF2, 0xF3): rep = True
        k += 1
    op = code[k]
    # (not in Mednafen's table as decode_v30mz has it: the interrupts' own. Not measured: Mednafen's 10, as RETF's)
    if op == 0xCF: dops = [("R", 2, "SS")] * 3; eu = 10; branch = "always"
    elif op in (0xCC, 0xCD, 0xCE): dops = [("W", 2, "SS")] * 3; eu = 10; branch = "always"
    ea = None
    two = False
    reg = 0
    if op in _MODRM_OPS and len(code) > k + 1:
        m = code[k + 1]
        mod, reg, rm = m >> 6, (m >> 3) & 7, m & 7
        if mod != 3:
            if mod == 0 and rm == 6: ea = ((), code[k + 2] | code[k + 3] << 8)
            else:
                d = 0
                if mod == 1: d = code[k + 2] - 256 if code[k + 2] & 0x80 else code[k + 2]
                elif mod == 2: d = code[k + 2] | code[k + 3] << 8
                ea = (_EA_REGS[rm], d)
                two = rm < 4
    elif 0xA0 <= op <= 0xA3:
        ea = ((), code[k + 1] | code[k + 2] << 8)
    out = []
    si = 0
    for kind, sz, role in dops:
        where = None
        if sz == 2:
            if op in _STR:
                where = _STR[op][min(si, len(_STR[op]) - 1)]; si += 1
            elif ea is not None:
                # (the stack's accesses of pop m, call m, push m are not the operand's)
                if op == 0x8F: where = ea if kind == "W" else None
                elif op == 0xFF and reg in (2, 3, 6): where = ea if kind == "R" else None
                else: where = ea
        out.append((kind, sz, role, where))
    e = eu
    te = 0
    is_string = op in _STR
    mem = ea is not None
    if op in (0xEB, 0xE9): e = 2
    elif branch == "cond":
        te = 1
        if op == 0xE3: e = 3                               # jcxz
    elif op == 0xE8: e = 4
    elif op in (0xC2, 0xC3): e = 4
    elif op in (0xCA, 0xCB): e = 5
    elif op == 0xCF: e = 7
    elif op == 0x9A: e = 10                                # call far
    elif op == 0xFF and reg == 2: e = 6 if mem else 4      # call r / m (m: not measured)
    elif op == 0xFF and reg == 3: e = 11                   # call far m
    elif op == 0xFF and reg == 4: e = 5 if mem else 3      # jmp r / m
    elif op == 0xFF and reg == 5: e = 9                    # jmp far m
    elif branch == "always": e = max(2, eu - 1)            # (jmp far: not measured)
    elif is_string:
        if rep: e = _REP_START + _REP_TURN[op]
        elif op in (0xA4, 0xA5, 0xAA, 0xAB, 0xAC, 0xAD): e = eu - 1
    elif op < 0x40 and (op & 7) < 4 and mem and eu == 1: e = 2     # ALU r, m: a cycle more than mov r, m
    elif op in (0x69, 0x6B): e = 3
    elif op == 0x8C and not mem: e = 1
    elif op == 0x8E and mem: e = 3 if not ea[0] else 2    # mov es, [m]: at a fixed address a cycle more
    elif op == 0xD4: e = 16                                # AAM
    elif op == 0xD5: e = 6                                 # AAD (not measured)
    elif op == 0xC8: e = 9; out.append(("W", 2, "SS", None))        # ENTER n, 0 (with LEAVE: 11.03)
    elif op == 0xC9: e = 2; out.append(("R", 2, "SS", None))        # LEAVE
    if two: e += 1 if op == 0x8D else 2
    return (len(code), e, te, tuple(out), branch, is_io, io_port, op, rep and is_string, op in _SLOW_FIRST)


# an instruction on its way: [bytes, execute cycles, bus cycles of its data, jumps away, conditional, slow first,
# executed]
_N, _E, _DATA, _REDIR, _COND, _SLOW, _DONE = range(7)

class V30MZTimer:
    """Stateful cycle model (default: A0h=87h, 60h=00h). cost_m() for each instruction as it is run."""
    def __init__(self, rom_16bit=True, rom_wait=0, sram_wait=0, io_wait=0, q_size=8):
        self.rom_16bit = rom_16bit
        self.rom_wait = rom_wait
        self.sram_wait = sram_wait
        self.io_wait = io_wait
        self.q_size = q_size
        self.dec = {}
        self.reset()

    def reset(self):
        self.t = 0                 # cycles so far
        self.t_ret = 0             # ... at the last return of cost_m
        self.q = 0                 # bytes in the queue
        self.fnext = 2             # bytes the next fetch brings
        self.delay = 0             # cycles the bus unit stays off the fetches
        self.bus_left = 0          # cycles left of the bus's access
        self.bus_bytes = 0         # ... a fetch of that many bytes, 0: data
        self.data_req = 0          # bus cycles the instruction executing still asks for
        self.cur = None            # the instruction in the decoder
        self.drem = 0
        self.first_dec = True      # nothing decoded yet since the last jump
        self.slot = None           # the decoded instruction
        self.ex = None             # the instruction executing
        self.erem = 0
        self.edata = False         # its data not all done
        self.after_jump = 2        # instructions to go of the first two after a jump (0: a slow one was among them)
        self.last = None           # the last instruction given
        self.expected_addr = None
        self.last_addr = None
        self.rep_free = False      # a REP's turns went by: the next instruction was decoded meanwhile
        self.cw, self.cwait = 2, 0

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

    def _data_cycles(self, sz, seg, odd):
        dw, dwait = self._bus(seg)
        n = sz if dw == 1 else (2 if (sz == 2 and odd) else 1)
        return n * (1 + dwait)

    def _run(self, until=None):
        """Cycles until the decoder is free for the next instruction or, with one given, until that one has executed."""
        t = self.t; q = self.q; fnext = self.fnext; delay = self.delay
        bus_left = self.bus_left; bus_bytes = self.bus_bytes; data_req = self.data_req
        cur = self.cur; drem = self.drem; first_dec = self.first_dec; slot = self.slot
        ex = self.ex; erem = self.erem; edata = self.edata; after_jump = self.after_jump
        cap = self.q_size; cw = self.cw; cwait = self.cwait
        done = False
        while True:
            if until is None:
                if cur is None and (slot is None or ex is None): break
            elif done: break
            # the execution unit takes the decoded instruction
            if ex is None and slot is not None:
                ex = slot; slot = None
                erem = ex[_E]; data_req = ex[_DATA]; edata = data_req > 0
                if after_jump:
                    if ex[_SLOW]: erem += 1; after_jump = 0
                    else: after_jump -= 1
            # the bus: data first, then a fetch if the queue has room
            if bus_left == 0:
                if data_req:
                    bus_left = data_req; bus_bytes = 0; data_req = 0
                elif delay: delay -= 1
                elif q + fnext <= cap:
                    bus_left = 1 + cwait; bus_bytes = fnext if cw == 2 else 1; fnext = 2
            # the decoder: 2 bytes a cycle, the first time after a jump only with 2 there
            dec_done = False
            if cur is not None and slot is None:
                need = 2 if drem > 2 else drem
                if q >= (2 if first_dec and cw == 2 else need):
                    q -= need; drem -= need; first_dec = False
                    dec_done = drem == 0
            # the cycle's end
            t += 1
            if bus_left:
                bus_left -= 1
                if bus_left == 0:
                    if bus_bytes: q += bus_bytes
                    else: edata = False
            if dec_done:
                slot = cur; cur = None
                if slot[_COND] and delay < 2: delay = 2
            if ex is not None:
                erem -= 1
                if erem <= 0 and not edata and not data_req:
                    if ex[_REDIR]:
                        # (the jump: the queue emptied, a fetch on its way dropped)
                        q = 0; slot = None; cur = None; first_dec = True; after_jump = 2
                        if bus_bytes: bus_left = 0
                        fnext = 1 if (ex[_REDIR] & 1) else 2
                        delay = 0
                    if ex is until: done = True
                    ex[_DONE] = True
                    ex = None
        self.t = t; self.q = q; self.fnext = fnext; self.delay = delay
        self.bus_left = bus_left; self.bus_bytes = bus_bytes; self.data_req = data_req
        self.cur = cur; self.drem = drem; self.first_dec = first_dec; self.slot = slot
        self.ex = ex; self.erem = erem; self.edata = edata; self.after_jump = after_jump

    def cost_m(self, code, cx=1, first=True, addr=None, cs=0x4000,
               ds=0x0000, es=0x0000, ss=0x0000, data_odd=False, regs=None):
        """The cycles gone by with this instruction given. regs(name): a register's value, for the words at odd
        addresses (without it: data_odd for the operand's)."""
        d = self.dec.get(code)
        if d is None:
            d = self.dec[code] = decode_pipe(code)
        n, e, te, dops, branch, is_io, io_port, op, rep, slow = d
        segs = None
        data = 0
        if dops:
            for kind, sz, role, where in dops:
                odd = False
                if sz == 2 and where is not None:
                    if regs is None: odd = data_odd
                    elif where.__class__ is str: odd = regs(where) & 1
                    else:
                        a = where[1]
                        for r in where[0]: a += regs(r)
                        odd = a & 1
                seg = ds if role == "DS" else (es if role == "ES" else (ss if role == "SS" else cs))
                dc = self._data_cycles(sz, seg, odd)
                data += dc + dc if kind == "RMW" else dc
        if is_io:
            data += 1 + (self.io_wait if (io_port is None or io_port >= 0xC0) else 0)
        last = self.last
        if rep and last is not None and addr is not None and addr == self.last_addr and not first:
            # another turn of a REP (with CX = 0: the way out, nothing): the turns after the first go by at once
            if cx:
                if not last[_DONE]: self._run(last)
                self.t += _REP_TURN[op] if data <= _REP_TURN[op] else data
                # (the bus is free for most of a turn: the queue fills)
                room = self.q_size - self.q
                if room >= 2: self.q += room & ~1
                self.rep_free = True
            c = self.t - self.t_ret; self.t_ret = self.t
            return c, 0
        if rep:
            if cx == 0: e = 5; data = 0        # REP with CX = 0: nothing done
            elif addr is not None and addr & 1: e += 1     # (its prefix at an odd address)
        if addr is not None:
            jumped = self.expected_addr is None or addr != self.expected_addr
            self.cw, self.cwait = self._bus(cs)
        else:
            jumped = False
        if jumped and last is not None:
            # the instruction before went somewhere else: a jump taken (or an interrupt)
            if last[_COND]: last[_E] += last[_COND] - 1
            last[_REDIR] = 2 | (addr & 1)
            if not last[_DONE]:
                self._run(last)
            else:
                # (already executed - after a REP's turns: the jump's effect now)
                self.q = 0; self.slot = None; self.cur = None; self.first_dec = True; self.after_jump = 2
                self.fnext = 1 if (addr & 1) else 2; self.delay = 0
                if self.bus_bytes: self.bus_left = 0
            self.rep_free = False
        rec = [n, e, data, 0, (1 + te) if branch == "cond" else 0, slow, False]
        if self.rep_free and not jumped and self.q >= n and self.slot is None and self.cur is None:
            # (decoded while the REP went on)
            self.q -= n; self.slot = rec; self.first_dec = False
            if rec[_COND] and self.delay < 2: self.delay = 2
        else:
            self.cur = rec; self.drem = n
        self.rep_free = False
        self.last = rec
        self.last_addr = addr
        self.expected_addr = None if (addr is None or branch == "always") else addr + n
        self._run()
        c = self.t - self.t_ret; self.t_ret = self.t
        return c, 0
