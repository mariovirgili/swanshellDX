# PC test tools for ggswan (not part of the WonderSwan build).
#   make                      build ggtest and wssim
#   ./ggtest rom.gg 600 out   run 600 frames, write PPM screenshots
#   ./wssim rom.gg 600 out    same, through the WonderSwan video layer;
#                             prints how many pixels differ from ggtest's
#                             reference renderer
#   make ztest                compare the Z80 core with the "z80" Python
#                             package (pip install z80) on random code
#   make drctest              recompiler: random Z80 code, translated and
#                             run in Unicorn (pip install unicorn capstone),
#                             compared with the interpreter
#   make drcgame ROM=x.gg     recompiler: the same on a real game
#   make drcsys ROM=x.gg      recompiler: the whole plugin (runtime, block
#                             cache, links) on a real game, compared frame
#                             by frame with the interpreter
#   make needcheck            recompiler: the exits that build only the
#                             flags read after them (patch 524) - random
#                             blocks with them on, then flags_need alone
#                             at random addresses, each checked with the
#                             interpreter run twice (drctest.py --need,
#                             --scan). python3 needmut.py: the second on
#                             copies of drc.c with a mistake put in each
#   make sms                  ggtest_sms, wssim_sms, libdrcsys_sms.so: the
#                             same for smsswan (-DGGSWAN_SMS, .sms ROMs)
#   make sg                   sgtest: the SG-1000 (-DGGSWAN_SG1000, .sg
#                             ROMs) with its reference renderer
#   make sgcheck              sgtest on the test ROMs of mksgtest.py
#   make sgstatcheck          core/sg_stat.inc (is the TMS9918A's status
#                             looked at but for its bit 7? patch 518): its
#                             cases, then random Z80 programs it says "no"
#                             of, each run twice with two statuses.
#                             python3 sgstatmut.py: the same on copies of
#                             sg_stat.inc with a mistake put in each
#   make sftest sf_unit       the SF-7000 (-DGGSWAN_SF7000 too: SF7000.md),
#   make sfcheck DISK=x.sf    its parts one by one, then a disk started
CC ?= cc
CFLAGS ?= -O2 -Wall

all: ggtest wssim

ggtest: host_main.c ../core/gg.c ../core/z80.c
	$(CC) $(CFLAGS) -o $@ $^

wssim: wssim.c wssim_drcst.c ../ws/main.c ../core/gg.c ../core/z80.c
	$(CC) $(CFLAGS) -DGGSWAN_HOST -DGGSWAN_HOST_VISIBLE= -I. -I../core -I../ws -o $@ $^

libztest.so: ztest_lib.c ../core/z80.c
	$(CC) $(CFLAGS) -shared -fPIC -o $@ $^

ztest: libztest.so
	python3 ztest.py ./libztest.so

libdrctest.so: drctest_lib.c ../core/z80.c ../drc/drc.c
	$(CC) $(CFLAGS) -shared -fPIC -o $@ $^

libdrcgame.so: drcgame_lib.c ../core/gg.c ../core/z80.c ../drc/drc.c
	$(CC) $(CFLAGS) -shared -fPIC -o $@ $^

drctest: libdrctest.so
	python3 drctest.py ./libdrctest.so 3000

needcheck: libdrctest.so
	python3 drctest.py ./libdrctest.so 3000 11 --need
	python3 drctest.py ./libdrctest.so 0 1 --scan 200000

drcgame: libdrcgame.so
	python3 drcgame.py ./libdrcgame.so "$(ROM)" 1500

drcsys: libdrcsys.so
	python3 drcsys.py ./libdrcsys.so "$(ROM)" 600 drcsys "100:80,110:00,300:80,310:00" 100

# smsswan (the Master System plugin, -DGGSWAN_SMS): the same tools
sms: ggtest_sms wssim_sms libdrcsys_sms.so

ggtest_sms: host_main.c ../core/gg.c ../core/z80.c
	$(CC) $(CFLAGS) -DGGSWAN_SMS -o $@ $^

wssim_sms: wssim.c wssim_drcst.c ../ws/main.c ../core/gg.c ../core/z80.c
	$(CC) $(CFLAGS) -DGGSWAN_SMS -DGGSWAN_HOST -DGGSWAN_HOST_VISIBLE= -I. -I../core -I../ws -o $@ $^

libdrcsys_sms.so: drcsys.c ../ws/main.c ../ws/drc_rt.c ../drc/drc.c ../core/gg.c ../core/z80.c
	$(CC) $(CFLAGS) -shared -fPIC -DGGSWAN_SMS -DGGSWAN_HOST -DGGSWAN_HOST_VISIBLE= -I. -I../core -I../ws -o $@ $^

# sgswan (the SG-1000 plugin, -DGGSWAN_SG1000): the machine with a
# reference renderer of the TMS9918A (see ../SG1000.md), and a test ROM
sg: sgtest wssim_sg libdrcsys_sg.so

