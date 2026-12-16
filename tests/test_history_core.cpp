// History batch 2 tests — pure logic only (no CUI rendering runs here;
// screenshots under Xvfb cover the widget):
//   * VirtualList: prefix sums, lookups, visible range + overscan,
//     measured heights surviving key changes, 100k-row scale;
//   * scroll anchors: prepend (older page), re-measure above the
//     anchor, stick-to-bottom, reveal/centre for jumps;
//   * pagination triggers and getChatHistory parameters;
//   * the jump state machine, highlight fade and return stack;
//   * selection (toggle, shift ranges, prune, copy text, revoke and
//     link rules per chat type);
//   * the typing-action throttle and the cloud-draft debounce;
//   * text wrap, album grid, voice waveform decoding;
//   * Session paging merges (older / newer / around / latest, echoes,
//     window cap, live messages while detached) and the ApiWrap
//     routing of history pages and getMessageLink answers;
//   * the message context menu's Select / Copy message link entries.

#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "apiwrap/api_wrap.h"
#include "data/model.h"
#include "tdlib_client.h"
#include "ui/history_list.h"
#include "ui/menu.h"

static int failures = 0;
static int checks = 0;
#define CHECK(cond) do { \
    checks++; \
    if (!(cond)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } \
} while (0)

namespace {

namespace hl = telim::history_list;
using telim::Json;
using telim::data::Chat;
using telim::data::Message;
using telim::data::Session;
using Dir = telim::data::Session::HistoryDir;

bool near(float a, float b) { return std::fabs(a - b) < 0.01f; }

std::vector<int64_t> range(int64_t from, int64_t to) {
    std::vector<int64_t> v;
    for (int64_t i = from; i <= to; i++) v.push_back(i);
    return v;
}

Message msg(int64_t id, bool mine = false, const char *text = "x") {
    Message m;
    m.id = id;
    m.mine = mine;
    m.text = text;
    m.date = 1700000000 + id;
    return m;
}

Chat chatWith(int64_t id, const char *kind, std::vector<Message> msgs) {
    Chat c;
    c.id = id;
    c.title = "Chat";
    c.kind = kind;
    c.messages = std::move(msgs);
    return c;
}

Json tlMessage(int64_t chatId, int64_t id) {
    Json m = Json::makeObj();
    m.set("@type", Json::makeStr("message"));
    m.set("id", Json::makeInt(id));
    m.set("chat_id", Json::makeInt(chatId));
    m.set("is_outgoing", Json::makeBool(false));
    m.set("date", Json::makeInt(1700000000 + id));
    Json content = Json::makeObj();
    content.set("@type", Json::makeStr("messageText"));
    Json ft = Json::makeObj();
    ft.set("@type", Json::makeStr("formattedText"));
    ft.set("text", Json::makeStr("m" + std::to_string(id)));
    ft.set("entities", Json::makeArr());
    content.set("text", ft);
    m.set("content", content);
    return m;
}

std::vector<int64_t> ids(const Chat &c) {
    std::vector<int64_t> v;
    for (const Message &m : c.messages) v.push_back(m.id);
    return v;
}

}  // namespace

