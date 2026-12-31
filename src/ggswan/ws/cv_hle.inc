/**
 * cvswan: C helpers for long ColecoVision BIOS entries (DRC_H_CV_HLE).
 * Short/high-frequency entries (TEST_SIGNAL, TIME_MGR, READ_REGISTER,
 * RAND_GEN) are emitted inline as V30MZ x86 in drc.c to avoid the ~280-cycle
 * drc_helper round-trip. Included by drc_rt.c.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

static inline uint8_t cv_rd(uint16_t a) {
    return (a & 0xE000u) == 0x6000u ? gg_ram[a & 0x03FFu] : z80_read(a);
}

/*
 * WRITER's loop (patch 597). A game that sets DEFER_WRITES has PUTOBJ put
 * its objects in the write queue, and WRITER - Donkey Kong calls it
 * once a frame, from its interrupt routine - draws them: in play, 1,190
 * objects of 1,200 that way, sprites and complex objects made of sprites
 * (a sprite: its four bytes worked out in WORK_BUFFER and copied to its
 * place in LOCAL_SPR_TABLE). As Z80 code that was 13% of the game's time.
 *
 * The block of the built-in BIOS's address where WRITER takes an object
 * from the queue (writer + 13, after "jr z, wr_2": the queue is not empty)
 * is the helper's (drc.c CV_WRITER; env.cv_writer, found by the code's own
 * bytes: cv_writer_find). It does the objects it can, one after the other,
 * and leaves everything as the BIOS's code would leave it: the RAM (the
 * queue, the parts' positions, WORK_BUFFER, the sprites' table, and the
 * words the code's PUSHes and CALLs leave under SP), the registers and
 * the T-states. Then it goes back to WRITER's "wr_1", Z80 code: the
 * queue's end and the return are the BIOS's own.
 *
 * What it does not do goes to the BIOS's put_obj with the registers and
 * the return address the loop gives it, and the loop comes back here by
 * itself for the next object: a semi-mobile or mobile object, a sprite
 * that is not seen (the BIOS reads its entry from the VRAM and writes it
 * back: the VDP's ports), MUX_SPRITES clear (the sprite straight to the
 * VRAM), an object or its graphics not in the cartridge's ROM, a status
 * not in the RAM. (The first try, patch 302's time, was PUTOBJ itself in
 * C: a helper's way in and out for each object, and too many left to the
 * BIOS. Here one way in does the whole queue.)
 *
 * An object is done only while its end is no more than CVW_AHEAD
 * T-states past the cycles the Z80 has: the frame's position is 16 bits
 * (gg.c gg_run_frame, pos: 59,736 to the frame's end), and a call that
 * went 10,000 past the frame's end wrapped it. Then back to wr_1 and,
 * after the frame's events, here again.
 *
 * The T-states are the code's own, counted from its bytes
 * (host/cvwtime.py lists them); the PC library checks every call against
 * the interpreter running the BIOS's code (CV_HLE_CHECK=1, below).
 * Taken as not happening: WORK_BUFFER, the sprites' table or a status
 * placed over the BIOS's own variables or the stack.
 */
#define CVW_MUX       0x03C7u   // MUX_SPRITES (73C7h), in the RAM's 1 KiB
#define CVW_Q_SIZE    0x03CAu
#define CVW_Q_IN      0x03CBu
#define CVW_Q_OUT     0x03CCu
#define CVW_Q_OUT_AD  0x03CFu
#define CVW_Q_BASE    0x03D1u
#define CVW_AHEAD     5000

// (not static, and their fields where they are: drc_asm.s cvw_plan_asm,
// cvw_commit_asm)
uint16_t cvw_writer;            // the BIOS's WRITER (cv_writer_find)
uint16_t cvw_put_cx;            // ...and its put_cx
uint16_t cvw_wb, cvw_local;     // WORK_BUFFER, LOCAL_SPR_TABLE: the cartridge's
uint16_t cvw_t;                 // T-states of what was done
static uint8_t cvw_mega;

