GBBEZEL.BIN - the border of the Game Boy plugin (gbswan, patch 391)

Copy GBBEZEL.BIN to /NILESWAN on the card. The plugin then fills the two
black columns at the sides of the Game Boy's picture with it: a dark grey
frame with a red LED and BATTERY on the left. START + Y3 (Y down) >
VIDEO > BORDER switches between BEZEL and BLACK (NONE: no file found).

gbbezel.png is its source, 224x144: only the two 32-pixel side columns
are used. To make your own, draw a 224x144 picture and run

    python3 tools/gb_bezel.py my_border.png GBBEZEL.BIN --preview check.png

Limits (the plugin draws the border with WonderSwan tiles, at no cost a
frame): at most 103 different 8x8 tiles, 6 palettes of 4 colors, 12-bit
colors. The tool reduces the colors to fit and says when a picture has
too much detail.
