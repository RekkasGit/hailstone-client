# DBC tables

DBC files are the 3.3.5-era client's data tables, in its archives under `DBFilesClient\`
([m2-models.md](../m2-models.md)). Hailstone reads them ([src/assets/dbc/dbc.h](../../src/assets/dbc/dbc.h)) for the M2
extension: the item tables that give an Item.dbc row's model, texture and glows ([m2-models.md](../m2-models.md) "Item
models").

Sources: the community's DBC documentation, as format knowledge only ([THIRD_PARTY.md](../../THIRD_PARTY.md)), and
a reconstruction of the 3.3.5a client's table records (reference only, no code copied), checked against the tables of
a 3.3.5-era data folder.

## Layout

All numbers are little-endian. A 20-byte header, then the records, then the strings.

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | magic `WDBC` |
| 4 | 4 | rows |
| 8 | 4 | fields a row |
| 12 | 4 | record size, bytes (at least 4 a field) |
| 16 | 4 | string block size, bytes |
| 20 | rows x record size | the records |
| ... | string block size | the strings, each ended by a NUL; the block starts with an empty one |

The file's size is exactly the header, the records and the block. Every field is 4 bytes: a whole number, a float
or a string's offset in the block, as the table's record says. The client opens each table by name, whole, from the
first archive that has it (`WowClientDB_Common<T>::Load`); a later patch replaces a table, never merges into it.

Hailstone refuses a file that is not `WDBC`, whose records are narrower than their fields, or whose sizes do not
match the file. A field past the record, or a string offset past the block, reads as 0 or empty. A table's first
field is its id; the last row of an id given twice is the one found by it.

## The item tables

| Table | Fields read |
|---|---|
| `Item.dbc` (8 fields) | 0 id, 1 class, 2 subclass, 5 display (ItemDisplayInfo id), 6 inventory type |
| `ItemDisplayInfo.dbc` (25) | 0 id, 1 first model name, 3 first model texture, 23 item visual (ItemVisuals id) |
| `ItemVisuals.dbc` (6) | 0 id, 1 to 5 the slots' ItemVisualEffects ids |
| `ItemVisualEffects.dbc` (2) | 0 id, 1 the model's name |

Held inventory types (the client's `INVENTORY_TYPES`): 13 one-hand, 14 shield, 15 ranged, 17 two-hand, 21 main hand,
22 off hand, 23 held in the off hand, 25 thrown, 26 ranged (right).

A held item's model is `Item\ObjectComponents\Weapon\` (`Shield\` for a shield) and the display's model name, its
texture the same folder, the display's texture name and `.blp` (`CCharacterComponent::AddHandItem`). The tables name
models `.mdx` or `.mdl`; the client loads the `.m2` of that name (`CM2Cache::CreateShared`). An item visual's slot
`i` is put on the item model's attachment `i`, and left out when the model has none
(`CCharacterComponent::ComponentUtilAddItemVisual`, `CM2Model::AttachToParent`).