typedef struct {
    uint16_t pst;       // a complex object's part: its status
    uint16_t x, y;
    uint16_t dst;       // the sprite's entry in LOCAL_SPR_TABLE
    uint8_t fr;
    uint8_t b[4];       // Y, X, name, color and early clock
    uint8_t pad;
} cvw_part_t;
cvw_part_t cvw_part[15];
struct cvw_obj_s {
    uint8_t kind, n, param, pad;
    uint16_t o, gfx, st, frames, offs;
} cvw_obj;
enum { CVW_SPR = 1, CVW_CX, CVW_CX0 };
_Static_assert(sizeof(cvw_part_t) == 14 && offsetof(cvw_part_t, dst) == 6 && offsetof(cvw_part_t, fr) == 8
               && offsetof(cvw_part_t, b) == 9 && offsetof(struct cvw_obj_s, o) == 4
               && offsetof(struct cvw_obj_s, offs) == 12 && offsetof(z80_t, ixl) == 16
               && offsetof(z80_t, iyl) == 18, "drc_asm.s: cvw_plan_asm's, cvw_commit_asm's offsets");
uint16_t cvw_tmp[7];            // (cvw_plan_asm's own)
/*
 * The console has cvw_plan and cvw_commit in assembly (drc_asm.s
 * cvw_plan_asm, cvw_commit_asm: with the C ones below Donkey Kong took
 * 74,428 cycles a frame for the 74,969 of the translated BIOS they were
 * to save, and takes some 70,100 with these); the PC library has the C
 * ones, and so has a console build with -DCVW_IN_C, to compare the two. The
 * same tests and the same results, but for a MegaCart: its objects are
 * the BIOS's on the console (cv_writer).
 */
#if defined(GGSWAN_HOST) || defined(CVW_IN_C)
#define CVW_PLAN_C 1
#else
uint8_t cvw_plan_asm(uint16_t o);
void cvw_commit_asm(uint16_t sp);
#endif

static inline void cvw_sw(uint16_t a, uint16_t v) {   // a word under SP
    gg_ram[a & 0x03FFu] = (uint8_t) v;
    gg_ram[(a + 1) & 0x03FFu] = (uint8_t) (v >> 8);
}
#define CVW_W(p, i) ((uint16_t) ((p)[i] | ((uint16_t) (p)[(i) + 1] << 8)))

#ifdef CVW_PLAN_C
// len bytes of the cartridge's ROM at a through one pointer (0: not there,
// or across the 16 KiB slots; a MegaCart's upper slot changes with reads
// at FFC0h and up: the BIOS's code for those)
static inline const uint8_t GGFAR *cvw_rom(uint16_t a, uint8_t len) {
    if (a < 0x8000u || (a & 0x3FFFu) + len > 0x4000u || (cvw_mega && a >= 0xC000u))
        return 0;
    return gg_slot[a < 0xC000u ? 1 : 2] + (a & 0x3FFFu);
}
// ...of the RAM (not across the end of its 1 KiB)
static inline const uint8_t *cvw_ramp(uint16_t a, uint8_t len) {
    if ((a & 0xE000u) != 0x6000u || (a & 0x03FFu) + len > 0x0400u)
        return 0;
    return gg_ram + (a & 0x03FFu);
}

