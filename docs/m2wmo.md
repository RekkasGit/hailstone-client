# M2 and WMO models

The `m2wmo` extension ([extensions.md](extensions.md)) is for models in the M2 and WMO formats, read from a folder of
MPQ archives ([formats/mpq.md](formats/mpq.md)). The folder may be another game's data folder the player owns, or
archives of freely licensed models made with any MPQ tool. Hailstone ships no models. It reads the folder and never
writes there. Like the glTF model overrides ([graphics.md](graphics.md) "Model overrides"), this changes the look
only: collision, picking and every game rule keep the zone's own meshes.

It is built in unless CMake is given `-DHAILSTONE_M2WMO=OFF`. It needs bzip2, which CMake fetches (version 1.0.8).

## Status

| Part | State |
|---|---|
| MPQ archives: reading, and a folder's search order | done |
| BLP textures ([formats/blp.md](formats/blp.md)), decoded wherever a texture is | done |
| M2 static models as zone objects | next |
| WMO models | later |
| Animated M2, weapons and shields, characters | later |

## Settings

In `hailstone.ini`. Both keys are shared by every character.

| Key | Value |
|---|---|
| `assets.mpq` | The archive folder: one holding a `Data` folder of archives, or holding the archives itself. Empty: none. |
| `assets.mpq_locale` | The locale folder to search (`enUS`, `deDE` ...). Empty: `enUS` when there is one, else the first. |

Setting the folder opens nothing. The archives open the first time a model asks for them, so a client without models
from them starts as before.

## Looking inside

`mpqdump` (built with the extension) lists, finds and extracts files:

```
mpqdump PATH                      an archive: its version and table sizes; a folder: its archives in search order
mpqdump PATH list                 the names the archives' listfiles give
mpqdump PATH check                reads every listed file of every archive; counts what reads and what is refused, by why
mpqdump PATH find NAME            which archive NAME is read from
mpqdump PATH extract NAME [OUT]   writes the file to OUT, or to its own name here
mpqdump PATH texture NAME [OUT.png]  decodes a texture (BLP, DDS ...): its format, and its first level as a PNG
mpqdump --locale deDE PATH ...    a folder's other locale
```

It writes only the file it is asked to extract, where it is told to.

## Checked against

A 3.3.5-era data folder of 18 archives (17 GB; `patch.MPQ` is past 4 GiB, so the hi-block table is used). `mpqdump
check` reads all 234,904 listed files (and finds 4,911 delete markers), about 27 GB unpacked, in about 90 seconds on
one thread, and refuses none. One archive there stores its files in smaller sectors than its header says
(formats/mpq.md "Sector size").

Two folders of patch archives made with MPQ tools, of header versions 1 and 2, several past 2 GiB: one of 10 archives,
where `mpqdump check` reads all 51,463 files, and one of 59, where it reads all 348,446 (and 4,883 delete markers).
Neither has a file it refuses.

Every one of the first folder's 106,831 BLP files decodes. By kind: 49,154 DXT1, 7,813 DXT3, 13,278 DXT5, 10,994
palettized without alpha, 880 with 1-bit, 90 with 4-bit and 24,619 with 8-bit alpha, and 3 BGRA.

With `HAILSTONE_MPQ_DIR=<folder>` set, `hailstone_tests` runs two more tests, and without it both pass and check
nothing:

- `-tc="MPQ archive set: a real folder*"` reads up to 400 each of the folder's `.m2`, `.skin`, `.wmo` and `.blp`
  files through the search order and checks each format's magic.
- `-tc="BLP: every BLP*"` decodes every BLP file the folder lists, and names one file of each kind it finds.