int main() {
    // --------------------------------------------------- VirtualList math
    {
        hl::VirtualList L;
        L.setEstimate(50);
        L.setKeys(range(1, 10));
        CHECK(L.size() == 10);
        CHECK(near(L.totalHeight(), 500));
        CHECK(near(L.offsetOf(3), 150));
        L.setMeasured(2, 120, 7);  // row index 2 (key 3)
        CHECK(near(L.totalHeight(), 570));
        CHECK(near(L.offsetOf(3), 220));
        CHECK(L.isMeasured(2, 7));
        CHECK(!L.isMeasured(2, 8));  // signature changed -> re-measure
        CHECK(L.indexAt(0) == 0);
        CHECK(L.indexAt(99) == 1);
        CHECK(L.indexAt(100) == 2);
        CHECK(L.indexAt(219) == 2);
        CHECK(L.indexAt(220) == 3);
        CHECK(L.indexAt(1e9f) == 9);
        CHECK(L.indexAt(-5) == 0);
        CHECK(L.indexOfKey(3) == 2);
        CHECK(L.indexOfKey(99) == -1);
        // Visible range without / with overscan.
        hl::VirtualList::Range r = L.visibleRange(220, 100, 0);
        CHECK(r.first == 3 && r.last == 5);
        r = L.visibleRange(220, 100, 60);
        CHECK(r.first == 2 && r.last == 6);
        // Prepending keys keeps the measured height by key.
        std::vector<int64_t> k = range(-4, 10);
        L.setKeys(k);
        CHECK(L.indexOfKey(3) == 7);
        CHECK(near(L.heightAt(7), 120));
        CHECK(near(L.totalHeight(), 570 + 5 * 50));
        // invalidateMeasurements keeps heights (no jump) but forces
        // re-measure.
        L.invalidateMeasurements();
        CHECK(near(L.heightAt(7), 120));
        CHECK(!L.isMeasured(7, 7));
        // Empty list.
        hl::VirtualList E;
        CHECK(E.indexAt(10) == -1);
        hl::VirtualList::Range er = E.visibleRange(0, 100, 50);
        CHECK(er.first == 0 && er.last == -1);
        CHECK(near(hl::clampScroll(-5, 100, 50), 0));
        CHECK(near(hl::clampScroll(80, 100, 50), 50));
        CHECK(near(hl::clampScroll(10, 30, 50), 0));
    }
    // 100k rows: lookups stay logarithmic and only the viewport (+
    // overscan) is visible — the virtualisation contract.
    {
        hl::VirtualList L;
        L.setEstimate(60);
        L.setKeys(range(1, 100000));
        for (int i = 0; i < 100000; i += 7) L.setMeasured(i, 40 + (i % 5) * 20, 1);
        auto t0 = std::chrono::steady_clock::now();
        float total = L.totalHeight();
        int visibleRows = 0;
        for (int j = 0; j < 1000; j++) {
            float top = (total - 900) * j / 1000.0f;
            hl::VirtualList::Range r = L.visibleRange(top, 900, 400);
            visibleRows = std::max(visibleRows, r.last - r.first + 1);
            CHECK(r.first >= 0 && r.last < 100000);
            if (r.first > 0) CHECK(L.offsetOf(r.first) <= std::max(0.0f, top - 400) + 0.01f);
        }
        double ms = std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - t0).count();
        CHECK(visibleRows <= 2 + (900 + 800) / 40);
        CHECK(ms < 200);  // 1000 range queries over 100k rows
        std::printf("virtual list: 100k rows, max %d rows in range, 1000 queries %.2f ms\n",
                    visibleRows, ms);
    }

    // --------------------------------------------------- scroll anchors
    {
        hl::VirtualList L;
        L.setEstimate(100);
        L.setKeys(range(11, 30));  // 20 rows, total 2000
        float viewport = 500;
        // Mid-list anchor: row 15 (index 4, top 400), 30 px into it.
        hl::ScrollAnchor a = hl::captureAnchor(L, 430, viewport);
        CHECK(!a.stickToBottom);
        CHECK(a.key == 15);
        CHECK(near(a.offset, 30));
        // Older page prepended (10 rows of 80): the same row stays put.
        std::vector<int64_t> k = range(1, 30);
        L.setKeys(k);
        for (int i = 0; i < 10; i++) L.setMeasured(i, 80, 1);
        float s = hl::resolveAnchor(L, a, viewport, 430);
        CHECK(near(s, 800 + 430));
        // A row above the anchor grows: still put.
        L.setMeasured(12, 160, 1);  // key 13, above key 15
        s = hl::resolveAnchor(L, a, viewport, s);
        CHECK(near(s, 800 + 430 + 60));
        // Bottom: stick, and follow new rows.
        hl::ScrollAnchor b = hl::captureAnchor(L, L.totalHeight() - viewport, viewport);
        CHECK(b.stickToBottom);
        k.push_back(31);
        L.setKeys(k);
        CHECK(near(hl::resolveAnchor(L, b, viewport, 0), L.totalHeight() - viewport));
        // A vanished anchor row falls back to the given position.
        hl::ScrollAnchor gone;
        gone.stickToBottom = false;
        gone.key = 999;
        CHECK(near(hl::resolveAnchor(L, gone, viewport, 123), 123));
        // Reveal: already visible -> unchanged; off screen -> centred.
        hl::VirtualList R;
        R.setEstimate(100);
        R.setKeys(range(1, 50));
        CHECK(near(hl::scrollToReveal(R, 3, 250, 500, true), 250));
        CHECK(near(hl::scrollToReveal(R, 20, 0, 500, true), 2000 - 200));
        CHECK(near(hl::scrollToReveal(R, 49, 0, 500, true), 4500));  // clamped
        CHECK(near(hl::scrollToReveal(R, 20, 0, 500, false), 2100 - 500));
    }

    // --------------------------------------------------- pagination
    {
        CHECK(hl::wantOlder(100, 600, false));
        CHECK(!hl::wantOlder(100, 600, true));
        CHECK(!hl::wantOlder(900, 600, false));
        CHECK(hl::wantNewer(1000, 500, 1800, 600, false));
        CHECK(!hl::wantNewer(1000, 500, 1800, 600, true));
        CHECK(!hl::wantNewer(0, 500, 1800, 600, false));
        hl::PageRequest o = hl::olderPage(500);
        CHECK(o.fromMessageId == 500 && o.offset == 0 && o.limit == 50);
        hl::PageRequest n = hl::newerPage(500);
        CHECK(n.fromMessageId == 500 && n.offset == -49 && n.limit == 50);
        hl::PageRequest a = hl::aroundPage(500);
        CHECK(a.fromMessageId == 500 && a.offset == -25 && a.limit == 50);
    }

    // --------------------------------------------------- jump state machine
    {
        hl::JumpState j;
        hl::requestJump(j, 42, 10.0, 77);
        CHECK(j.target == 42);
        CHECK(j.returnStack.size() == 1 && j.returnStack.back() == 77);
        hl::JumpStep s1 = hl::stepJump(j, false, 10.0);
        CHECK(s1.needLoad && !s1.scrollNow);
        hl::JumpStep s2 = hl::stepJump(j, false, 10.5);
        CHECK(!s2.needLoad && !s2.scrollNow);  // one load per target
        hl::JumpStep s3 = hl::stepJump(j, true, 11.0);
        CHECK(s3.scrollNow && !s3.needLoad);
        CHECK(j.target == 0 && j.highlightId == 42);
        CHECK(near(hl::highlightAlpha(j, 42, 11.2), 1.0f));
        float mid = hl::highlightAlpha(j, 42, 11.0 + hl::JumpState::kHighlightSeconds * 0.75);
        CHECK(mid > 0.3f && mid < 0.7f);
        CHECK(near(hl::highlightAlpha(j, 42, 11.0 + hl::JumpState::kHighlightSeconds + 0.1), 0));
        CHECK(near(hl::highlightAlpha(j, 41, 11.2), 0));
        CHECK(!hl::stepJump(j, true, 12.0).scrollNow);  // idle again
        // Target already loaded: scroll at once, no page request.
        hl::requestJump(j, 5, 20.0);
        hl::JumpStep s4 = hl::stepJump(j, true, 20.0);
        CHECK(s4.scrollNow && !s4.needLoad);
        // A page that never lands gives up instead of spinning.
        hl::requestJump(j, 6, 30.0);
        CHECK(hl::stepJump(j, false, 30.0).needLoad);
        hl::stepJump(j, false, 39.0);
        CHECK(j.target == 0);
        // Same "from" twice is not stacked twice.
        hl::requestJump(j, 8, 40.0, 77);
        CHECK(j.returnStack.size() == 1);
    }

    // --------------------------------------------------- selection
    {
        std::vector<int64_t> order = {1, 2, 3, 4, 5, 6};
        hl::Selection s;
        CHECK(!s.active());
        hl::selectionClick(s, order, 2, false);
        CHECK(s.active() && s.contains(2) && s.anchor == 2);
        hl::selectionClick(s, order, 5, true);  // range 2..5
        CHECK(s.ids.size() == 4 && s.contains(3) && s.contains(5));
        hl::selectionClick(s, order, 1, true);  // extends from anchor 2 to 1
        CHECK(s.ids.size() == 5 && s.contains(1));
        hl::selectionClick(s, order, 3, false);  // toggle off
        CHECK(!s.contains(3) && s.anchor == 3);
        std::vector<int64_t> o2 = hl::selectionOrdered(s, order);
        CHECK((o2 == std::vector<int64_t>{1, 2, 4, 5}));
        hl::selectionPrune(s, {1, 2, 3});  // 4, 5 deleted
        CHECK((hl::selectionOrdered(s, order) == std::vector<int64_t>{1, 2}));
        hl::selectionClear(s);
        CHECK(!s.active() && s.anchor == 0);
        // Toggling the last one off leaves no anchor.
        hl::selectionClick(s, order, 4, false);
        hl::selectionClick(s, order, 4, false);
        CHECK(!s.active() && s.anchor == 0);
        // Shift without an anchor is a plain toggle.
        hl::selectionClick(s, order, 6, true);
        CHECK(s.ids.size() == 1 && s.contains(6));

        Message photo = msg(3);
        photo.media.kind = "photo";
        photo.media.caption = "sunset";
        photo.text = "[Photo] sunset";
        Chat c = chatWith(1, "Chat", {msg(1, false, "hello"), msg(2, true, "hi"), photo,
                                       msg(4, false, "")});
        CHECK(hl::selectionCopyText(c, {1, 2, 3, 4}) == "hello\n\nhi\n\nsunset");
        // Revoke rules.
        CHECK(hl::canRevoke(c, {1, 2}));  // private chat: any message
        Chat g = chatWith(2, "Group", {msg(1, false), msg(2, true)});
        CHECK(!hl::canRevoke(g, {1, 2}));
        CHECK(hl::canRevoke(g, {2}));
        Chat saved = chatWith(3, "Saved", {msg(1, true)});
        CHECK(!hl::canRevoke(saved, {1}));
        Chat secret = chatWith(4, "Secret", {msg(1, false)});
        CHECK(hl::canRevoke(secret, {1}));
        CHECK(!hl::canRevoke(c, {}));
        CHECK(hl::canCopyLink(g));
        CHECK(hl::canCopyLink(chatWith(5, "Channel", {})));
        CHECK(!hl::canCopyLink(c));
        CHECK(!hl::canCopyLink(saved));
    }

    // --------------------------------------------------- unread boundary
    {
        Chat c = chatWith(1, "Chat", {msg(1), msg(2, true), msg(3), msg(4), msg(5, true)});
        c.unread = 0;
        CHECK(hl::firstUnreadId(c) == 0);
        c.unread = 2;  // no read position: 2nd incoming from the end
        CHECK(hl::firstUnreadId(c) == 3);
        c.lastReadInbox = 3;
        CHECK(hl::firstUnreadId(c) == 4);
    }

    // --------------------------------------------------- typing throttle
    {
        hl::TypingThrottle t;
        CHECK(hl::typingOnEdit(t, 7, true, 1000) == hl::TypingSignal::Typing);
        CHECK(hl::typingOnEdit(t, 7, true, 2000) == hl::TypingSignal::None);
        CHECK(hl::typingOnEdit(t, 7, true, 5999) == hl::TypingSignal::None);
        CHECK(hl::typingOnEdit(t, 7, true, 6000) == hl::TypingSignal::Typing);
        CHECK(hl::typingOnEdit(t, 7, false, 6100) == hl::TypingSignal::Cancel);
        CHECK(hl::typingOnEdit(t, 7, false, 6200) == hl::TypingSignal::None);
        CHECK(hl::typingOnEdit(t, 7, true, 6300) == hl::TypingSignal::Typing);
        CHECK(hl::typingOnSendOrLeave(t) == hl::TypingSignal::Cancel);
        CHECK(hl::typingOnSendOrLeave(t) == hl::TypingSignal::None);
        // A different chat starts fresh.
        hl::typingOnEdit(t, 7, true, 7000);
        CHECK(hl::typingOnEdit(t, 8, true, 7100) == hl::TypingSignal::Typing);
    }

    // --------------------------------------------------- cloud drafts
    {
        hl::DraftSync d;
        hl::draftCloudReceived(d, 5, "");
        hl::draftEdited(d, 5, "hel", 0, 1000);
        CHECK(!hl::draftTick(d, 2000).save);  // debounce
        hl::draftEdited(d, 5, "hello", 0, 2000);
        CHECK(!hl::draftTick(d, 3000).save);
        hl::DraftSave s = hl::draftTick(d, 3500);
        CHECK(s.save && s.chatId == 5 && s.text == "hello");
        CHECK(!hl::draftTick(d, 9000).save);  // nothing new
        // Typing back to what the cloud has saves nothing.
        hl::draftEdited(d, 5, "hello", 0, 10000);
        CHECK(!hl::draftTick(d, 20000).save);
        // Leaving the chat flushes immediately.
        hl::draftEdited(d, 5, "hello there", 12, 21000);
        hl::DraftSave f = hl::draftFlush(d);
        CHECK(f.save && f.text == "hello there" && f.replyToId == 12);
        CHECK(!hl::draftFlush(d).save);
        // Clearing the composer clears the cloud draft once.
        hl::draftEdited(d, 5, "", 0, 30000);
        hl::DraftSave c = hl::draftTick(d, 32000);
        CHECK(c.save && c.text.empty());
        // Restore: Local wins, Cloud fills an empty composer.
        Session session;
        Chat ch = chatWith(9, "Chat", {});
        session.addChat(ch);
        CHECK(hl::draftToRestore(session, 9).empty());
        Json dm = Json::makeObj();
        dm.set("@type", Json::makeStr("draftMessage"));
        Json content = Json::makeObj();
        content.set("@type", Json::makeStr("draftMessageContentText"));
        Json ft = Json::makeObj();
        ft.set("@type", Json::makeStr("formattedText"));
        ft.set("text", Json::makeStr("from phone"));
        content.set("text", ft);
        dm.set("content", content);
        session.applyCloudDraft(9, dm);
        CHECK(hl::draftToRestore(session, 9) == "from phone");
        telim::data::Draft local;
        local.text = "typed here";
        session.setDraft(9, telim::data::DraftKey{telim::data::DraftKind::Local, 0, 0}, local);
        CHECK(hl::draftToRestore(session, 9) == "typed here");
    }

    // --------------------------------------------------- geometry
    {
        auto charW = [](const std::string &s) { return (float)s.size() * 10.0f; };
        std::vector<std::string> l = hl::wrapText("aaa bbb ccc", 75, charW);
        CHECK(l.size() == 2 && l[0] == "aaa bbb" && l[1] == "ccc");
        l = hl::wrapText("line one\nline two", 1000, charW);
        CHECK(l.size() == 2 && l[1] == "line two");
        l = hl::wrapText("abcdefghij", 40, charW);  // overlong word splits
        CHECK(l.size() == 3 && l[0] == "abcd" && l[2] == "ij");
        l = hl::wrapText("", 100, charW);
        CHECK(l.size() == 1 && l[0].empty());
        l = hl::wrapText("a\n\nb", 100, charW);
        CHECK(l.size() == 3 && l[1].empty());
        // UTF-8 is split on code points, never inside one.
        l = hl::wrapText("ééééé", 20, charW);  // 2 bytes each = 20 px
        CHECK(l.size() == 5 && l[0] == "é");

        CHECK(near(hl::bubbleMaxWidth(1000, true), 560));
        CHECK(near(hl::bubbleMaxWidth(500, true), 400));
        CHECK(near(hl::bubbleMaxWidth(1000, false), hl::kAlbumWidth + 24));
        float h = 0;
        std::vector<hl::Cell> g1 = hl::albumGrid(1, 300, 3, &h);
        CHECK(g1.size() == 1 && near(g1[0].w, 300) && h > 0);
        std::vector<hl::Cell> g4 = hl::albumGrid(4, 300, 3, &h);
        CHECK(g4.size() == 4 && near(g4[1].x, g4[0].w + 3) && g4[2].y > 0);
        for (int n = 1; n <= 10; n++) {
            std::vector<hl::Cell> g = hl::albumGrid(n, 330, 3, &h);
            CHECK((int)g.size() == n);
            for (const hl::Cell &c : g) CHECK(c.x >= 0 && c.x + c.w <= 330.5f);
        }
        CHECK(hl::albumGrid(14, 330, 3, &h).size() == 10);
        CHECK(hl::albumGrid(0, 330, 3, &h).empty());
        // Waveform: raw samples (mock) and TDLib's base64 5-bit packing.
        std::vector<uint8_t> raw = {0, 31, 0, 31};
        std::vector<float> w = hl::waveformBars(raw, 2);
        CHECK(w.size() == 2 && near(w[0], 1.0f) && near(w[1], 1.0f));
        // Samples 31,0,31,0 packed little-endian in 5 bits:
        // bits: 11111 00000 11111 00000 -> bytes 0x1F, 0x7C, 0x00 -> "H3wA"
        std::string b64 = "H3wA";
        std::vector<uint8_t> packed(b64.begin(), b64.end());
        std::vector<float> w2 = hl::waveformBars(packed, 4);
        CHECK(w2.size() == 4 && near(w2[0], 1.0f) && w2[1] < 0.2f && near(w2[2], 1.0f));
        CHECK(hl::waveformBars({}, 3).size() == 3);
        CHECK(hl::hashMix(0, std::string("a")) != hl::hashMix(0, std::string("b")));
    }

    // --------------------------------------------------- Session paging
    {
        Session s;
        Chat c = chatWith(1, "Group", {});
        s.addChat(c);
        for (int64_t i = 100; i <= 110; i++) s.addMessage(1, msg(i));
        const Chat *cc = s.chat(1);
        int serial = cc->historyPageSerial;
        // Older page (duplicates of 100 dropped), prepended in id order.
        s.mergeHistoryMessages(1, {msg(99), msg(97), msg(98), msg(100)}, Dir::Older);
        CHECK(ids(*cc).front() == 97 && ids(*cc)[3] == 100 && cc->messages.size() == 14);
        CHECK(cc->historyPageSerial == serial + 1);
        CHECK(!cc->historyAtStart);
        // Empty older page marks the start.
        s.mergeHistoryMessages(1, {msg(97)}, Dir::Older);
        CHECK(cc->historyAtStart);
        // A local echo (temp id < 0) stays after the server messages.
        s.addMessage(1, msg(-5, true, "sending"));
        s.mergeHistoryMessages(1, {msg(111)}, Dir::Newer);
        CHECK(ids(*cc).back() == -5 && ids(*cc)[cc->messages.size() - 2] == 111);
        // Around page with no overlap replaces the window (detached).
        s.mergeHistoryMessages(1, {msg(10), msg(11), msg(12)}, Dir::Around);
        CHECK(cc->messages.size() == 3 && !cc->historyAtEnd && !cc->historyAtStart);
        // While detached, a live incoming message does not land in the
        // window (it would leave a gap) but the chat row updates.
        Json live = tlMessage(1, 200);
        s.applyNewMessage(live, false);
        CHECK(cc->messages.size() == 3 && cc->lastMessageId == 200);
        // Newer pages walk back down; reaching lastMessageId = at end.
        s.mergeHistoryMessages(1, {msg(13), msg(200)}, Dir::Newer);
        CHECK(cc->historyAtEnd);
        // Latest replaces the window and marks the end.
        s.mergeHistoryMessages(1, {msg(198), msg(199), msg(200)}, Dir::Latest);
        CHECK(cc->messages.size() == 3 && cc->historyAtEnd);
        // Overlapping around page merges instead of replacing.
        s.mergeHistoryMessages(1, {msg(196), msg(197), msg(198)}, Dir::Around);
        CHECK(cc->messages.size() == 5 && ids(*cc).front() == 196);
        // Window cap trims the side away from the load.
        {
            Session s2;
            s2.addChat(chatWith(2, "Group", {}));
            for (int64_t i = 5000; i < 5005; i++) s2.addMessage(2, msg(i));
            std::vector<Message> big;
            for (int64_t i = 1; i <= Session::kMaxMessages; i++) big.push_back(msg(i));
            s2.mergeHistoryMessages(2, big, Dir::Older);
            const Chat *c2 = s2.chat(2);
            CHECK((int)c2->messages.size() == Session::kMaxMessages);
            CHECK(ids(*c2).front() == 1 && !c2->historyAtEnd);  // newest trimmed
        }
        // media_album_id is parsed from the TDLib message.
        Json am = tlMessage(1, 5000);
        am.set("media_album_id", Json::makeStr("123456789"));
        Json page = Json::makeArr();
        page.push(am);
        s.mergeHistoryPage(1, page, Dir::Newer);
        bool found = false;
        for (const Message &m : cc->messages)
            if (m.id == 5000) found = m.mediaAlbumId == 123456789;
        CHECK(found);
    }

    // --------------------------------------------------- ApiWrap routing
    {
        Session session;
        Chat c = chatWith(5, "Channel", {});
        session.addChat(c);
        for (int64_t i = 50; i <= 60; i++) session.addMessage(5, msg(i));
        telim::TdClient td;
        telim::ApiWrap api(td, session);
        int64_t ex = api.requestHistoryPage(5, 50, 0, 50, 0);
        Json page = Json::makeObj();
        page.set("@type", Json::makeStr("messages"));
        page.set("@extra", Json::makeInt(ex));
        Json arr = Json::makeArr();
        arr.push(tlMessage(5, 49));
        arr.push(tlMessage(5, 48));
        page.set("messages", arr);
        api.handleUpdates({page}, 5);
        const Chat *cc = session.chat(5);
        CHECK(cc->messages.size() == 13 && cc->messages.front().id == 48);
        // An error settles the request (serial bumps) without changes.
        int serial = cc->historyPageSerial;
        int64_t ex2 = api.requestHistoryPage(5, 48, 0, 50, 0);
        Json err = Json::makeObj();
        err.set("@type", Json::makeStr("error"));
        err.set("@extra", Json::makeInt(ex2));
        err.set("code", Json::makeInt(400));
        err.set("message", Json::makeStr("CHAT_ACCESS"));
        api.handleUpdates({err}, 5);
        CHECK(cc->historyPageSerial == serial + 1 && cc->messages.size() == 13);
        // Around page (direction 2) routed as Around.
        int64_t ex3 = api.requestHistoryPage(5, 10, -25, 50, 2);
        Json around = Json::makeObj();
        around.set("@type", Json::makeStr("messages"));
        around.set("@extra", Json::makeInt(ex3));
        Json arr3 = Json::makeArr();
        arr3.push(tlMessage(5, 10));
        around.set("messages", arr3);
        api.handleUpdates({around}, 5);
        CHECK(cc->messages.size() == 1 && !cc->historyAtEnd);
        // getMessageLink answers.
        CHECK(!api.takeMessageLink().ready);
        int64_t lx = api.getMessageLink(5, 10);
        api.trackMessageLink(lx);
        Json link = Json::makeObj();
        link.set("@type", Json::makeStr("messageLink"));
        link.set("@extra", Json::makeInt(lx));
        link.set("link", Json::makeStr("https://t.me/somechannel/10"));
        link.set("is_public", Json::makeBool(true));
        api.handleUpdates({link}, 5);
        telim::ApiWrap::MessageLinkResult r = api.takeMessageLink();
        CHECK(r.ready && r.ok && r.link == "https://t.me/somechannel/10");
        CHECK(!api.takeMessageLink().ready);  // consumed
        int64_t lx2 = api.getMessageLink(5, 11);
        api.trackMessageLink(lx2);
        Json lerr = Json::makeObj();
        lerr.set("@type", Json::makeStr("error"));
        lerr.set("@extra", Json::makeInt(lx2));
        lerr.set("message", Json::makeStr("Public message links are available only for supergroups and channel posts"));
        api.handleUpdates({lerr}, 5);
        r = api.takeMessageLink();
        CHECK(r.ready && !r.ok && !r.link.empty());
    }

    // --------------------------------------------------- context menu
    {
        Message m = msg(3, true, "hi");
        telim::menu::Menu withLink = telim::menu::messageContextMenu(m, true, true);
        telim::menu::Menu noLink = telim::menu::messageContextMenu(m, true, false);
        auto has = [](const telim::menu::Menu &menu, telim::menu::MenuAction a) {
            for (const auto &it : menu.items)
                if (it.action == (int)a) return true;
            return false;
        };
        CHECK(has(withLink, telim::menu::MenuAction::kCopyLink));
        CHECK(has(withLink, telim::menu::MenuAction::kSelect));
        CHECK(!has(noLink, telim::menu::MenuAction::kCopyLink));
        CHECK(has(noLink, telim::menu::MenuAction::kSelect));
        CHECK(has(noLink, telim::menu::MenuAction::kEdit));
        // The two-argument form is unchanged (no Select / link).
        telim::menu::Menu legacy = telim::menu::messageContextMenu(m, true);
        CHECK(!has(legacy, telim::menu::MenuAction::kSelect));
    }

    // ------------------------------------------- row cache (performance)
    // The view rebuilds its rows from the whole window only when the
    // gate fires: a still window (any number of frames) never does.
    {
        telim::data::Chat c;
        c.id = 77;
        c.messages.reserve(4000);  // keep storage stable for the test
        for (int i = 1; i <= 3000; i++) {
            telim::data::Message m;
            m.id = i;
            m.chatId = 77;
            m.senderId = i % 3;
            m.date = 1700000000 + i * 60;
            m.text = "message " + std::to_string(i);
            c.messages.push_back(m);
        }
        hl::RowCacheGate g;
        CHECK(g.needsRebuild(c, 1));    // first frame builds
        for (int f = 0; f < 120; f++)   // two seconds of frames
            CHECK(!g.needsRebuild(c, 1));
        CHECK(g.rebuilds == 1);
        // An edit (text), a status change, a reaction, a caption each
        // invalidate exactly once.
        c.messages[1500].text = "edited";
        CHECK(g.needsRebuild(c, 1));
        CHECK(!g.needsRebuild(c, 1));
        c.messages[10].status = telim::data::Message::Status::Read;
        CHECK(g.needsRebuild(c, 1));
        c.messages[20].reactions.push_back({"\xF0\x9F\x91\x8D", 1, true});
        CHECK(g.needsRebuild(c, 1));
        c.messages[20].reactions[0].count = 2;
        CHECK(g.needsRebuild(c, 1));
        c.messages[30].media.caption = "cap";
        CHECK(g.needsRebuild(c, 1));
        c.messages[40].edited = true;
        CHECK(g.needsRebuild(c, 1));
        // Window changes: a new message, an older page (prepend), a
        // trimmed front.
        telim::data::Message nm;
        nm.id = 3001;
        nm.date = 1800000000;
        c.messages.push_back(nm);
        CHECK(g.needsRebuild(c, 1));
        c.messages.insert(c.messages.begin(), telim::data::Message{});
        c.messages.front().id = -5;
        CHECK(g.needsRebuild(c, 1));
        c.messages.erase(c.messages.begin());
        CHECK(g.needsRebuild(c, 1));
        CHECK(!g.needsRebuild(c, 1));
        // Media download progress does not rebuild rows (the per-row
        // layout signature covers it).
        c.messages[50].media.downloadedSize = 1234;
        CHECK(!g.needsRebuild(c, 1));
        // Outside inputs (unread bar, day, scale) and an explicit
        // invalidation (chat switch) rebuild.
        CHECK(g.needsRebuild(c, 2));
        g.invalidate();
        CHECK(g.needsRebuild(c, 2));
        // Another chat with identical messages is still a rebuild.
        telim::data::Chat d = c;
        d.id = 78;
        CHECK(g.needsRebuild(d, 2));
        // Reallocated storage (views hold pointers) rebuilds.
        telim::data::Chat e;
        e.id = 78;
        e.messages = d.messages;
        CHECK(e.messages.data() != d.messages.data());
        CHECK(g.needsRebuild(e, 2));
        // Cheap enough to run every frame on a full window.
        auto t0 = std::chrono::steady_clock::now();
        for (int f = 0; f < 60; f++) (void)hl::windowFingerprint(c);
        double ms = std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - t0).count() / 60;
        std::printf("row cache: fingerprint of %zu messages %.3f ms\n",
                    c.messages.size(), ms);
        CHECK(ms < 5.0);
    }

    std::printf("history_core: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
