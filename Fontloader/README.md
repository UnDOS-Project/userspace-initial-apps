# Font Loader (F02)

`/System/fontload.elf /absolute/font.ttf` reads a file and uploads a normalized
UFT1 resource in chunks of at most 4096 bytes. It performs shared structural
validation before upload. A successful run reports **registered (rendering
unavailable)** and closes its private face. This form does not publish a
system font.

`/System/fontload.elf /absolute/regular.ttf /absolute/bold.ttf ppem` uploads both
faces and calls `SetSystemFont` with the TrueType backend (ppem 1 to 256), then
closes its handles. The kernel retains the published faces. A failed
publication leaves the active font unchanged. Init can instead select the
built-in bitmap backend directly through the same publication syscall.
Acquired font objects retain a generation snapshot for metrics, measurement,
and drawing. USER chrome, SDK controls, and migrated applications derive
text-dependent geometry from those metrics and measured runs.

PCF fixed-strike bitmap fonts are supported with
`/System/fontload.elf /absolute/regular.pcf /absolute/bold.pcf ppem --pcf`.
Each path is independently decoded, validated, and uploaded; the explicit
regular and bold paths may name the same file. No bold face is synthesized.
PCF resources are decoded into UFB1 bitmap masks. The requested ppem must
exactly match each file's `PIXEL_SIZE` strike; fonts are never scaled, and a
mismatch rejects publication without replacing the active font. The configured
`SizePx` directly selects the PCF strike in pixels (1–256), so any supported
strike size is selectable without point-size rounding. For example,
`SizePx=30` selects a 30-ppem strike. TrueType continues to use `SizePt` and
the fixed 96-DPI conversion `ppem = (SizePt * 96 + 36) / 72`.

Font replacement prepares metrics and chrome geometry before USER commits a
new generation. USER rejects a candidate with `OutOfRange` if cumulative
coordinate shifts would exceed its signed 16-bit window-coordinate range;
the previous font and geometry remain active. Oversized menus and other
scrollable content retain their measured dimensions and use the actual
viewport for clipping and keyboard visibility.

Normal init startup reads `/System/FONTS.INI`. `Backend=truetype` selects
scalable regular and bold paths; `Backend=pcf` selects fixed-strike bitmap
paths. TrueType uses an integer point size converted at fixed 96 DPI; the
shipped 11-point setting maps to 15 ppem. PCF uses a direct integer pixel
size. `Backend=bitmap` selects the built-in face without loading files.
Missing, unreadable, or invalid configuration and failed publication stop
desktop startup with a serial diagnostic.

If a configured regular or bold font file is absent (`NOT_FOUND`), or a kernel
Begin/Append/Commit upload returns `OUT_OF_MEMORY`, Fontloader closes partial
uploads and registered faces before reporting its classified exit code. Init
logs the reason, publishes the existing fixed bitmap default, and continues
only after publication succeeds. Malformed fonts, other open/read/upload
errors, failed cleanup, and userland allocation failures remain fatal. Exit
codes are 0 (success), 1 (fatal), 2 (configured file absent), and 3 (kernel
upload OOM). This safe fallback does not guarantee desktop readiness at 8 MiB;
other memory limits remain independent.

`FONTS.INI` uses one `[Fonts]` section and a required `Backend` key. The value
is `bitmap`, `truetype`, or `pcf`. The bitmap backend accepts no face paths or
point size. Both font-file backends require one `Regular` and `Bold` key.
TrueType requires `SizePt` (1–192); PCF requires `SizePx` (1–256). These
backend-specific keys cannot be combined or substituted. Paths must be
absolute and 1–255 ASCII bytes. Quote a path when it contains spaces; escapes
and inline comments are not supported. The file must be ASCII, have no
byte-order mark or NUL, and contain at most 1023 bytes. The parser rejects
duplicate or unknown sections and keys. TrueType uses integer rounding:
`ppem = (SizePt * 96 + 36) / 72`; PCF's ppem is exactly `SizePx`.