// A sprite object (po: its six bytes, pg: its graphics) with frame fr at
// x, y: put_obj to its RET. 0: the BIOS's code does it.
static uint8_t cvw_spr(const uint8_t GGFAR *po, const uint8_t GGFAR *pg, uint8_t fr,
                       uint16_t x, uint16_t y, cvw_part_t *q) {
    uint8_t t3 = (pg[0] & 15) == 3, b = t3 ? 32 : 8, ec = 0;
    // (put_obj's start, psp_0, psp_1, psp_3 and the copy; then the ways)
    uint16_t t = t3 ? 691 + 28 : 691 + 26;
    if (y >> 8) {
        // (above the top: seen while its last lines are on the screen)
        uint16_t v = (uint16_t) ((uint8_t) y + b);
        if ((y >> 8) != 0xFF || v < 0x100 || !(uint8_t) v) return 0;
        t += 33;
    } else {
        t += 5;
    }
    q->b[0] = (uint8_t) y;
    if (x >> 8) {
        uint16_t v = (uint16_t) ((uint8_t) x + b);
        if ((x >> 8) != 0xFF || v < 0x100 || !(uint8_t) v) return 0;
        q->b[1] = (uint8_t) (x + 32);   // (the early clock: 32 pixels)
        ec = 0x80;
        t += 70;
    } else {
        q->b[1] = (uint8_t) x;
        t += 19;
    }
    const uint8_t GGFAR *pf = cvw_rom((uint16_t) (CVW_W(pg, 5) + 2 * fr), 2);
    if (!pf) return 0;
    q->b[3] = pf[0] | ec;
    q->b[2] = (uint8_t) (pf[1] + pg[1]);
    q->dst = (uint16_t) (cvw_local + 4 * po[4]);
    // (its entry in the RAM, in one KiB of it, and not over WORK_BUFFER:
    // the copy reads it)
    if ((uint16_t) (q->dst - 0x6000u) > 0x1FFCu || (q->dst & 0x03FFu) > 0x03FCu
        || ((q->dst - cvw_wb + 3) & 0x03FFu) <= 6)
        return 0;
    cvw_t += t;
    return 1;
}

// The object at o: what it will write, into cvw_obj and cvw_part, and its
// T-states into cvw_t. Nothing is written yet.
// 0: the BIOS's code does it (cvw_t as it was).
static uint8_t cvw_plan(uint16_t o, uint8_t param) {
    const uint8_t GGFAR *po = cvw_rom(o, 6);
    if (!po) return 0;
    uint16_t gfx = CVW_W(po, 0), st = CVW_W(po, 2);
    const uint8_t GGFAR *pg = cvw_rom(gfx, 7);
    if (!pg) return 0;
    uint8_t type = pg[0] & 15;
    if (type < 2) return 0;
    const uint8_t *ps = cvw_ramp(st, 5);
    cvw_obj.o = o; cvw_obj.gfx = gfx; cvw_obj.st = st; cvw_obj.param = param;
    if (type != 4) {
        if (!ps || !cvw_spr(po, pg, ps[0], CVW_W(ps, 1), CVW_W(ps, 3), &cvw_part[0])) return 0;
        cvw_obj.kind = CVW_SPR;
        return 1;
    }
    uint8_t n = pg[0] >> 4;
    cvw_obj.n = n;
    if (!n) {
        // (put_obj to put_cx, and its "ret z")
        cvw_t += 207;
        cvw_obj.kind = CVW_CX0;
        return 1;
    }
    // (a status the parts' writes would change under the loop: not here)
    if (!ps || ((cvw_wb - st + 3) & 0x03FFu) <= 7) return 0;
    uint16_t x0 = CVW_W(ps, 1), y0 = CVW_W(ps, 3);
    const uint8_t GGFAR *pq = cvw_rom((uint16_t) (gfx + 1 + 4 * ps[0]), 4);
    if (!pq) return 0;
    uint16_t frames = CVW_W(pq, 0), offs = CVW_W(pq, 2);
    const uint8_t GGFAR *pfr = cvw_rom(frames, n);
    const uint8_t GGFAR *pof = cvw_rom(offs, (uint8_t) (2 * n));
    const uint8_t GGFAR *pl = cvw_rom((uint16_t) (o + 4), (uint8_t) (2 * n));
    if (!pfr || !pof || !pl) return 0;
    uint16_t t0 = cvw_t;
    for (uint8_t k = 0; k < n; k++) {
        cvw_part_t *q = &cvw_part[k];
        const uint8_t GGFAR *pp = cvw_rom(CVW_W(pl, 2 * k), 6);
        if (!pp) goto no;
        const uint8_t GGFAR *ppg = cvw_rom(CVW_W(pp, 0), 7);
        if (!ppg) goto no;
        uint8_t pt = ppg[0] & 15;
        if (pt < 2 || pt == 4) goto no;
        q->pst = CVW_W(pp, 2);
        // (the part's status: five bytes of the RAM in one KiB of it,
        // clear of the object's)
        if ((uint16_t) (q->pst - 0x6000u) > 0x1FFBu || (q->pst & 0x03FFu) > 0x03FBu
            || ((q->pst - st + 4) & 0x03FFu) <= 8) goto no;
        q->fr = pfr[k];
        q->x = (uint16_t) (x0 + pof[2 * k]);
        q->y = (uint16_t) (y0 + pof[2 * k + 1]);
        if (!cvw_spr(pp, ppg, q->fr, q->x, q->y, q)) goto no;
        if (((q->dst - st + 3) & 0x03FFu) <= 7) goto no;
    }
    // (put_obj to put_cx, its start, a turn of pcx_1 for each part with
    // its jump back, its end)
    cvw_t += 384 + 527 * n;
    cvw_obj.kind = CVW_CX; cvw_obj.frames = frames; cvw_obj.offs = offs;
    return 1;
no:
    cvw_t = t0;
    return 0;
}
#else
static inline uint8_t cvw_plan(uint16_t o, uint8_t param) {
    cvw_obj.param = param;
    return cvw_plan_asm(o);
}
#endif

