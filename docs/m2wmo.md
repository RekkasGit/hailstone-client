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
| Static M2 models ([formats/m2.md](formats/m2.md)), versions 264 and 272: in place of zone objects, and added | done |
| WMO models | next |
| Animated M2, weapons and shields, characters | later |

## Settings

In `hailstone.ini`. Both keys are shared by every character.

| Key | Value |
|---|---|
| `assets.mpq` | The archive folder: one holding a `Data` folder of archives, or holding the archives itself. Empty: none. |
| `assets.mpq_locale` | The locale folder to search (`enUS`, `deDE` ...). Empty: `enUS` when there is one, else the first. |

Setting the folder opens nothing. The archives open the first time a model asks for them, so a client without models
from them starts as before.

## Models in zones

In the texture pack's `models/<zone>/` folder (the folder `display.texture_folder`, or the viewer's `--textures`,
chooses; folder and file names in any case), beside the `.glb` replacements ([graphics.md](graphics.md) "Model
overrides"):

- **`<object>.m2`**, with its `<object>00.skin` beside it: drawn in place of the zone object of that name
  (`TREE1_ACTORDEF` or `TREE1`), as a `.glb` is.
- **`<object>.m2ref`**: a few `key = value` lines, `#` starting a comment, drawn in place of that object:

  ```
  model = World\Azeroth\Elwynn\PassiveDoodads\Trees\CanopylessTree01.m2   # a name in the archive folder (assets.mpq)
  # or: file = tree.m2                                                   # an .m2 beside the .m2ref
  scale = 1      # the model's units times this; 1 when not given
  turn = 90      # degrees about the up axis, counter-clockwise seen from above; 0 when not given
  texture = Item\ObjectComponents\Weapon\Sword01Blue.blp   # fills the replaceable texture slots (an item's or a
                                                         # creature's skin), which are left out without it
  ```
- **`placements.txt`**: objects added to the zone, one a line, `#` starting a comment:

  ```
  # model file      x      y     z   [turn [scale]]
  tree.m2ref        760   -70    0
  lamppost.m2ref    690   -25    0    90
  barrel.glb        680    12    0    45   1.5
  ```

  The model file is an `.m2`, `.m2ref` or `.glb` of the same folder. x, y and z are the zone's frame: the three
  numbers `/loc` prints, in its order (the frame the zone's own objects are placed in, `game::door_transform`).
  turn is in degrees, counter-clockwise seen from above. Each model file is loaded once and drawn at each of its
  places. An added object is drawn only: nothing collides with it.

A model's units are its own: scale sets its size in the zone. The models of a 3.3.5-era data folder are in yards. Its
trees at scale 3 stand well over the zone's own (docs/unknowns.md); authors choose the scale for each model.

### Textures

An M2's textures are named by file (`World\...\Tree.blp`). When a zone loads, the extension gives it each BLP its
drawn objects name, from the archive folder, or else from a file of that name (without its folders) in the zone's
models folder. A texture pack's replacement of the same name still comes first, as for any texture. A loose `.m2`
can therefore ship with its `.blp` files beside it.

### What is drawn

The static mesh, a part a batch. Layers drawn over others, replaceable textures and the modulate blends are left
out ([formats/m2.md](formats/m2.md) "What is drawn"). What is left out is logged when the model loads. A model left
with nothing to draw, such as a character model whose skin comes from the game's tables, is not used.

## Looking inside

`mpqdump` (built with the extension) lists, finds and extracts files:

```
mpqdump PATH                      an archive: its version and table sizes; a folder: its archives in search order
mpqdump PATH list                 the names the archives' listfiles give
mpqdump PATH check                reads every listed file of every archive; counts what reads and what is refused, by why
mpqdump PATH find NAME            which archive NAME is read from
mpqdump PATH extract NAME [OUT]   writes the file to OUT, or to its own name here
mpqdump PATH texture NAME [OUT.png]  decodes a texture (BLP, DDS ...): its format, and its first level as a PNG
mpqdump PATH model NAME [OUT.glb]    reads an M2 and its skin: the static mesh, what is left out, how its faces
                                     wind; with OUT.glb the mesh as a binary glTF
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

With `HAILSTONE_MPQ_DIR=<folder>` set, `hailstone_tests` runs three more tests, and without it all three pass and
check nothing:

- `-tc="MPQ archive set: a real folder*"` reads up to 400 each of the folder's `.m2`, `.skin`, `.wmo` and `.blp`
  files through the search order and checks each format's magic.
- `-tc="BLP: every BLP*"` decodes every BLP file the folder lists, and names one file of each kind it finds.
- `-tc="M2: a real archive*"` reads every M2 the folder lists with its skin, gives its static mesh, and counts what
  is refused (by why and version) and why batches are left out. `HAILSTONE_M2_SAMPLE=<n>` reads n of them.

The M2s of the three folders, all read in 6, 11 and 30 seconds:

| Folder | Models | Static meshes | Every batch left out | Refused |
|---|---|---|---|---|
| 3.3.5-era data folder | 22,112 (all version 264) | 13,911 | 8,201 | none |
| 10 patch archives | 3,945 (1 of version 272) | 3,427 | 503 | 1: its skin does not fit it |
| 59 patch archives | 29,948 (9 of version 272) | 14,027 | 14,955 | 12: 6 of version 256, 1 of 263, 2 chunked, 3 skins that do not fit |

In the zone viewer (`qeynos2`, with a data folder of its own and a test pack), M2 models drew in place of the zone's
trees and at the places `placements.txt` gives, textured from the archive folder, standing on the ground where
their places put them.