sgtest: sg_main.c sg_ref.h ../core/gg.c ../core/sg_vdp.c ../core/z80.c
	$(CC) $(CFLAGS) -DGGSWAN_SG1000 -o $@ $(filter %.c,$^)

wssim_sg: wssim.c wssim_drcst.c sg_ref.h ../ws/main.c ../ws/sg_video.inc ../core/gg.c ../core/sg_vdp.c ../core/z80.c
	$(CC) $(CFLAGS) -DGGSWAN_SG1000 -DGGSWAN_HOST -DGGSWAN_HOST_VISIBLE= -I. -I../core -I../ws -o $@ $(filter %.c,$^)

libdrcsys_sg.so: drcsys.c sg_ref.h ../ws/main.c ../ws/sg_video.inc ../ws/drc_rt.c ../drc/drc.c ../core/gg.c ../core/sg_vdp.c ../core/z80.c
	$(CC) $(CFLAGS) -shared -fPIC -DGGSWAN_SG1000 -DGGSWAN_HOST -DGGSWAN_HOST_VISIBLE= -I. -I../core -I../ws -o $@ $(filter %.c,$^)

# cvswan (the ColecoVision plugin, -DGGSWAN_COLECO on top of -DGGSWAN_SG1000):
# ./cvtest game.col 600 out: with the built-in BIOS (core/cv_bios.asm,
# made by mkcvbios.py); CV_BIOS=coleco.rom ./cvtest ...: with that one
cv: cvtest wssim_cv libdrcsys_cv.so

cvtest: sg_main.c sg_ref.h ../core/cv_bios.h ../core/gg.c ../core/sg_vdp.c ../core/z80.c
	$(CC) $(CFLAGS) -DGGSWAN_SG1000 -DGGSWAN_COLECO -o $@ $(filter %.c,$^)

# ./wssim_cv game.col 600 out [keys]: cvswan's WonderSwan side (main.c,
# sg_video.inc) against the reference renderer, with the built-in BIOS;
# the keypad's keys as 1000h + key * 100h (100:1100,110:0 is key 1 at
# frame 100); GGSWAN_SQUEEZE=1 for the whole picture
wssim_cv: wssim.c wssim_drcst.c sg_ref.h ../core/cv_bios.h ../ws/main.c ../ws/sg_video.inc ../core/gg.c ../core/sg_vdp.c ../core/z80.c
	$(CC) $(CFLAGS) -DGGSWAN_SG1000 -DGGSWAN_COLECO -DGGSWAN_HOST -DGGSWAN_HOST_VISIBLE= -I. -I../core -I../ws -o $@ $(filter %.c,$^)

libdrcsys_cv.so: drcsys.c sg_ref.h ../core/cv_bios.h ../ws/main.c ../ws/sg_video.inc ../ws/cv_hle.inc ../ws/drc_rt.c ../drc/drc.c ../core/gg.c ../core/sg_vdp.c ../core/z80.c
	$(CC) $(CFLAGS) -shared -fPIC -DGGSWAN_SG1000 -DGGSWAN_COLECO -DGGSWAN_HOST -DGGSWAN_HOST_VISIBLE= -I. -I../core -I../ws -o $@ $(filter %.c,$^)

# sfswan (the SF-7000, -DGGSWAN_SF7000 on top of -DGGSWAN_SG1000): the
# machine with its disk, the built-in IPL, keys typed from SF_TYPE
sftest: sg_main.c sf_host.h sg_ref.h ../core/gg.c ../core/sg_vdp.c ../core/sf7000.c ../core/sf7000.h ../core/sf_ipl.h ../core/z80.c
	$(CC) $(CFLAGS) -DGGSWAN_SG1000 -DGGSWAN_SF7000 -o $@ sg_main.c ../core/gg.c ../core/sg_vdp.c ../core/sf7000.c ../core/z80.c

# wssim_sf: sfswan's WonderSwan side (main.c, sg_video.inc) against the
# reference renderer, the disk started with the built-in IPL
wssim_sf: wssim.c wssim_drcst.c sf_host.h sg_ref.h ../ws/main.c ../ws/sg_video.inc ../core/gg.c ../core/sg_vdp.c ../core/sf7000.c ../core/z80.c
	$(CC) $(CFLAGS) -DGGSWAN_SG1000 -DGGSWAN_SF7000 -DGGSWAN_HOST -DGGSWAN_HOST_VISIBLE= -I. -I../core -I../ws -o $@ $(filter %.c,$^)

libdrcsys_sf.so: drcsys.c sf_host.h sg_ref.h ../ws/main.c ../ws/sg_video.inc ../ws/drc_rt.c ../drc/drc.c ../core/gg.c ../core/sg_vdp.c ../core/sf7000.c ../core/z80.c
	$(CC) $(CFLAGS) -shared -fPIC -DGGSWAN_SG1000 -DGGSWAN_SF7000 -DGGSWAN_HOST -DGGSWAN_HOST_VISIBLE= -I. -I../core -I../ws -o $@ $(filter %.c,$^)