#ifdef CVW_PLAN_C
static inline void cvw_put4(uint16_t a, const uint8_t *b) {
    gg_ram[a & 0x03FFu] = b[0];
    gg_ram[(a + 1) & 0x03FFu] = b[1];
    gg_ram[(a + 2) & 0x03FFu] = b[2];
    gg_ram[(a + 3) & 0x03FFu] = b[3];
}

// The object planned, written: the RAM, the words under sp (SP in the
// loop) and the registers as put_obj's RET leaves them (B, C: the loop's)
static void cvw_commit(uint16_t sp) {
    uint8_t mux = gg_ram[CVW_MUX];
    const cvw_part_t *q = &cvw_part[0];
    uint16_t o = cvw_obj.o, iy, hl, de;
    z80.a = mux;
    if (cvw_obj.kind == CVW_SPR) {
        cvw_put4(cvw_wb, q->b);
        cvw_put4(q->dst, q->b);
        cvw_sw((uint16_t) (sp - 4), (uint16_t) (cvw_wb + 2));
        z80.b = 0; z80.c = 0;
        de = (uint16_t) (q->dst + 4); hl = (uint16_t) (cvw_wb + 4); iy = cvw_obj.gfx;
        // (LDIR's last turn: S, Z of MUX_SPRITES, bits 3 and 5 of A + the byte)
        uint8_t nn = (uint8_t) (q->b[3] + mux);
        z80.f = (mux & 0x80) | (nn & 0x08) | ((nn & 0x02) << 4);
    } else if (cvw_obj.kind == CVW_CX0) {
        cvw_sw((uint16_t) (sp - 4), cvw_obj.gfx);
        z80.a = 0; z80.f = 0x54;   // (AND 0Fh gave 0)
        de = o; hl = cvw_obj.st; iy = cvw_obj.gfx;
    } else {
        uint8_t n = cvw_obj.n;
        for (uint8_t k = 0; k < n; k++, q++) {
            uint16_t p = q->pst;
            gg_ram[p & 0x03FFu] = q->fr;
            gg_ram[(p + 1) & 0x03FFu] = (uint8_t) q->x;
            gg_ram[(p + 2) & 0x03FFu] = (uint8_t) (q->x >> 8);
            gg_ram[(p + 3) & 0x03FFu] = (uint8_t) q->y;
            gg_ram[(p + 4) & 0x03FFu] = (uint8_t) (q->y >> 8);
            cvw_put4(q->dst, q->b);
        }
        cvw_put4(cvw_wb, q[-1].b);   // (WORK_BUFFER: the last part's)
        cvw_sw((uint16_t) (sp - 4), cvw_obj.st);
        cvw_sw((uint16_t) (sp - 6), (uint16_t) ((cvw_obj.param << 8) | 1));
        cvw_sw((uint16_t) (sp - 8), (uint16_t) (cvw_obj.frames + n - 1));
        cvw_sw((uint16_t) (sp - 10), (uint16_t) (o + 2 * (n - 1)));
        cvw_sw((uint16_t) (sp - 12), (uint16_t) (cvw_obj.offs + 2 * (n - 1)));
        cvw_sw((uint16_t) (sp - 14), (uint16_t) (cvw_put_cx + 0x63));
        cvw_sw((uint16_t) (sp - 16), (uint16_t) (cvw_wb + 2));
        z80.b = cvw_obj.param; z80.c = 0;
        z80.f = 0x42;              // (DEC C to 0)
        de = (uint16_t) (cvw_obj.frames + n); hl = cvw_obj.st;
        iy = (uint16_t) (cvw_obj.offs + 2 * n);
        o = (uint16_t) (o + 2 * n);
    }
    z80.e = (uint8_t) de; z80.d = (uint8_t) (de >> 8);
    z80.l = (uint8_t) hl; z80.h = (uint8_t) (hl >> 8);
    z80.ixl = (uint8_t) o; z80.ixh = (uint8_t) (o >> 8);
    z80.iyl = (uint8_t) iy; z80.iyh = (uint8_t) (iy >> 8);
}
#else
#define cvw_commit cvw_commit_asm
#endif

