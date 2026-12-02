#pragma once

// Hailstone (Spell Slot Details, the QoL tab): the colours of the extra lines in the Spell Info window, the spell
// books and the item window, as STML. One colour, one meaning, soft enough for long lists on a black background:
// teal labels ("Slot 1:", "Range:"), gold numbers in a slot, a green duration and pale yellow landing and wear-off
// messages. Values beside a label stay white. The original has no such colours; with the switch off none are added.

#include <cstdint>
#include <string>
#include <string_view>

namespace hailstone::game {

// The colours, as 0xAARRGGBB: `ff` (opaque; STML ignores the alpha), then the web colour's six hex digits.
//
//   Constant             Value         Web hex   Colour       Used for
//   kSlotLabelColor      0xff6fc8c8    #6FC8C8   soft teal    labels ("Slot 1:", "Range:", "Effect:", "Bane:")
//   kSlotNumberColor     0xffe6c86e    #E6C86E   gold         the numbers in an effect slot line
//   kSlotDurationColor   0xff8fd18f    #8FD18F   soft green   the duration
//   kSlotMessageColor    0xffede3a6    #EDE3A6   pale yellow  "Cast on you", "Cast on others", "Wears off"
//
// To pick another colour:
//   1. Open any colour picker (a browser search for "color picker", GIMP, Krita, or the swatch VS Code shows beside
//      a #RRGGBB in a CSS file) and copy its six hex digits, e.g. #7FD4E0.
//   2. Put 0xff in front: 0xff7fd4e0.
//   3. On the black window background, keep to light, slightly muted tones (each of R, G and B about 70..F0, not pure
//      FF/00 mixes such as #00FF00, which glare). Check it in a contrast checker (e.g. WebAIM's) against #000000 and
//      aim for 7:1 or better; all four above pass.
//   4. Update the same hex in the "Spell Slot Details: teal labels..." case in tests/item_display_test.cpp and the
//      list in docs/mechanics.md.
inline constexpr std::uint32_t kSlotLabelColor = 0xff6fc8c8;   // soft teal
inline constexpr std::uint32_t kSlotNumberColor = 0xffe6c86e;  // gold
inline constexpr std::uint32_t kSlotDurationColor = 0xff8fd18f; // soft green
inline constexpr std::uint32_t kSlotMessageColor = 0xffede3a6;  // pale yellow

// `stml` (already escaped) in <C "#RRGGBB">...</C>.
std::string stml_colored(std::uint32_t argb, std::string_view stml);

// An escaped effect slot line ("Slot 1: Increase Fire Resist by 20"): the "Slot N:" label in teal and each number
// (a sign, digits, a decimal part, a trailing %) in gold. Numbers inside a word ("L65"), an entity or a tag stay.
std::string stml_slot_line(std::string_view stml);

// A line that opens with a label ("Effect: ...", "Recast Time: ...", "Bane: ..."): the label, up to and with its
// colon, in teal. Only a short label of letters, digits, spaces, '/' and '-' counts; otherwise the line as it is.
std::string stml_leading_label(std::string_view stml);

// "<label> <value>": the label (ending in its colon) in `label_color`, the value (escaped) in `value_color`, or
// plain when that is 0.
std::string stml_label_line(std::string_view label, std::string_view value, std::uint32_t value_color = 0,
                            std::uint32_t label_color = kSlotLabelColor);

} // namespace hailstone::game
