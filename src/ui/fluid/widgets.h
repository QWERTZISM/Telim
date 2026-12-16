// Telim Fluid widgets — the shared components from DESIGN_SYSTEM.md:
// rail nav item, list tab bar, section labels, chat rows. They are drawn
// with CUI v1.5.0 primitives only and take plain data (no dependency on
// Telim's store), so the screens stay thin adapters over the live store.

#pragma once

#include <cstddef>

#include <cui/cui.h>

namespace fluid {

// Rail nav item (DESIGN_SYSTEM.md: 60x57, icon + 10px label, active tint
// + 3px edge indicator, unread badge). The item is railW-4 wide (72px at
// the 76px rail, not the spec's 60) so the label and the badge fit side
// by side without truncating ("Personal", "Channels").
// 76px the item shows icon + label + badge; on the compact rail (<76px)
// it is icon-only (the tooltip carries the label). Returns true when clicked.
// `packIcon` is the Fluid pack id (raster icon); `cuiFallback` is the CUI
// glyph drawn when the pack art is unavailable.
bool fluid_rail_item(cui_ctx *ui, const char *packIcon, const char *cuiFallback,
                     const char *label, int badge, bool active, float railW);

// Tab bar (All / Unread / Groups / Channels, 28-32 high). Returns the
// clicked tab index, or -1 when nothing was clicked.
int fluid_tab_bar(cui_ctx *ui, const char *const *tabs, int count, int active);

// Small-caps section label ("PINNED", "RECENT").
void fluid_section_label(cui_ctx *ui, const char *label);

// Chat row (68px comfortable, 56px compact; avatar 44 / 36). `status`
// is the presence string ("online" draws the online dot). Returns true
// when the row is clicked.
bool fluid_chat_row(cui_ctx *ui, const char *name, const char *last,
                    const char *time, int unread, const char *status,
                    bool selected, bool compact);

// Flat list row (DESIGN_SYSTEM.md "Chat row": 68 comfortable / 56
// compact, 12 radius selection, no card border or shadow). CUI has no
// flat pressable container, so the row is a plain box hit-tested against
// last frame's layout (cui_get_rect), like history/'s bubbles: hover
// and clicks register only when no interactive control is under the
// mouse (cui_wants_mouse — popups, dialogs and buttons win) and, when
// `clipId` is set, only inside that scroll area's visible rect. Children
// are laid out in a row (pad 10, gap 12, centred); close with
// fluid_flat_row_end. `id` must be unique in the current id scope.
struct FluidRowHit {
    bool clicked = false;       // left click this frame
    bool rightClicked = false;  // right click this frame (open a menu)
    bool hovered = false;
};
FluidRowHit fluid_flat_row_begin(cui_ctx *ui, const char *id, float height,
                                 bool selected, cui_id clipId);
void fluid_flat_row_end(cui_ctx *ui);

// One horizontally scrolling row of tabs (DESIGN_SYSTEM.md "Tabs": 28-32
// high, active tint, "more tabs scroll horizontally rather than
// overlap"). Returns the clicked index or -1.
int fluid_scroll_tabs(cui_ctx *ui, const char *id, const char *const *tabs,
                      int count, int active);

// Search field with the Ctrl K keycap hint at its right edge while the
// field is empty (DESIGN_SYSTEM.md "Search": 40 high, radius 10). Returns
// cui_search_ex's flags.
int fluid_search_field(cui_ctx *ui, const char *id, char *buf, size_t cap,
                       const char *placeholder, const char *shortcutHint,
                       bool autofocus);

// List footer status ("● Connected" — green dot when `ok`, amber
// otherwise) with optional muted right-hand text.
void fluid_status_footer(cui_ctx *ui, const char *label, bool ok,
                         const char *right);

// Labelled rail button for the rail bottom (Theme / Settings): icon 22 +
// 10px label, same footprint as a nav item. Returns true when clicked.
bool fluid_rail_button(cui_ctx *ui, const char *packIcon,
                       const char *cuiFallback, const char *label,
                       float railW);

}  // namespace fluid