#ifdef GGSWAN_HOST
// (the PC library's count: calls, objects done here, objects given to the
// BIOS's put_obj, calls checked against the interpreter, calls that differ)
uint32_t cvw_stat[5];
static uint16_t cvw_done;
#endif
static void cv_writer(void) {
    uint16_t wr = cvw_writer, sp = z80.sp;
    uint8_t qo = z80.a;        // (Q_OUT, as wr_1 read it)
    uint8_t did = 0;
    cvw_t = 0;
    cvw_mega = gg.rom_banks > 2;
    cvw_wb = CVW_W(gg_slot[1], 6);
    cvw_local = CVW_W(gg_slot[1], 2);
    // (the stack's words in the RAM, MUX_SPRITES on, WORK_BUFFER in the
    // RAM: otherwise every object is the BIOS's. Nothing written here
    // lies across the end of a KiB of the RAM, where its mirror starts:
    // the 16 bytes under SP, WORK_BUFFER; cvw_plan sees to the rest)
    uint8_t can = (uint16_t) (sp - 0x6010u) <= 0x1FEAu && (sp & 0x03FFu) >= 16 && gg_ram[CVW_MUX]
        && (uint16_t) (cvw_wb - 0x6000u) <= 0x1FFCu && (cvw_wb & 0x03FFu) <= 0x03FCu;
#ifndef CVW_PLAN_C
    if (cvw_mega) can = 0;
#endif
    for (;;) {
        // the queue's entry: the object and its parameter
        uint16_t qp = CVW_W(gg_ram, CVW_Q_OUT_AD);
        uint16_t o = (uint16_t) (cv_rd(qp) | (cv_rd((uint16_t) (qp + 1)) << 8));
        uint8_t param = cv_rd((uint16_t) (qp + 2));
        uint16_t t0 = cvw_t;
        uint8_t ok = can && cvw_plan(o, param);
        if (ok && (int32_t) drc_st.cycles - cvw_t < 207 - CVW_AHEAD) {
            // too long for the cycles the Z80 has left: after others, at
            // the next call (wr_1 runs again, not counted here); the
            // first one, the BIOS's code does it - it always gets on
            cvw_t = t0;
            if (did) {
                cvw_t -= 37;
                break;
            }
            ok = 0;
        }
        // q_next: the queue's next place, back to its start after the last
        uint8_t qc = (uint8_t) (qo + 1), size = gg_ram[CVW_Q_SIZE];
        uint16_t np = (uint16_t) (qp + 3);
        uint8_t f;
        if (qc != size) {
            qo = qc;
            // (CP C's flags: bits 3 and 5 from C)
            uint16_t r = (uint16_t) (size - qc);
            f = (uint8_t) ((r & 0x80) | 0x02 | ((size ^ qc ^ r) & 0x10) | ((r >> 8) & 0x01)
                | ((((size ^ qc) & (size ^ r)) & 0x80) >> 5) | (qc & 0x28));
            cvw_t += 72 + 40 + 71;
        } else {
            qo = 0;
            np = CVW_W(gg_ram, CVW_Q_BASE);
            f = 0x44;          // (XOR A)
            cvw_t += 72 + 64 + 71;
        }
        gg_ram[CVW_Q_OUT] = qo;
        gg_ram[CVW_Q_OUT_AD] = (uint8_t) np;
        gg_ram[CVW_Q_OUT_AD + 1] = (uint8_t) (np >> 8);
        z80.b = param; z80.c = qc;
        if (!ok) {
            // the BIOS's put_obj, called as the loop calls it
            z80_write((uint16_t) (sp - 1), (uint8_t) ((wr + 37) >> 8));
            z80_write((uint16_t) (sp - 2), (uint8_t) (wr + 37));
            z80.sp = (uint16_t) (sp - 2);
            z80.a = qo; z80.f = f;
            z80.e = (uint8_t) o; z80.d = (uint8_t) (o >> 8);
            z80.l = (uint8_t) np; z80.h = (uint8_t) (np >> 8);
            z80.ixl = (uint8_t) o; z80.ixh = (uint8_t) (o >> 8);
            z80.pc = (uint16_t) (wr + 44);
#ifdef GGSWAN_HOST
            cvw_stat[2]++;
#endif
            goto out;
        }
        cvw_sw((uint16_t) (sp - 2), (uint16_t) (wr + 37));
        cvw_commit(sp);
        did = 1;
#ifdef GGSWAN_HOST
        cvw_stat[1]++; cvw_done++;
#endif
        cvw_t += 12;                               // jr wr_1
        if (qo == gg_ram[CVW_Q_IN])
            break;
        cvw_t += 37;                               // wr_1 to here
    }
    z80.pc = (uint16_t) (wr + 4);
out:
    drc_st.cycles = (int16_t) (drc_st.cycles - cvw_t);
    // (R is left alone, as the translated code this stands for left it:
    // the recompiler keeps no count of M1 cycles - LD A, R takes its
    // value from the cycle count, drc.c - and Donkey Kong draws its
    // random numbers from R: the same ones as before this way)
}