# msxswan (MSX1 with C-BIOS, -DGGSWAN_MSX on top of -DGGSWAN_SG1000):
# ./msxtest game.mx1 300 out (or "none" to boot the built-in C-BIOS logo)
msx: msxtest wssim_msx libdrcsys_msx.so

msxtest: sg_main.c sg_ref.h ../core/msx.h ../core/msx_bios.h ../core/gg.c ../core/sg_vdp.c ../core/msx.c ../core/z80.c
	$(CC) $(CFLAGS) -DGGSWAN_SG1000 -DGGSWAN_MSX $(MSX_OPT_FLAGS) -o $@ $(filter %.c,$^)

wssim_msx: wssim.c wssim_drcst.c sg_ref.h ../ws/msx_cache.h ../core/msx.h ../core/msx_bios.h ../ws/main.c ../ws/sg_video.inc ../core/gg.c ../core/sg_vdp.c ../core/msx.c ../core/z80.c
	$(CC) $(CFLAGS) -DGGSWAN_SG1000 -DGGSWAN_MSX $(MSX_OPT_FLAGS) -DGGSWAN_HOST -DGGSWAN_HOST_VISIBLE= -I. -I../core -I../ws -o $@ $(filter %.c,$^)

libdrcsys_msx.so: drcsys.c sg_ref.h msx_validate.h ../ws/msx_ram_slice.inc ../ws/msx_loop_slice.inc ../drc/msx_io_fast.h ../drc/msx_link_fast.h ../ws/msx_cache.h ../ws/msx_bulk.h ../ws/msx_fill_slice.inc ../ws/msx_copy_slice.inc ../core/msx.h ../core/msx_bios.h ../ws/main.c ../ws/sg_video.inc ../ws/drc_rt.c ../drc/drc.c ../core/gg.c ../core/sg_vdp.c ../core/msx.c ../core/z80.c ../ws/msx_hle.inc
	$(CC) $(CFLAGS) -shared -fPIC -DGGSWAN_SG1000 -DGGSWAN_MSX $(MSX_OPT_FLAGS) -DGGSWAN_HOST -DGGSWAN_HOST_VISIBLE= -I. -I../core -I../ws -o $@ $(filter %.c,$^)

sf_unit: sf_unit.c ../core/gg.c ../core/sg_vdp.c ../core/sf7000.c ../core/sf7000.h ../core/sf_ipl.h ../core/z80.c
	$(CC) $(CFLAGS) -DGGSWAN_SG1000 -DGGSWAN_SF7000 -o $@ sf_unit.c ../core/gg.c ../core/sg_vdp.c ../core/sf7000.c ../core/z80.c

# make sfcheck DISK=a_system_disk.sf: the parts one by one, then the disk
# started: the IPL, its loader, Disk BASIC, FILES typed
sfcheck: sf_unit sftest
	./sf_unit $(DISK)
	SF_TYPE='500:FILES\n' ./sftest $(DISK) 900 sfcheck "" 0 | grep -A16 "Ready"

# (and, patch 518, the status' sprite bits: worked out for a program that
# keeps the status or looks at it, not for one that drops it)
sgcheck: sgtest
	for m in g1 g2 mc text; do python3 mksgtest.py sgtest_$$m.sg $$m && ./sgtest sgtest_$$m.sg 120 sgtest_$$m "" 0 || exit 1; done
	./sgtest sgtest_g1.sg 120 sgtest_g1 "" 0 | grep "sprite bits: worked out"
	python3 mksgtest.py sgtest_look.sg g1 look && ./sgtest sgtest_look.sg 120 sgtest_look "" 0 | grep "sprite bits: worked out"
	python3 mksgtest.py sgtest_drop.sg g1 drop && ./sgtest sgtest_drop.sg 120 sgtest_drop "" 0 | grep "sprite bits: not worked out"

sgstattest: sgstattest.c ../core/sg_stat.inc ../core/z80.c
	$(CC) $(CFLAGS) -o $@ sgstattest.c ../core/z80.c

sgstatcheck: sgstattest
	./sgstattest 2000000

clean:
	rm -f ggtest wssim libztest.so libdrctest.so libdrcgame.so libdrcsys.so *.ppm
	rm -f ggtest_sms wssim_sms libdrcsys_sms.so sgtest sgstattest wssim_sg libdrcsys_sg.so sgtest_*.sg cvtest libdrcsys_cv.so sftest wssim_sf libdrcsys_sf.so sf_unit sfcheck_last.ppm msxtest wssim_msx libdrcsys_msx.so msxtest_*.mx1

.PHONY: all sms sg cv msx sgcheck sfcheck ztest drctest needcheck drcgame drcsys clean

libdrcsys.so: drcsys.c ../ws/main.c ../ws/drc_rt.c ../drc/drc.c ../core/gg.c ../core/z80.c
	$(CC) $(CFLAGS) -shared -fPIC -DGGSWAN_HOST -DGGSWAN_HOST_VISIBLE= -I. -I../core -I../ws -o $@ $^
