// Telim — history/: the Fluid message list widget (batch 2).
//
// A Telim-owned replacement for CUI's chat component in the history
// view: one cui_canvas covering the message area, painted with CUI's
// custom-draw API. Rows (date pills, the unread bar, messages and
// albums) are measured on demand and cached by a content signature;
// only the rows inside the viewport (+ overscan) are laid out, hit
// tested and drawn (history_list::VirtualList). The scroll position is
// kept as an anchor, so older pages, re-measured rows and width changes
// never move what the user is reading.
//
// Fluid spec (DESIGN_SYSTEM.md + tokens.json): incoming bubbles left
// (avatar 30 + sender name in groups), outgoing right in the outgoing
// colour (#2163E8 light, #245BC9 dark, white text, #E4EEFF time),
// radius 14 with a 4 px corner on the sender side of the last bubble
// in a group, 1 px border on incoming bubbles, 24 px side padding,
// 2–4 px between bubbles of one group and 10 px between groups, max
// width 80 % of the history (560 for text), albums ~330 wide, time +
// read ticks inside the bubble, date pills, reaction chips under the
// content, voice bubbles with a waveform.

#pragma once

#include <cui/cui.h>

#include "data/model.h"
#include "ui/history.h"

namespace telim::history {

// Draw the message list into the remaining height of the current
// container. Fills `action` (page requests, jumps, media / voice /
// reaction / keyboard presses, the context-menu choice).
// Batch 4: the oblique face italic entities use (a cui_font loaded by
// the caller from a system font file); -1 = none, italic then draws
// upright in the muted ink.
void setItalicFont(int font);

void drawMessageList(cui_ctx *ui, data::Session &session, data::Chat &chat,
                     HistoryState &state, HistoryAction &action);

// Fluid pinned-message strip (53 px): accent edge, "Pinned message",
// the text, a pin button that hides the strip. A click jumps to the
// message. Draws nothing when there is no pinned message.
// Batch 5: with several pins the accent edge is segmented, the title
// numbers the shown pin, a click jumps to it and moves to the next
// older pin, a list button opens the pinned list (action->
// openPinnedList) and the pin button asks to unpin it when the viewer
// may (action->unpinBarMessageId), else hides the bar.
void drawPinnedStrip(cui_ctx *ui, HistoryState &state,
                     HistoryAction *action = nullptr);

// Row keys for non-message rows (message rows use the message id; an
// album row uses the id of its first message).
constexpr int64_t kUnreadRowKey = (int64_t)1 << 61;
inline int64_t dateRowKey(long dayNumber) {
    return ((int64_t)1 << 62) + dayNumber;
}

}  // namespace telim::history