#ifdef GGSWAN_HOST
/*
 * CV_HLE_CHECK=1 (the PC library): every call of cv_writer against the
 * interpreter running the BIOS's code from the same registers and RAM to
 * the same place (wr_1 after the last object done here, or put_obj for
 * the one given to it): the registers, the T-states and the RAM's 1 KiB
 * must be the same (not R: see cv_writer). What cv_writer left stays.
 */
extern uint8_t z80_nmi_pending;
static void cv_writer_checked(void) {
    static int on = -1;
    if (on < 0) on = getenv("CV_HLE_CHECK") != 0;
    cvw_stat[0]++;
    cvw_done = 0;
    if (!on) { cv_writer(); return; }
    z80_t z0 = z80, zn;
    uint8_t ram0[0x400], ramn[0x400];
    memcpy(ram0, gg_ram, 0x400);
    cv_writer();
    zn = z80;
    memcpy(ramn, gg_ram, 0x400);
    uint16_t wr = cvw_writer, tn = cvw_t, k = cvw_done;
    uint8_t nmi = z80_nmi_pending;
    z80 = z0;
    memcpy(gg_ram, ram0, 0x400);
    z80_nmi_pending = 0; z80.irq = 0; z80.cycles = 0;
    z80.pc = (uint16_t) (wr + 13);
    uint16_t seen = 0;
    uint32_t steps = 0;
    for (;;) {
        if (zn.pc == (uint16_t) (wr + 4)) {
            if (z80.pc == (uint16_t) (wr + 4) && ++seen == k) break;
        } else if (z80.pc == (uint16_t) (wr + 44) && z80.sp == (uint16_t) (z0.sp - 2) && seen++ == k) {
            break;
        }
        z80_step();
        if (++steps > 400000) break;
    }
    int32_t ti = -z80.cycles;
    int bad = steps > 400000 || ti != tn
        || z80.a != zn.a || z80.f != zn.f || z80.b != zn.b || z80.c != zn.c
        || z80.d != zn.d || z80.e != zn.e || z80.h != zn.h || z80.l != zn.l
        || z80.ixl != zn.ixl || z80.ixh != zn.ixh || z80.iyl != zn.iyl || z80.iyh != zn.iyh
        || z80.sp != zn.sp || z80.pc != zn.pc || memcmp(gg_ram, ramn, 0x400);
    cvw_stat[3]++;
    if (bad) {
        if (cvw_stat[4]++ < 6) {
            int d = 0, first = -1;
            for (int i = 0; i < 0x400; i++) if (gg_ram[i] != ramn[i]) { if (first < 0) first = i; d++; }
            printf("cv_writer differs (frame %lu, %u objects, to %04X; steps %lu): T %ld/%u\n"
                   "  BIOS  AF %02X%02X BC %02X%02X DE %02X%02X HL %02X%02X IX %02X%02X IY %02X%02X SP %04X PC %04X\n"
                   "  here  AF %02X%02X BC %02X%02X DE %02X%02X HL %02X%02X IX %02X%02X IY %02X%02X SP %04X PC %04X\n"
                   "  RAM bytes that differ: %d, the first at %04X (BIOS %02X, here %02X); SP at the start %04X\n",
                   (unsigned long) gg.frame, k, zn.pc, (unsigned long) steps, (long) ti, tn,
                   z80.a, z80.f, z80.b, z80.c, z80.d, z80.e, z80.h, z80.l, z80.ixh, z80.ixl, z80.iyh, z80.iyl, z80.sp, z80.pc,
                   zn.a, zn.f, zn.b, zn.c, zn.d, zn.e, zn.h, zn.l, zn.ixh, zn.ixl, zn.iyh, zn.iyl, zn.sp, zn.pc,
                   d, first < 0 ? 0 : 0x7000 + first, first < 0 ? 0 : gg_ram[first], first < 0 ? 0 : ramn[first], z0.sp);
        }
    }
    z80 = zn;
    memcpy(gg_ram, ramn, 0x400);
    z80_nmi_pending = nmi;
}
#endif

// A BIOS address whose block is the helper's (drc.c emit_cv_hle)
static void cv_hle(uint16_t entry) {
    if (cvw_writer && entry == (uint16_t) (cvw_writer + 13)) {
#ifdef GGSWAN_HOST
        cv_writer_checked();
#else
        cv_writer();
#endif
        return;
    }
    // (a jump of the table with nothing here: the jump itself)
    z80.pc = (uint16_t) (cv_rd((uint16_t) (entry + 1))
                         | (cv_rd((uint16_t) (entry + 2)) << 8));
    drc_st.cycles -= 10;
    z80.r = (uint8_t) ((z80.r & 0x80) | ((z80.r + 1) & 0x7F));
}
