// Telim — history/: pure logic behind the message list (batch 2).
//
// Everything here is free of CUI so it can be unit-tested
// (tests/test_history_core.cpp):
//
//   * VirtualList — a variable-height virtualised list: rows are keyed
//     by a stable int64 key, carry an estimated height until they are
//     measured, and keep prefix sums so offset lookups and "which rows
//     are visible" are O(log n). Only the visible rows (+ overscan) are
//     ever laid out and drawn by the widget.
//   * ScrollAnchor — the scroll position expressed as "this row's top
//     is N px above the viewport top" (or "stuck to the bottom"). When
//     older messages are prepended, a row is re-measured, or the width
//     changes, the anchor is re-resolved so the content under the
//     user's eye does not move.
//   * Pagination triggers, the jump-to-message state machine (load
//     around the target, scroll, highlight briefly), multi-select
//     (click / ctrl-click / shift-click ranges), the typing-action
//     throttle and the cloud-draft debounce.
//   * Bubble geometry helpers: text wrapping with an injected measure
//     function, the bubble max width, the album grid.
//
// Behaviour reference: tdesktop history/ (scroll anchoring, selection,
// jump highlight, send-action throttling) — behaviour only, no code.

#pragma once

#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "data/model.h"

namespace telim::history_list {

// ------------------------------------------------------------ virtual list
class VirtualList {
public:
    // Replace the row keys (top to bottom). Heights of keys that survive
    // are kept (measured or not); new keys start at the estimate.
    void setKeys(const std::vector<int64_t> &keys);
    const std::vector<int64_t> &keys() const { return keys_; }
    int size() const { return (int)keys_.size(); }

    void setEstimate(float h);
    float estimate() const { return estimate_; }

    // Record a measured height for a row (by index). `signature` is a
    // hash of whatever affects the row's height (content + width); a
    // row is "measured" only while its signature matches.
    void setMeasured(int index, float height, uint64_t signature);
    bool isMeasured(int index, uint64_t signature) const;
    // Drop every measurement (e.g. after a width change) — heights stay
    // as the last measured values until re-measured, so the total does
    // not jump to estimates.
    void invalidateMeasurements();