The PCF decoder requires bitmap, metrics, properties, and encoding tables. It
accepts standard and compressed metrics, validates offsets, row padding, and
byte/bit order, and supports `ISO10646-1` and `ISO8859-1`; other encodings or
unsupported format flags are rejected. `PIXEL_SIZE` is required and must be
1–256. `FONT_ASCENT` and `FONT_DESCENT` must either both be present or both be
absent; when absent, line extents are derived from glyph metrics. Fixed strikes
are limited to 2048 pixels per side, and each normalized glyph mask is limited
to 64 KiB. PCF's default character is preserved and used for unmapped Unicode
lookups; an explicit encoding to glyph zero remains distinct from a missing
mapping. `FallbackBitmapForUnmapped` tests actual cmap membership, so an
unmapped codepoint uses the built-in bitmap even if PCF resolves it through a
nonzero default character. Signed per-glyph ascent and descent are retained
when their sum yields a valid nonnegative bitmap height; negative horizontal
advances are unsupported. PCF's row/column encoding is limited to the Unicode
BMP; supplementary planes are not representable by the supported PCF encoding
tables.

To load the packaged font pair and show the SDK text preview, run:

```text
/System/fontload.elf --preview
```

This loads the packaged font pair at 12 ppem. Preview is an independent
manual command; it does not read
`/System/FONTS.INI`.

`/System/fontload.elf --set-default ppem` publishes the packaged regular and
bold faces at the requested ppem, then exits without opening the
preview. Use the explicit-path form when you need other faces.
`/System/fontload.elf ppem` is a short form for the same packaged-font
operation.

The optional preview draws regular, bold, and transparent text through the
unified GUI font object. Blue rules show measured text widths. Escape or
closing the preview exits the loader. Omit `--preview` to publish the font and
exit without opening a window.

`fontdecode` is the reusable freestanding decoder. `decode(Bytes, vector&)`
returns an explicit `DecodeError` and clears output on failure. Input must not
alias output. It accepts standalone static TrueType SFNT version 1 or `true`,
with required `head`, `hhea`, `hmtx`, `maxp` 1.0, `loca`, `glyf`, and Unicode
`cmap` format 4 or 12. It chooses one Unicode subtable, preferring format 12,
then Windows Unicode over platform 0; it does not merge different subtables.
Coordinates, contour numbering, point attachment, signed transforms, metrics,
CVT and original program bytes are retained. Composite graphs are checked for
cycles, depth, work and expanded point/contour budgets.
Zero-contour glyphs may have only a glyph header, or an instruction-length
field and optional instructions. Both forms retain their advance and bearing;
an incomplete instruction-length field or truncated program is rejected.

Collections, CFF/CFF2, variable, bitmap and color outline tables are explicitly
rejected. Unsupported-only cmaps are rejected. Strict table overlap, length,
alignment and zero glyph-padding checks can reject noncanonical font files.
SFNT checksums and name/layout tables are not identity or execution trust.
`gasp`, kerning, shaping and other rendering policy are not exported in UFT1;
F02 only registers outlines and programs and makes no rendering-policy claim.
Style comes from `head.macStyle` and `post.isFixedPitch`; weight comes from
`OS/2.usWeightClass` or defaults to 400 when OS/2 is absent.

All declared wire-format limits apply, including 4 MiB input, 8 MiB output and
4096 glyphs. Intermediate section storage is bounded by the output budget.
No exceptions or hosted runtime are required. Its `GrowableArray` storage
uses the CRT heap (`crt_realloc`/`crt_free`); the application reports
allocation failure and terminates rather than throwing or continuing with a
null allocation. Bytecode is preserved, not semantically validated or executed.

Hosted tests use synthetic SFNT binaries and the three pinned OFL-licensed
fonts in `Tests/Hosted/fixtures/fonts/`. The corpus tests check decoding,
independent UFT1 validation, glyph counts, weights, and program lengths.
No third-party font engine is used. Decoder validation alone does not execute
instructions or render glyphs; separate hosted font tests cover those paths.

### Bounded startup checks

Use the Release image workflow and QEMU wrappers in `Docs/Development.md`.
Run `Tools/progman-smoke.py` scenarios sequentially because they use writable
image state. Set `UNDOS_IMAGE_DIR` to each prepared image and use `--vga cirrus`.

- `font-config-bitmap`: image configuration selects the bitmap backend.
- `font-config-missing-face`: the configured regular path names an absent file.
- `font-config-missing-bold`: regular names a valid font and bold names an
  absent file; the check requires regular-face closure before bitmap fallback.
- `font-config-malformed`: the configured regular file contains invalid font
  data; the check requires fatal startup and no bitmap fallback.
- `font-upload-oom-safe`: use the normal TrueType image with
  `UNDOS_QEMU_MEMORY=8`; the check requires upload OOM, logged bitmap selection,
  and no null-write panic during the bounded observation. It does not verify
  the full 8 MiB desktop workload.

Use `UNDOS_QEMU_MEMORY=32` for the other scenarios. A scenario requires its
stated image input; it does not rewrite the configuration or font files.
