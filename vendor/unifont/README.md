# GNU Unifont BMP bitmap data

`unifont_bmp.bin` is a dense BMP (U+0000..U+FFFF) bitmap table derived from
**GNU Unifont 18.0.02**, downloaded from:

- https://ftp.gnu.org/gnu/unifont/unifont-18.0.02/unifont_all-18.0.02.hex.gz
- downloaded SHA-256: `cc1e389bb3a473f7b0edca4356e5b04db5d96a997140898e35d88a49c5a4f476`
- generated data SHA-256: `4dfc1aa369fc44bdf734608c965309860b5f81c2ec96045001e1157a11bbbf4f`

For each BMP code point the binary stores sixteen big-endian 16-bit rows (32
bytes): narrow 8x16 glyphs are placed in the left eight columns. It was
generated with `tools/make_unifont_bmp.py`. The font data is embedded by
`build.py` into the NES executable so the ROM browser needs no system font,
FreeType, or locale configuration.

The compiled fonts are licensed under the **SIL Open Font License 1.1** and
the GNU GPL terms with the GNU font embedding exception; see `LICENSE.txt`
(saved from https://unifoundry.com/LICENSE.txt).