    float heightAt(int index) const;
    float offsetOf(int index) const;  // top of row `index`
    float totalHeight() const;
    int indexOfKey(int64_t key) const;  // -1 when absent
    // Row containing content offset `y` (clamped to [0, size-1]);
    // -1 for an empty list.
    int indexAt(float y) const;
    // Rows intersecting [scrollTop - overscan, scrollTop + viewport +
    // overscan). Returns first/last (inclusive); empty list -> {0,-1}.
    struct Range {
        int first = 0;
        int last = -1;
    };
    Range visibleRange(float scrollTop, float viewport,
                       float overscan) const;

private:
    void rebuild() const;
    std::vector<int64_t> keys_;
    std::unordered_map<int64_t, float> height_;
    std::unordered_map<int64_t, uint64_t> signature_;
    std::unordered_map<int64_t, int> index_;
    float estimate_ = 56.0f;
    mutable std::vector<float> prefix_;  // prefix_[i] = top of row i
    mutable bool dirty_ = true;
};

// Clamp a scroll position to [0, max(0, total - viewport)].
float clampScroll(float scrollTop, float total, float viewport);

// ------------------------------------------------------------ scroll anchor
struct ScrollAnchor {
    bool stickToBottom = true;  // follow new messages at the bottom
    int64_t key = 0;            // anchor row (when not stuck)
    float offset = 0;           // viewport top - row top (px)
};
// Capture the anchor for the current scroll position. At (or within
// `bottomSlack` px of) the bottom the anchor sticks to the bottom.
ScrollAnchor captureAnchor(const VirtualList &list, float scrollTop,
                           float viewport, float bottomSlack = 2.0f);
// Resolve an anchor back into a scroll position on the (possibly
// changed) list. A vanished anchor row keeps `fallback`.
float resolveAnchor(const VirtualList &list, const ScrollAnchor &anchor,
                    float viewport, float fallback);
// Scroll position that shows row `index`: centred when it was off
// screen, unchanged when it is already fully visible.
float scrollToReveal(const VirtualList &list, int index, float scrollTop,
                     float viewport, bool center = true);

// ------------------------------------------------------------ pagination
// Load older when the viewport top is within `threshold` px of the
// content top; newer when the bottom is within `threshold` of the end
// and the window does not reach the chat's newest message.
bool wantOlder(float scrollTop, float threshold, bool atStart);
bool wantNewer(float scrollTop, float viewport, float total,
               float threshold, bool atEnd);
// getChatHistory parameters for each direction (td_api.tl
// getChatHistory: from_message_id is included at offset 0; a negative
// offset adds newer messages).
struct PageRequest {
    int64_t fromMessageId = 0;
    int32_t offset = 0;
    int32_t limit = 0;
};
PageRequest olderPage(int64_t oldestId, int limit = 50);
PageRequest newerPage(int64_t newestId, int limit = 50);
PageRequest aroundPage(int64_t targetId, int limit = 50);

// ------------------------------------------------------------ jump
// Jump-to-message state machine. requestJump arms a target; each frame
// the widget calls step() with whether the target is in the loaded
// window. When it is not, step() asks for one around-page (once per
// target); when it is, step() says "scroll now" (once) and starts the
// highlight, which fades out after kHighlightSeconds.
struct JumpState {
    static constexpr double kHighlightSeconds = 1.6;
    int64_t target = 0;
    bool loadRequested = false;
    int64_t highlightId = 0;
    double highlightStart = 0;
    double requestedAt = 0;
    // Messages the user jumped FROM (reply quotes): the jump-to-bottom
    // button returns to them first, like tdesktop's reply stack.
    std::vector<int64_t> returnStack;
};
void requestJump(JumpState &s, int64_t messageId, double now,
                 int64_t fromMessageId = 0);
struct JumpStep {
    bool needLoad = false;  // request aroundPage(target)
    bool scrollNow = false;  // target loaded: scroll to it this frame
};
JumpStep stepJump(JumpState &s, bool targetLoaded, double now);
// 0..1 highlight strength for a message (1 at the start, fading out).
float highlightAlpha(const JumpState &s, int64_t messageId, double now);

// ------------------------------------------------------------ selection
// Multi-select. Order of keys (oldest first) is supplied by the caller
// so shift-click can select a contiguous range.
struct Selection {
    std::set<int64_t> ids;
    int64_t anchor = 0;  // last plain/ctrl click, the shift-range origin
    bool active() const { return !ids.empty(); }
    bool contains(int64_t id) const { return ids.count(id) != 0; }
};
// A click on message `id`. shift: select the range anchor..id
// (inclusive, added to the selection); otherwise toggle `id`.
void selectionClick(Selection &s, const std::vector<int64_t> &order,
                    int64_t id, bool shift);
void selectionClear(Selection &s);
// Selected ids in display order (oldest first). Ids no longer in
// `order` are dropped (deleted messages).
std::vector<int64_t> selectionOrdered(const Selection &s,
                                      const std::vector<int64_t> &order);
// Drop ids that are no longer present.
void selectionPrune(Selection &s, const std::vector<int64_t> &order);
// Text for "Copy" on a selection: one block per message, separated by a
// blank line; media messages contribute their caption (or nothing).
std::string selectionCopyText(const data::Chat &chat,
                              const std::vector<int64_t> &ids);
// Whether "Delete for everyone" may be offered for these messages.
// The model carries no per-message rights (TDLib's
// getMessageProperties), so this is conservative: Saved Messages never;
// secret chats always (both sides); private chats always (Telegram
// lets either side delete any message there); bots, groups and
// channels only when every message is the user's own. A refusal from
// TDLib is surfaced as a toast by the caller.
bool canRevoke(const data::Chat &chat, const std::vector<int64_t> &ids);
// Whether "Copy message link" applies (getMessageLink works for
// supergroups and channels; private chats and basic groups have none).
bool canCopyLink(const data::Chat &chat);
// Batch 5: the thread entry under a message: "Leave a comment" /
// "1 comment" / "N comments" on channel posts, "1 reply" / "N replies"
// elsewhere.
std::string commentsLabel(int replyCount, bool channelPost);

// First unread incoming message when the chat opens (0 = none): the
// first incoming message after lastReadInbox, or — when TDLib has not
// reported a read position (mock data) — the unread-th incoming message
// from the end.
int64_t firstUnreadId(const data::Chat &chat);

// ------------------------------------------------------------ typing
// sendChatAction throttle: while the user keeps typing, send
// chatActionTyping at most every kTypingRepeatMs (the server shows it
// for ~6 s); when the text is cleared or sent, send one
// chatActionCancel if a typing action is outstanding.
struct TypingThrottle {
    static constexpr int64_t kTypingRepeatMs = 5000;
    int64_t lastSentMs = 0;
    int64_t chatId = 0;
    bool outstanding = false;
};
enum class TypingSignal { None, Typing, Cancel };
TypingSignal typingOnEdit(TypingThrottle &t, int64_t chatId,
                          bool textNonEmpty, int64_t nowMs);
TypingSignal typingOnSendOrLeave(TypingThrottle &t);

// ------------------------------------------------------------ cloud drafts
// setChatDraftMessage debounce: the Local draft changes on every
// keystroke; the cloud copy is saved once the text has been stable for
// kDraftDebounceMs, and immediately when the user leaves the chat.
struct DraftSync {
    static constexpr int64_t kDraftDebounceMs = 1500;
    int64_t chatId = 0;
    std::string pendingText;
    int64_t pendingReplyTo = 0;
    int64_t changedAtMs = 0;
    bool dirty = false;
    // Last text saved to (or received from) the cloud, per chat.
    std::unordered_map<int64_t, std::string> synced;
};
struct DraftSave {
    bool save = false;
    int64_t chatId = 0;
    std::string text;
    int64_t replyToId = 0;
};
void draftEdited(DraftSync &d, int64_t chatId, const std::string &text,
                 int64_t replyToId, int64_t nowMs);
// Due save (debounce elapsed). Returns save=false when nothing is due
// or the text equals what the cloud already has.
DraftSave draftTick(DraftSync &d, int64_t nowMs);
// Leaving a chat flushes its pending save immediately.
DraftSave draftFlush(DraftSync &d);
// The cloud reported a draft (updateChatDraftMessage) — remember it so
// it is not echoed back.
void draftCloudReceived(DraftSync &d, int64_t chatId,
                        const std::string &text);
// Text to load into an empty composer when a chat opens: the Local
// draft when there is one, otherwise the Cloud draft.
std::string draftToRestore(const data::Session &session, int64_t chatId);

// ------------------------------------------------------------ geometry
using MeasureFn = std::function<float(const std::string &)>;
// Greedy word wrap of UTF-8 text into lines no wider than maxWidth.
// Explicit '\n' breaks are kept; a word wider than the line is split
// at code-point boundaries.
std::vector<std::string> wrapText(const std::string &text, float maxWidth,
                                  const MeasureFn &measure);
// Bubble max width (DESIGN_SYSTEM: 80% of the history width; text-only
// bubbles also cap at 560; media bubbles at kAlbumWidth + padding).
float bubbleMaxWidth(float historyWidth, bool textOnly);
constexpr float kAlbumWidth = 330.0f;
// Album grid: n cells (1..10) laid into rows for a box `width` wide.
// Returns rects relative to the album origin; total height in *height.
struct Cell {
    float x = 0, y = 0, w = 0, h = 0;
};
std::vector<Cell> albumGrid(int count, float width, float gap,
                            float *height);
// Voice waveform: 5-bit samples resampled to `bars` heights in 0..1.
std::vector<float> waveformBars(const std::vector<uint8_t> &samples,
                                int bars);

// Stable 64-bit hash (FNV-1a) for row signatures.
uint64_t hashMix(uint64_t h, const std::string &s);
uint64_t hashMix(uint64_t h, int64_t v);

// ---- row cache gate
// The history view derives its rows (date pills, unread bar, albums,
// sender groups, reply quotes) from the whole loaded window — up to
// kMaxMessages. Rebuilding them every frame costs O(window) string
// work, so the view keeps them and rebuilds only when this fingerprint
// changes. It covers everything rows and message views read: message
// ids and order, dates, senders, album ids, reply targets, text and
// captions (edits), status, reactions, forwards, and the vector's
// storage (views hold pointers into it). Media download progress and
// thumbnails are read through those pointers at layout time and are
// covered by the per-row signature instead.
uint64_t windowFingerprint(const data::Chat &chat);

// Decides when cached rows are stale. `extra` carries the inputs that
// are not in the chat (the unread-bar anchor, the local day for
// "Today" labels, the UI scale).
struct RowCacheGate {
    int64_t chatId = 0;
    uint64_t fingerprint = 0;
    uint64_t extra = 0;
    bool valid = false;
    int rebuilds = 0;  // how many times the rows were rebuilt (tests)
    // True when the caller must rebuild; records the new key.
    bool needsRebuild(const data::Chat &chat, uint64_t extraKey);
    void invalidate() { valid = false; }
};

}  // namespace telim::history_list
