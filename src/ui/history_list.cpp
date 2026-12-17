// Telim — history/: pure logic behind the message list (batch 2).
// See history_list.h.

#include "ui/history_list.h"

#include <algorithm>
#include <cmath>

namespace telim::history_list {

// ------------------------------------------------------------ virtual list
void VirtualList::setKeys(const std::vector<int64_t> &keys) {
    if (keys == keys_) return;
    keys_ = keys;
    index_.clear();
    index_.reserve(keys_.size());
    for (size_t i = 0; i < keys_.size(); i++) index_[keys_[i]] = (int)i;
    // Forget heights of keys that left (bounded memory over long
    // sessions); keep the rest.
    if (height_.size() > keys_.size() * 2 + 64) {
        std::unordered_map<int64_t, float> h;
        std::unordered_map<int64_t, uint64_t> s;
        for (int64_t k : keys_) {
            auto it = height_.find(k);
            if (it != height_.end()) h[k] = it->second;
            auto jt = signature_.find(k);
            if (jt != signature_.end()) s[k] = jt->second;
        }
        height_.swap(h);
        signature_.swap(s);
    }
    dirty_ = true;
}

void VirtualList::setEstimate(float h) {
    if (h <= 0 || h == estimate_) return;
    estimate_ = h;
    dirty_ = true;
}

void VirtualList::setMeasured(int index, float height, uint64_t signature) {
    if (index < 0 || index >= size()) return;
    int64_t k = keys_[index];
    auto it = height_.find(k);
    if (it == height_.end() || it->second != height) {
        height_[k] = height;
        dirty_ = true;
    }
    signature_[k] = signature;
}

bool VirtualList::isMeasured(int index, uint64_t signature) const {
    if (index < 0 || index >= size()) return false;
    auto it = signature_.find(keys_[index]);
    return it != signature_.end() && it->second == signature;
}

void VirtualList::invalidateMeasurements() { signature_.clear(); }

float VirtualList::heightAt(int index) const {
    if (index < 0 || index >= size()) return 0;
    auto it = height_.find(keys_[index]);
    return it == height_.end() ? estimate_ : it->second;
}

void VirtualList::rebuild() const {
    if (!dirty_) return;
    prefix_.assign(keys_.size() + 1, 0.0f);
    for (size_t i = 0; i < keys_.size(); i++)
        prefix_[i + 1] = prefix_[i] + heightAt((int)i);
    dirty_ = false;
}

float VirtualList::offsetOf(int index) const {
    rebuild();
    if (index <= 0) return 0;
    if (index >= size()) return prefix_.back();
    return prefix_[index];
}

float VirtualList::totalHeight() const {
    rebuild();
    return prefix_.empty() ? 0 : prefix_.back();
}

int VirtualList::indexOfKey(int64_t key) const {
    auto it = index_.find(key);
    return it == index_.end() ? -1 : it->second;
}

int VirtualList::indexAt(float y) const {
    if (keys_.empty()) return -1;
    rebuild();
    // First prefix entry greater than y, minus one.
    auto it = std::upper_bound(prefix_.begin(), prefix_.end(), y);
    int idx = (int)(it - prefix_.begin()) - 1;
    return std::clamp(idx, 0, size() - 1);
}

VirtualList::Range VirtualList::visibleRange(float scrollTop, float viewport,
                                             float overscan) const {
    Range r;
    if (keys_.empty()) return r;
    r.first = indexAt(std::max(0.0f, scrollTop - overscan));
    r.last = indexAt(scrollTop + viewport + overscan);
    // indexAt clamps; a row that starts exactly at the bottom edge is
    // still "visible" for overscan purposes — harmless.
    return r;
}

float clampScroll(float scrollTop, float total, float viewport) {
    float maxScroll = std::max(0.0f, total - viewport);
    return std::clamp(scrollTop, 0.0f, maxScroll);
}

// ------------------------------------------------------------ scroll anchor
ScrollAnchor captureAnchor(const VirtualList &list, float scrollTop,
                           float viewport, float bottomSlack) {
    ScrollAnchor a;
    float total = list.totalHeight();
    if (list.size() == 0 || scrollTop + viewport >= total - bottomSlack) {
        a.stickToBottom = true;
        return a;
    }
    a.stickToBottom = false;
    int idx = list.indexAt(scrollTop);
    a.key = list.keys()[idx];
    a.offset = scrollTop - list.offsetOf(idx);
    return a;
}

float resolveAnchor(const VirtualList &list, const ScrollAnchor &anchor,
                    float viewport, float fallback) {
    float total = list.totalHeight();
    if (anchor.stickToBottom) return std::max(0.0f, total - viewport);
    int idx = list.indexOfKey(anchor.key);
    if (idx < 0) return clampScroll(fallback, total, viewport);
    return clampScroll(list.offsetOf(idx) + anchor.offset, total, viewport);
}

float scrollToReveal(const VirtualList &list, int index, float scrollTop,
                     float viewport, bool center) {
    if (index < 0 || index >= list.size()) return scrollTop;
    float top = list.offsetOf(index);
    float h = list.heightAt(index);
    float total = list.totalHeight();
    if (top >= scrollTop && top + h <= scrollTop + viewport)
        return scrollTop;  // already fully visible
    float target;
    if (center && h < viewport)
        target = top - (viewport - h) * 0.5f;
    else if (top < scrollTop || h >= viewport)
        target = top;
    else
        target = top + h - viewport;
    return clampScroll(target, total, viewport);
}

// ------------------------------------------------------------ pagination
bool wantOlder(float scrollTop, float threshold, bool atStart) {
    return !atStart && scrollTop <= threshold;
}

bool wantNewer(float scrollTop, float viewport, float total, float threshold,
               bool atEnd) {
    return !atEnd && scrollTop + viewport >= total - threshold;
}

PageRequest olderPage(int64_t oldestId, int limit) {
    return PageRequest{oldestId, 0, limit};
}

PageRequest newerPage(int64_t newestId, int limit) {
    // offset -(limit-1): limit-1 newer messages plus from itself.
    return PageRequest{newestId, -(limit - 1), limit};
}

PageRequest aroundPage(int64_t targetId, int limit) {
    return PageRequest{targetId, -(limit / 2), limit};
}

// ------------------------------------------------------------ jump
void requestJump(JumpState &s, int64_t messageId, double now,
                 int64_t fromMessageId) {
    if (messageId == 0) return;
    s.target = messageId;
    s.loadRequested = false;
    s.requestedAt = now;
    if (fromMessageId != 0 &&
        (s.returnStack.empty() || s.returnStack.back() != fromMessageId))
        s.returnStack.push_back(fromMessageId);
}

JumpStep stepJump(JumpState &s, bool targetLoaded, double now) {
    JumpStep out;
    if (s.target == 0) return out;
    if (targetLoaded) {
        out.scrollNow = true;
        s.highlightId = s.target;
        s.highlightStart = now;
        s.target = 0;
        s.loadRequested = false;
        return out;
    }
    if (!s.loadRequested) {
        out.needLoad = true;
        s.loadRequested = true;
        s.requestedAt = now;
    } else if (now - s.requestedAt > 8.0) {
        // The page never landed (message deleted / no access): give up
        // rather than spin.
        s.target = 0;
        s.loadRequested = false;
    }
    return out;
}

float highlightAlpha(const JumpState &s, int64_t messageId, double now) {
    if (messageId == 0 || messageId != s.highlightId) return 0;
    double t = now - s.highlightStart;
    if (t < 0 || t >= JumpState::kHighlightSeconds) return 0;
    // Hold for the first half, then fade out linearly.
    double half = JumpState::kHighlightSeconds * 0.5;
    if (t < half) return 1.0f;
    return (float)(1.0 - (t - half) / half);
}

// ------------------------------------------------------------ selection
void selectionClick(Selection &s, const std::vector<int64_t> &order,
                    int64_t id, bool shift) {
    if (id == 0) return;
    if (shift && s.anchor != 0) {
        auto a = std::find(order.begin(), order.end(), s.anchor);
        auto b = std::find(order.begin(), order.end(), id);
        if (a != order.end() && b != order.end()) {
            if (a > b) std::swap(a, b);
            for (auto it = a; it <= b; ++it) s.ids.insert(*it);
            return;  // the anchor stays, so the range can be re-extended
        }
    }
    if (s.ids.count(id))
        s.ids.erase(id);
    else
        s.ids.insert(id);
    s.anchor = id;
    if (s.ids.empty()) s.anchor = 0;
}

void selectionClear(Selection &s) {
    s.ids.clear();
    s.anchor = 0;
}

std::vector<int64_t> selectionOrdered(const Selection &s,
                                      const std::vector<int64_t> &order) {
    std::vector<int64_t> out;
    for (int64_t id : order)
        if (s.ids.count(id)) out.push_back(id);
    return out;
}

void selectionPrune(Selection &s, const std::vector<int64_t> &order) {
    if (s.ids.empty()) return;
    std::set<int64_t> present(order.begin(), order.end());
    for (auto it = s.ids.begin(); it != s.ids.end();) {
        if (!present.count(*it))
            it = s.ids.erase(it);
        else
            ++it;
    }
    if (!present.count(s.anchor)) s.anchor = 0;
}

std::string selectionCopyText(const data::Chat &chat,
                              const std::vector<int64_t> &ids) {
    std::string out;
    for (int64_t id : ids) {
        for (const data::Message &m : chat.messages) {
            if (m.id != id) continue;
            std::string t = m.hasMedia() ? m.media.caption : m.text;
            if (t.empty()) break;
            if (!out.empty()) out += "\n\n";
            out += t;
            break;
        }
    }
    return out;
}

bool canRevoke(const data::Chat &chat, const std::vector<int64_t> &ids) {
    if (ids.empty()) return false;
    if (chat.kind == "Saved") return false;
    if (chat.kind == "Secret" || chat.kind == "Chat") return true;
    for (int64_t id : ids) {
        bool mine = false;
        for (const data::Message &m : chat.messages)
            if (m.id == id) mine = m.mine;
        if (!mine) return false;
    }
    return true;
}

std::string commentsLabel(int replyCount, bool channelPost) {
    if (channelPost) {
        if (replyCount <= 0) return "Leave a comment";
        return replyCount == 1 ? std::string("1 comment")
                               : std::to_string(replyCount) + " comments";
    }
    return replyCount == 1 ? std::string("1 reply")
                           : std::to_string(replyCount) + " replies";
}

bool canCopyLink(const data::Chat &chat) {
    return chat.kind == "Channel" || chat.kind == "Group";
}

int64_t firstUnreadId(const data::Chat &chat) {
    if (chat.unread <= 0) return 0;
    if (chat.lastReadInbox > 0) {
        for (const data::Message &m : chat.messages)
            if (!m.mine && m.id > chat.lastReadInbox) return m.id;
        return 0;
    }
    int seen = 0;
    for (auto it = chat.messages.rbegin(); it != chat.messages.rend(); ++it) {
        if (it->mine) continue;
        if (++seen == chat.unread) return it->id;
    }
    return 0;
}

// ------------------------------------------------------------ typing
TypingSignal typingOnEdit(TypingThrottle &t, int64_t chatId,
                          bool textNonEmpty, int64_t nowMs) {
    if (t.chatId != chatId) {
        t = TypingThrottle{};
        t.chatId = chatId;
    }
    if (!textNonEmpty) {
        if (t.outstanding) {
            t.outstanding = false;
            t.lastSentMs = 0;
            return TypingSignal::Cancel;
        }
        return TypingSignal::None;
    }
    if (!t.outstanding || nowMs - t.lastSentMs >= TypingThrottle::kTypingRepeatMs) {
        t.outstanding = true;
        t.lastSentMs = nowMs;
        return TypingSignal::Typing;
    }
    return TypingSignal::None;
}

TypingSignal typingOnSendOrLeave(TypingThrottle &t) {
    // Sending a message clears the typing status server-side by
    // itself, but leaving the chat mid-typing does not: cancel either
    // way when one is outstanding (cheap, and always correct).
    if (!t.outstanding) return TypingSignal::None;
    t.outstanding = false;
    t.lastSentMs = 0;
    return TypingSignal::Cancel;
}

// ------------------------------------------------------------ cloud drafts
void draftEdited(DraftSync &d, int64_t chatId, const std::string &text,
                 int64_t replyToId, int64_t nowMs) {
    d.chatId = chatId;
    d.pendingText = text;
    d.pendingReplyTo = replyToId;
    d.changedAtMs = nowMs;
    d.dirty = true;
}

static DraftSave takeDraft(DraftSync &d) {
    DraftSave s;
    d.dirty = false;
    auto it = d.synced.find(d.chatId);
    std::string cloud = it == d.synced.end() ? std::string() : it->second;
    if (cloud == d.pendingText && d.pendingReplyTo == 0) return s;
    s.save = true;
    s.chatId = d.chatId;
    s.text = d.pendingText;
    s.replyToId = d.pendingReplyTo;
    d.synced[d.chatId] = d.pendingText;
    return s;
}

DraftSave draftTick(DraftSync &d, int64_t nowMs) {
    if (!d.dirty || d.chatId == 0) return DraftSave{};
    if (nowMs - d.changedAtMs < DraftSync::kDraftDebounceMs) return DraftSave{};
    return takeDraft(d);
}

DraftSave draftFlush(DraftSync &d) {
    if (!d.dirty || d.chatId == 0) return DraftSave{};
    return takeDraft(d);
}

void draftCloudReceived(DraftSync &d, int64_t chatId, const std::string &text) {
    d.synced[chatId] = text;
}

std::string draftToRestore(const data::Session &session, int64_t chatId) {
    using data::DraftKey;
    using data::DraftKind;
    if (const data::Draft *local = session.draft(chatId, DraftKey{DraftKind::Local, 0, 0}))
        if (!local->text.empty()) return local->text;
    if (const data::Draft *cloud = session.draft(chatId, DraftKey{DraftKind::Cloud, 0, 0}))
        return cloud->text;
    return std::string();
}

// ------------------------------------------------------------ geometry
static size_t utf8Next(const std::string &s, size_t i) {
    if (i >= s.size()) return s.size();
    unsigned char c = (unsigned char)s[i];
    size_t n = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3
                                                 : (c >> 3) == 0x1E ? 4 : 1;
    return std::min(s.size(), i + n);
}

static void wrapParagraph(const std::string &para, float maxWidth,
                          const MeasureFn &measure,
                          std::vector<std::string> &out) {
    if (para.empty()) {
        out.push_back(std::string());
        return;
    }
    std::string line;
    size_t i = 0;
    while (i < para.size()) {
        // Next word including its trailing spaces.
        size_t j = i;
        while (j < para.size() && para[j] != ' ') j = utf8Next(para, j);
        size_t k = j;
        while (k < para.size() && para[k] == ' ') k++;
        std::string word = para.substr(i, j - i);
        std::string spaces = para.substr(j, k - j);
        std::string candidate = line + word;
        if (line.empty() || measure(candidate) <= maxWidth) {
            if (line.empty() && measure(word) > maxWidth) {
                // Split an overlong word at code points.
                size_t p = 0;
                std::string piece;
                while (p < word.size()) {
                    size_t q = utf8Next(word, p);
                    std::string next = piece + word.substr(p, q - p);
                    if (!piece.empty() && measure(next) > maxWidth) {
                        out.push_back(piece);
                        piece = word.substr(p, q - p);
                    } else {
                        piece = next;
                    }
                    p = q;
                }
                line = piece + spaces;
            } else {
                line = candidate + spaces;
            }
        } else {
            // Trim trailing spaces of the finished line.
            while (!line.empty() && line.back() == ' ') line.pop_back();
            out.push_back(line);
            line.clear();
            continue;  // re-place this word on the new line
        }
        i = k;
    }
    while (!line.empty() && line.back() == ' ') line.pop_back();
    out.push_back(line);
}

std::vector<std::string> wrapText(const std::string &text, float maxWidth,
                                  const MeasureFn &measure) {
    std::vector<std::string> out;
    size_t start = 0;
    while (true) {
        size_t nl = text.find('\n', start);
        std::string para = text.substr(
            start, nl == std::string::npos ? std::string::npos : nl - start);
        wrapParagraph(para, maxWidth, measure, out);
        if (nl == std::string::npos) break;
        start = nl + 1;
    }
    return out;
}

float bubbleMaxWidth(float historyWidth, bool textOnly) {
    float w = historyWidth * 0.8f;
    if (textOnly) w = std::min(w, 560.0f);
    else w = std::min(w, kAlbumWidth + 24.0f);
    return std::max(120.0f, w);
}

std::vector<Cell> albumGrid(int count, float width, float gap,
                            float *height) {
    std::vector<Cell> cells;
    if (height) *height = 0;
    if (count <= 0 || width <= 0) return cells;
    count = std::min(count, 10);
    // Rows of 1..3 cells: 1 -> [1]; 2 -> [2]; 3 -> [1,2]; 4 -> [2,2];
    // then rows of three with the remainder as rows of two on top.
    std::vector<int> rows;
    if (count == 1) rows = {1};
    else if (count == 2) rows = {2};
    else if (count == 3) rows = {1, 2};
    else if (count == 4) rows = {2, 2};
    else {
        // Rows of three, with the remainder taken as rows of two at the
        // top: 5 -> 2,3; 7 -> 2,2,3; 8 -> 2,3,3; 10 -> 2,2,3,3.
        int twos = count % 3 == 0 ? 0 : (count % 3 == 2 ? 1 : 2);
        for (int i = 0; i < twos; i++) rows.push_back(2);
        for (int i = 0; i < (count - 2 * twos) / 3; i++) rows.push_back(3);
    }
    float y = 0;
    for (size_t r = 0; r < rows.size(); r++) {
        int n = rows[r];
        float cw = (width - gap * (n - 1)) / n;
        float ch = n == 1 ? width * 0.62f : (n == 2 ? cw * 0.82f : cw);
        for (int c = 0; c < n; c++)
            cells.push_back(Cell{c * (cw + gap), y, cw, ch});
        y += ch + (r + 1 < rows.size() ? gap : 0);
    }
    if (height) *height = y;
    return cells;
}

// TDLib sends the voice-note waveform as `bytes` (base64 in the JSON
// interface) of 5-bit samples packed little-endian; the model keeps
// the field verbatim. Mock data stores one raw 0..31 sample per byte.
static bool looksBase64(const std::vector<uint8_t> &s) {
    if (s.empty()) return false;
    for (uint8_t c : s) {
        bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                  (c >= '0' && c <= '9') || c == '+' || c == '/' || c == '=';
        if (!ok) return false;
    }
    return true;
}

static std::vector<uint8_t> base64Decode(const std::vector<uint8_t> &in) {
    std::vector<uint8_t> out;
    uint32_t buf = 0;
    int bits = 0;
    for (uint8_t c : in) {
        int v;
        if (c >= 'A' && c <= 'Z') v = c - 'A';
        else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
        else if (c >= '0' && c <= '9') v = c - '0' + 52;
        else if (c == '+') v = 62;
        else if (c == '/') v = 63;
        else break;  // '=' padding
        buf = (buf << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back((uint8_t)((buf >> bits) & 0xFF));
        }
    }
    return out;
}

std::vector<float> waveformBars(const std::vector<uint8_t> &samples,
                                int bars) {
    std::vector<float> out;
    if (bars <= 0) return out;
    std::vector<uint8_t> values;
    if (looksBase64(samples)) {
        std::vector<uint8_t> packed = base64Decode(samples);
        size_t count = packed.size() * 8 / 5;
        for (size_t i = 0; i < count; i++) {
            size_t bit = i * 5;
            uint32_t word = packed[bit / 8];
            if (bit / 8 + 1 < packed.size())
                word |= (uint32_t)packed[bit / 8 + 1] << 8;
            values.push_back((uint8_t)((word >> (bit % 8)) & 0x1F));
        }
    } else {
        for (uint8_t v : samples) values.push_back(std::min<uint8_t>(v, 31));
    }
    out.assign(bars, 0.0f);
    if (values.empty()) {
        for (int i = 0; i < bars; i++) out[i] = 0.15f;
        return out;
    }
    for (int i = 0; i < bars; i++) {
        size_t a = (size_t)i * values.size() / bars;
        size_t b = std::max(a + 1, (size_t)(i + 1) * values.size() / bars);
        int peak = 0;
        for (size_t j = a; j < b && j < values.size(); j++)
            peak = std::max(peak, (int)values[j]);
        out[i] = std::max(0.12f, peak / 31.0f);
    }
    return out;
}

uint64_t hashMix(uint64_t h, const std::string &s) {
    if (h == 0) h = 1469598103934665603ULL;
    for (unsigned char c : s) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    h ^= 0xff;
    h *= 1099511628211ULL;
    return h;
}

uint64_t hashMix(uint64_t h, int64_t v) {
    if (h == 0) h = 1469598103934665603ULL;
    for (int i = 0; i < 8; i++) {
        h ^= (uint64_t)((v >> (i * 8)) & 0xff);
        h *= 1099511628211ULL;
    }
    return h;
}

uint64_t windowFingerprint(const data::Chat &chat) {
    std::hash<std::string> sh;
    uint64_t h = 1469598103934665603ULL;
    auto mix = [&h](uint64_t v) {
        h ^= v + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
    };
    mix((uint64_t)chat.id);
    mix((uint64_t)(uintptr_t)chat.messages.data());
    mix((uint64_t)chat.messages.size());
    for (const data::Message &m : chat.messages) {
        mix((uint64_t)m.id);
        mix((uint64_t)m.date);
        mix((uint64_t)m.senderId);
        mix((uint64_t)m.replyToId);
        mix((uint64_t)m.mediaAlbumId);
        mix((uint64_t)((m.mine ? 1 : 0) | (m.edited ? 2 : 0) |
                       ((int)m.status << 2)));
        mix(sh(m.text));
        mix(sh(m.media.caption));
        if (!m.failError.empty()) mix(sh(m.failError));
        if (!m.forwardedFrom.empty()) mix(sh(m.forwardedFrom));
        for (const data::Message::Reaction &r : m.reactions) {
            mix(sh(r.emoji));
            mix((uint64_t)(r.count * 2 + (r.mine ? 1 : 0)));
        }
    }
    return h;
}

bool RowCacheGate::needsRebuild(const data::Chat &chat, uint64_t extraKey) {
    uint64_t fp = windowFingerprint(chat);
    if (valid && chatId == chat.id && fingerprint == fp && extra == extraKey)
        return false;
    chatId = chat.id;
    fingerprint = fp;
    extra = extraKey;
    valid = true;
    rebuilds++;
    return true;
}

}  // namespace telim::history_list
