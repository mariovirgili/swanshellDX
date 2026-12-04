# C-BIOS for msxswan

msxswan (PLUG_MSX.BIN) reads its MSX1 BIOS from the card since patch 359,
no longer built in: `/NILESWAN/cbios_main_msx1.rom` (32 KiB, needed) and
`/NILESWAN/cbios_logo_msx1.rom` (16 KiB, the logo at the start; optional).
A user's own `/NILESWAN/MSX.ROM` (32 KiB) is taken first, as before.

These are C-BIOS 0.33's ROMs as released (https://cbios.github.io/),
unchanged: the plugin makes the start-up pause one frame in memory, and
finds C-BIOS's RAM test by its bytes. `make` copies them to
`dist/NILESWAN`. C-BIOS is under the 2-clause BSD license
(`LICENSE.cbios`, C-BIOS's own `doc/cbios.txt`; copied to
`dist/NILESWAN/license/cbios`).

`core/msx_bios.h` (C-BIOS 0.32, made by `host/mkmsxbios.py`) is the PC
tools' copy only (drcsys, wssim, msxtest).
