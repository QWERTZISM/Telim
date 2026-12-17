// Telim — batch 3 tests: composer formatting parser + entities, the
// composer state machine (rights, slow mode, channel bar), the voice
// record gesture, waveform packing (round trip with the history view's
// decoder), Opus/OGG encoding, clipboard paste, field growth, the
// Enter-newline race, in-chat search navigation, and ApiWrap routing of
// the new TDLib objects (send-as, member status, slow mode).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "apiwrap/api_wrap.h"
#include "data/model.h"
#include "media/voice_recorder.h"
#include "tdlib_client.h"
#include "ui/completion.h"
#include "ui/composer.h"
#include "ui/history_list.h"

static int failures = 0;
static int checks = 0;
#define CHECK(cond) do { \
    checks++; \
    if (!(cond)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } \
} while (0)

namespace {

namespace cp = telim::composer;
using telim::Json;
using telim::data::Chat;
using telim::data::Message;
using telim::data::Session;

const cp::Entity *findEntity(const cp::FormattedText &ft, const char *type) {
    for (const cp::Entity &e : ft.entities)
        if (e.type == type) return &e;
    return nullptr;
}

void testParser() {
    {
        cp::FormattedText ft = cp::parseMarkup("plain text");
        CHECK(ft.text == "plain text" && ft.entities.empty());
        CHECK(!cp::hasFormatting("plain text"));
    }
    {
        cp::FormattedText ft = cp::parseMarkup("a **bold** b");
        CHECK(ft.text == "a bold b");
        const cp::Entity *e = findEntity(ft, "textEntityTypeBold");
        CHECK(e && e->offset == 2 && e->length == 4);
    }
    {
        cp::FormattedText ft = cp::parseMarkup(
            "__i__ ++u++ ~~s~~ ||sp|| `c`");
        CHECK(ft.text == "i u s sp c");
        CHECK(findEntity(ft, "textEntityTypeItalic")->offset == 0);
        CHECK(findEntity(ft, "textEntityTypeUnderline")->offset == 2);
        CHECK(findEntity(ft, "textEntityTypeStrikethrough")->offset == 4);
        const cp::Entity *sp = findEntity(ft, "textEntityTypeSpoiler");
        CHECK(sp && sp->offset == 6 && sp->length == 2);
        const cp::Entity *c = findEntity(ft, "textEntityTypeCode");
        CHECK(c && c->offset == 9 && c->length == 1);
        CHECK(ft.entities.size() == 5);
    }
    {
        // Nested: bold around italic.
        cp::FormattedText ft = cp::parseMarkup("**x __y__ z**");
        CHECK(ft.text == "x y z");
        const cp::Entity *b = findEntity(ft, "textEntityTypeBold");
        const cp::Entity *i = findEntity(ft, "textEntityTypeItalic");
        CHECK(b && b->offset == 0 && b->length == 5);
        CHECK(i && i->offset == 2 && i->length == 1);
        CHECK(ft.entities[0].type == "textEntityTypeBold");  // longer first
    }
    {
        cp::FormattedText ft = cp::parseMarkup("see [the docs](https://t.me/x) now");
        CHECK(ft.text == "see the docs now");
        const cp::Entity *l = findEntity(ft, "textEntityTypeTextUrl");
        CHECK(l && l->offset == 4 && l->length == 8 && l->url == "https://t.me/x");
    }
    {
        // Unclosed markers stay literal; escapes are literal.
        CHECK(cp::parseMarkup("**open").text == "**open");
        CHECK(cp::parseMarkup("2 ** 3").entities.empty());
        CHECK(cp::parseMarkup("\\*\\*no\\*\\*").text == "**no**");
        CHECK(cp::parseMarkup("****").text == "****");
        CHECK(cp::parseMarkup("[x](has space)").entities.empty());
    }
    {
        // UTF-16 offsets: emoji (astral) count 2, Cyrillic 1.
        cp::FormattedText ft = cp::parseMarkup("\xF0\x9F\x98\x80 **\xD0\xB4\xD0\xB0**");
        const cp::Entity *b = findEntity(ft, "textEntityTypeBold");
        CHECK(b && b->offset == 3 && b->length == 2);
        CHECK(cp::utf16Length("\xF0\x9F\x98\x80") == 2);
        CHECK(cp::utf16Length("abc") == 3);
    }
    {
        cp::FormattedText ft = cp::parseMarkup("```cpp\nint x;\n```");
        const cp::Entity *p = findEntity(ft, "textEntityTypePreCode");
        CHECK(ft.text == "int x;" && p && p->language == "cpp");
        cp::FormattedText ft2 = cp::parseMarkup("```\nline1\nline2\n```");
        CHECK(ft2.text == "line1\nline2" &&
              findEntity(ft2, "textEntityTypePre") != nullptr);
    }
    {
        Json j = cp::formattedTextJson(cp::parseMarkup("**a** [b](https://x.y)"));
        CHECK(j.tdType() == "formattedText");
        CHECK(j.find("text")->asString() == "a b");
        const Json *ents = j.find("entities");
        CHECK(ents && ents->isArray() && ents->arr.size() == 2);
        CHECK(ents->arr[1].find("type")->find("url")->asString() == "https://x.y");
        CHECK(ents->arr[0].find("type")->tdType() == "textEntityTypeBold");
    }
}

void testApplyFormat() {
    cp::WrapResult r = cp::applyFormat("hello world", 6, 11, cp::Format::Bold);
    CHECK(r.text == "hello **world**" && r.selStart == 8 && r.selEnd == 13);
    // Toggle back off.
    cp::WrapResult r2 = cp::applyFormat(r.text, r.selStart, r.selEnd, cp::Format::Bold);
    CHECK(r2.text == "hello world" && r2.selStart == 6 && r2.selEnd == 11);
    // Reversed selection (anchor after cursor) and empty selection.
    CHECK(cp::applyFormat("ab", 2, 0, cp::Format::Italic).text == "__ab__");
    cp::WrapResult e = cp::applyFormat("x", 1, 1, cp::Format::Strike);
    CHECK(e.text == "x~~~~" && e.selStart == 3 && e.selEnd == 3);
    cp::WrapResult l = cp::applyFormat("go here", 3, 7, cp::Format::Link);
    CHECK(l.text == "go [here](https://)");
    CHECK(l.text.substr((size_t)l.selStart, (size_t)(l.selEnd - l.selStart)) == "https://");
    CHECK(cp::applyFormat("a\nb", 0, 3, cp::Format::Mono).text == "```\na\nb\n```");
    CHECK(cp::applyFormat("ab", 0, 2, cp::Format::Mono).text == "`ab`");
    CHECK(cp::applyFormat("ab", 0, 2, cp::Format::Spoiler).text == "||ab||");
    CHECK(cp::applyFormat("ab", 0, 2, cp::Format::Underline).text == "++ab++");
    // Out-of-range selection clamps.
    CHECK(cp::applyFormat("ab", -5, 99, cp::Format::Bold).text == "**ab**");
    // Round trip: wrapped text parses to the intended entity.
    cp::FormattedText ft = cp::parseMarkup(r.text);
    CHECK(ft.text == "hello world" && findEntity(ft, "textEntityTypeBold")->offset == 6);
    cp::Format f;
    CHECK(cp::formatForShortcut('B', true, false, f) && f == cp::Format::Bold);
    CHECK(cp::formatForShortcut('I', true, false, f) && f == cp::Format::Italic);
    CHECK(cp::formatForShortcut('U', true, false, f) && f == cp::Format::Underline);
    CHECK(cp::formatForShortcut('K', true, false, f) && f == cp::Format::Link);
    CHECK(cp::formatForShortcut('X', true, true, f) && f == cp::Format::Strike);
    CHECK(cp::formatForShortcut('M', true, true, f) && f == cp::Format::Mono);
    CHECK(cp::formatForShortcut('P', true, true, f) && f == cp::Format::Spoiler);
    CHECK(!cp::formatForShortcut('X', true, false, f));  // plain Ctrl+X = cut
    CHECK(!cp::formatForShortcut('B', false, false, f));
}

void testComposerState() {
    double now = 1000000;
    cp::Rights r;
    r.kind = "Chat";
    cp::Availability a = cp::availability(r, now);
    CHECK(a.block == cp::Block::None && a.canType());
    CHECK(cp::composerMode(a, false, cp::RecState::Idle) == cp::Mode::Empty);
    CHECK(cp::composerMode(a, true, cp::RecState::Idle) == cp::Mode::Text);
    CHECK(cp::trailingControl(cp::Mode::Empty, a) == "mic");
    CHECK(cp::trailingControl(cp::Mode::Text, a) == "send");
    CHECK(cp::composerMode(a, true, cp::RecState::Recording) == cp::Mode::Recording);
    CHECK(cp::composerMode(a, false, cp::RecState::Locked) == cp::Mode::Locked);

    // Channel: follower -> Mute/Unmute bar; not joined -> Join;
    // admin with post right / creator -> composer.
    r = cp::Rights{};
    r.kind = "Channel";
    r.member = cp::Member::Member;
    a = cp::availability(r, now);
    CHECK(a.block == cp::Block::ChannelBar && a.action == "Mute" && !a.canType());
    r.muted = true;
    CHECK(cp::availability(r, now).action == "Unmute");
    r.member = cp::Member::Left;
    a = cp::availability(r, now);
    CHECK(a.block == cp::Block::JoinChannel && a.action == "Join");
    r.member = cp::Member::Admin;
    r.canPostMessages = false;
    CHECK(cp::availability(r, now).block == cp::Block::ChannelBar);
    r.canPostMessages = true;
    CHECK(cp::availability(r, now).block == cp::Block::None);
    r.member = cp::Member::Creator;
    CHECK(cp::availability(r, now).block == cp::Block::None);
    r.member = cp::Member::Banned;
    CHECK(cp::availability(r, now).block == cp::Block::Banned);

    // Groups: permissions, restriction, slow mode; admins bypass.
    r = cp::Rights{};
    r.kind = "Group";
    r.member = cp::Member::Member;
    r.canSendBasic = false;
    a = cp::availability(r, now);
    CHECK(a.block == cp::Block::NoRights && !a.text.empty());
    CHECK(cp::composerMode(a, true, cp::RecState::Idle) == cp::Mode::Disabled);
    CHECK(cp::trailingControl(cp::Mode::Disabled, a).empty());
    r.member = cp::Member::Admin;
    CHECK(cp::availability(r, now).block == cp::Block::None);
    r = cp::Rights{};
    r.kind = "Group";
    r.member = cp::Member::Restricted;
    r.memberCanSendBasic = false;
    r.restrictedUntil = (int64_t)now + 125;
    a = cp::availability(r, now);
    CHECK(a.block == cp::Block::Restricted && a.secondsLeft == 125 &&
          a.text.find("2:05") != std::string::npos);
    r.restrictedUntil = 0;
    CHECK(cp::availability(r, now).text == "You are restricted from writing here");
    r = cp::Rights{};
    r.kind = "Group";
    r.member = cp::Member::Left;
    CHECK(cp::availability(r, now).block == cp::Block::JoinGroup);
    r = cp::Rights{};
    r.kind = "Group";
    r.member = cp::Member::Member;
    r.slowModeDelay = 60;
    r.slowModeExpiresAt = now + 41.2;
    a = cp::availability(r, now);
    CHECK(a.block == cp::Block::SlowMode && a.secondsLeft == 42 && a.canType());
    CHECK(cp::composerMode(a, true, cp::RecState::Idle) == cp::Mode::Text);
    CHECK(cp::trailingControl(cp::Mode::Text, a) == "slowmode");
    CHECK(cp::availability(r, now + 50).block == cp::Block::None);
    r.member = cp::Member::Creator;
    CHECK(cp::availability(r, now).block == cp::Block::None);
    CHECK(cp::clockLabel(0) == "0:00" && cp::clockLabel(75) == "1:15" &&
          cp::clockLabel(3725) == "1:02:05" && cp::clockLabel(-3) == "0:00");
}

void testRecordGesture() {
    cp::RecordGesture g;
    // Hold and release after 2 s -> send.
    CHECK(cp::recordPress(g, 100, 100, 10.0).start);
    CHECK(!cp::recordPress(g, 100, 100, 10.1).start);  // already recording
    cp::recordMove(g, 98, 101);
    cp::RecordOutcome o = cp::recordRelease(g, 12.0);
    CHECK(o.send && g.state == cp::RecState::Idle);
    // Quick click -> locked, then the send button sends.
    cp::recordPress(g, 100, 100, 20.0);
    o = cp::recordRelease(g, 20.1);
    CHECK(o.locked && g.state == cp::RecState::Locked);
    CHECK(!cp::recordRelease(g, 20.2).send);  // release ignored when locked
    o = cp::recordSendLocked(g, 25.0);
    CHECK(o.send && g.state == cp::RecState::Idle);
    // Drag up locks.
    cp::recordPress(g, 100, 100, 30.0);
    o = cp::recordMove(g, 100, 100 - cp::kLockDistance - 1);
    CHECK(o.locked && g.state == cp::RecState::Locked);
    o = cp::recordCancelLocked(g);
    CHECK(o.cancel && g.state == cp::RecState::Idle);
    // Slide left cancels; progress grows on the way.
    cp::recordPress(g, 300, 100, 40.0);
    cp::recordMove(g, 240, 100);
    CHECK(cp::cancelProgress(g) > 0.45f && cp::cancelProgress(g) < 0.55f);
    o = cp::recordMove(g, 300 - cp::kCancelDistance, 100);
    CHECK(o.cancel && o.reason == "cancelled" && g.state == cp::RecState::Idle);
    // Held but moved and released too early -> too short.
    cp::recordPress(g, 100, 100, 50.0);
    cp::recordMove(g, 80, 100);
    o = cp::recordRelease(g, 50.2);
    CHECK(o.cancel && o.reason == "too short");
    // Esc cancels in both states; Esc while idle does nothing.
    cp::recordPress(g, 100, 100, 60.0);
    CHECK(cp::recordEscape(g).cancel);
    CHECK(!cp::recordEscape(g).cancel);
    cp::recordPress(g, 100, 100, 70.0);
    cp::recordRelease(g, 70.1);
    CHECK(cp::recordEscape(g).cancel && g.state == cp::RecState::Idle);
    // Locked send before the minimum length is discarded.
    cp::recordPress(g, 100, 100, 80.0);
    cp::recordRelease(g, 80.1);
    o = cp::recordSendLocked(g, 80.3);
    CHECK(o.cancel && o.reason == "too short");
}

void testWaveform() {
    std::vector<uint8_t> v = {0, 31, 7, 16, 1, 30, 15, 8, 9, 31, 2};
    std::vector<uint8_t> packed = cp::packWaveform5(v);
    CHECK(packed.size() == (v.size() * 5 + 7) / 8);
    CHECK(cp::unpackWaveform5(packed, v.size()) == v);
    // 100 samples -> 63 bytes, TDLib's size for a full waveform.
    std::vector<uint8_t> full(100);
    for (int i = 0; i < 100; i++) full[(size_t)i] = (uint8_t)((i * 7) % 32);
    std::vector<uint8_t> fp = cp::packWaveform5(full);
    CHECK(fp.size() == 63);
    CHECK(cp::unpackWaveform5(fp, 100) == full);
    // Base64 + the history view's decoder read the same samples back.
    std::string b64 = cp::base64Encode(fp);
    std::vector<uint8_t> asBytes(b64.begin(), b64.end());
    std::vector<float> bars = telim::history_list::waveformBars(asBytes, 100);
    CHECK(bars.size() == 100);
    int mismatches = 0;
    for (int i = 0; i < 100; i++)
        // waveformBars keeps a 0.12 minimum bar height for quiet samples.
        if (std::fabs(bars[(size_t)i] - std::max(0.12f, full[(size_t)i] / 31.0f)) > 0.02f) mismatches++;
    CHECK(mismatches == 0);
    CHECK(cp::base64Encode({'M', 'a', 'n'}) == "TWFu");
    CHECK(cp::base64Encode({'M', 'a'}) == "TWE=");
    CHECK(cp::base64Encode({'M'}) == "TQ==");
    // Levels -> 5-bit samples normalised to the loudest chunk.
    std::vector<float> levels;
    for (int i = 0; i < 400; i++) levels.push_back(i < 200 ? 0.1f : 0.5f);
    std::vector<uint8_t> w = cp::waveformFromLevels(levels, 100);
    CHECK(w.size() == 100 && w[0] == 6 && w[99] == 31);
    CHECK(cp::waveformFromLevels({}, 100) == std::vector<uint8_t>(100, 0));
    CHECK(cp::waveformFromLevels({0.2f}, 4).size() == 4);
    // chunkLevels: peak per chunk.
    std::vector<int16_t> pcm = {0, 100, -32767, 5, 0, 0};
    std::vector<float> cl = telim::media::chunkLevels(pcm.data(), pcm.size(), 3);
    CHECK(cl.size() == 2 && std::fabs(cl[0] - 1.0f) < 1e-4 && cl[1] < 0.001f);
}

void testVoiceEncode() {
    // A 1.5 s tone through the recorder's test feed -> OGG/Opus file.
    telim::media::VoiceRecorder rec;
    std::vector<int16_t> pcm(72000);
    for (size_t i = 0; i < pcm.size(); i++)
        pcm[i] = (int16_t)(10000 * std::sin(2 * M_PI * 440.0 * (double)i / 48000) *
                           (i < 36000 ? 0.3 : 1.0));
    rec.feedForTest(pcm);
    std::string path = (std::filesystem::temp_directory_path() /
                        "telim-test-voice.ogg").string();
    telim::media::VoiceRecorder::Result r = rec.finish(path);
    CHECK(r.ok);
    CHECK(r.durationSeconds == 2);  // 1.5 s rounds to 2
    CHECK(r.waveform.size() == 100);
    CHECK(r.waveform.back() == 31 && r.waveform.front() < 15);
    std::string codec;
    double d = telim::media::probeDurationSeconds(path, &codec);
    CHECK(codec == "opus");
    CHECK(d > 1.3 && d < 1.8);
    // Nothing recorded -> honest error.
    telim::media::VoiceRecorder empty;
    telim::media::VoiceRecorder::Result e = empty.finish(path + ".x");
    CHECK(!e.ok && !e.error.empty());
    std::error_code ec;
    std::filesystem::remove(path, ec);
}

void testPasteAndLayout() {
    auto exists = [](const std::string &p) {
        return p == "/tmp/a.png" || p == "/home/u/My File.pdf";
    };
    auto v = cp::pastedFilePaths("/tmp/a.png", exists);
    CHECK(v.size() == 1 && v[0] == "/tmp/a.png");
    v = cp::pastedFilePaths("copy\nfile:///tmp/a.png\r\nfile:///home/u/My%20File.pdf\n", exists);
    CHECK(v.size() == 2 && v[1] == "/home/u/My File.pdf");
    CHECK(cp::pastedFilePaths("file://localhost/tmp/a.png", exists).size() == 1);
    CHECK(cp::pastedFilePaths("hello /tmp/a.png", exists).empty());
    CHECK(cp::pastedFilePaths("/tmp/a.png\nsome text", exists).empty());
    CHECK(cp::pastedFilePaths("/tmp/missing.png", exists).empty());
    CHECK(cp::pastedFilePaths("", exists).empty());
    CHECK(cp::looksLikeImagePath("/x/y.JPG") && !cp::looksLikeImagePath("/x/y.pdf"));

    auto measure = [](const std::string &s) { return 10.0f * (float)s.size(); };
    CHECK(cp::wrappedLineCount("", 100, measure) == 1);
    CHECK(cp::wrappedLineCount("abc def", 100, measure) == 1);
    CHECK(cp::wrappedLineCount("aaaa bbbb cccc", 100, measure) == 2);
    CHECK(cp::wrappedLineCount("a\nb\nc", 100, measure) == 3);
    CHECK(cp::wrappedLineCount(std::string(35, 'x'), 100, measure) == 4);
    CHECK(cp::fieldHeight("x", 100, 20, 0, 20, 160, measure) == 20);
    CHECK(cp::fieldHeight("a\nb\nc", 100, 20, 0, 20, 160, measure) == 60);
    CHECK(cp::fieldHeight(std::string(30, '\n'), 100, 20, 0, 20, 160, measure) == 160);

    std::string out;
    CHECK(cp::stripEnterNewline("hello", "hello\n", out) && out == "hello");
    // Typed char and Enter in the same frame (the batch 2 race).
    CHECK(cp::stripEnterNewline("hell", "hello\n", out) && out == "hello");
    CHECK(cp::stripEnterNewline("hell", "hell\no", out) && out == "hello");
    CHECK(cp::stripEnterNewline("a\n", "a\n\n", out) && out == "a\n");
    CHECK(cp::stripEnterNewline("ab", "a\nb", out) && out == "ab");
    CHECK(cp::stripEnterNewline("abc", "a\nc", out) && out == "ac");  // selection
    CHECK(!cp::stripEnterNewline("abc", "abc", out));
    CHECK(!cp::stripEnterNewline("ab", "abc", out));
    CHECK(!cp::stripEnterNewline("", "", out));
}

Message msg(int64_t id, int64_t sender, const char *text) {
    Message m;
    m.id = id;
    m.senderId = sender;
    m.text = text;
    m.date = 1700000000 + id;
    return m;
}

void testSearchNavigation() {
    namespace co = telim::completion;
    Chat c;
    c.id = 7;
    c.kind = "Group";
    for (int i = 1; i <= 6; i++)
        c.messages.push_back(msg(i, i % 2 ? 101 : 102,
                                 i == 3 ? "no match" : "trip plans"));
    co::ChatSearchState s;
    s.active = true;
    std::snprintf(s.query, sizeof s.query, "trip");
    s.results = co::searchInWindowFrom(c, "trip", 0);
    CHECK(s.results.size() == 5 && s.results[0].messageId == 6);  // newest first
    s.selected = 0;
    CHECK(co::searchCounterLabel(s) == "1 of 5");
    bool more = true;
    co::searchOlder(s, &more);
    CHECK(s.selected == 1 && !more && co::searchCurrentMessageId(s) == 5);
    co::searchNewer(s);
    co::searchNewer(s);  // no wrap at the newest
    CHECK(s.selected == 0);
    for (int i = 0; i < 10; i++) co::searchOlder(s, &more);
    CHECK(s.selected == 4 && !more);  // no wrap, nothing more
    s.nextFromMessageId = 1;
    co::searchOlder(s, &more);
    CHECK(more && s.selected == 4);
    s.totalCount = 40;
    CHECK(co::searchCounterLabel(s) == "5 of 40");
    // From filter.
    auto from = co::searchInWindowFrom(c, "trip", 102);
    CHECK(from.size() == 3);
    for (const auto &m : from) CHECK(m.messageId % 2 == 0);
    CHECK(co::searchInWindowFrom(c, "", 0).empty());
    co::ChatSearchState e;
    CHECK(co::searchOlder(e, &more) == -1 && co::searchNewer(e) == -1 &&
          co::searchCounterLabel(e).empty());

    // Live response with paging: first page replaces, next page appends.
    Session session;
    session.addChat(c);
    telim::TdClient td;
    telim::ApiWrap api(td, session);
    co::ChatSearchState live;
    live.active = true;
    std::snprintf(live.query, sizeof live.query, "trip");
    int64_t ex = co::requestChatSearch(api, live, 7);
    CHECK(ex != 0 && live.pendingExtra == ex);
    auto tlMsg = [](int64_t id, const char *text) {
        Json m = Json::makeObj();
        m.set("id", Json::makeInt(id));
        Json content = Json::makeObj();
        Json t = Json::makeObj();
        t.set("text", Json::makeStr(text));
        content.set("text", t);
        m.set("content", content);
        return m;
    };
    Json page = Json::makeObj();
    page.set("@type", Json::makeStr("foundChatMessages"));
    page.set("@extra", Json::makeInt(ex));
    page.set("total_count", Json::makeInt(3));
    page.set("next_from_message_id", Json::makeInt(50));
    Json arr = Json::makeArr();
    arr.push(tlMsg(60, "trip a"));
    arr.push(tlMsg(55, "trip b"));
    page.set("messages", arr);
    CHECK(co::applyChatSearchResponse(live, session, page));
    CHECK(live.results.size() == 2 && live.selected == 0 && live.totalCount == 3 &&
          live.nextFromMessageId == 50);
    co::searchOlder(live, &more);
    co::searchOlder(live, &more);
    CHECK(more && live.selected == 1);
    int64_t ex2 = co::requestChatSearchMore(api, live, 7);
    CHECK(ex2 != 0 && live.pendingIsMore);
    CHECK(co::requestChatSearchMore(api, live, 7) == 0);  // one in flight
    Json page2 = Json::makeObj();
    page2.set("@type", Json::makeStr("foundChatMessages"));
    page2.set("@extra", Json::makeInt(ex2));
    page2.set("total_count", Json::makeInt(3));
    page2.set("next_from_message_id", Json::makeInt(0));
    Json arr2 = Json::makeArr();
    arr2.push(tlMsg(41, "trip c"));
    page2.set("messages", arr2);
    CHECK(co::applyChatSearchResponse(live, session, page2));
    CHECK(live.results.size() == 3 && live.selected == 2 &&
          co::searchCurrentMessageId(live) == 41 && live.nextFromMessageId == 0);
    CHECK(co::searchCounterLabel(live) == "3 of 3");
    // A response for a stale filter is dropped.
    live.fromUserId = 101;
    int64_t ex3 = co::requestChatSearch(api, live, 7);
    live.fromUserId = 102;
    Json stale = page;
    stale.set("@extra", Json::makeInt(ex3));
    CHECK(co::applyChatSearchResponse(live, session, stale));
    CHECK(live.results.size() == 3 && live.pendingExtra == 0);
}

void testRightsRouting() {
    Session session;
    Json chat = Json::makeObj();
    chat.set("@type", Json::makeStr("chat"));
    chat.set("id", Json::makeInt(-1001));
    chat.set("title", Json::makeStr("Club"));
    Json type = Json::makeObj();
    type.set("@type", Json::makeStr("chatTypeSupergroup"));
    type.set("supergroup_id", Json::makeInt(1001));
    type.set("is_channel", Json::makeBool(false));
    chat.set("type", type);
    Json perm = Json::makeObj();
    perm.set("can_send_basic_messages", Json::makeBool(true));
    chat.set("permissions", perm);
    session.upsertChat(chat);
    const Chat *c = session.chat(-1001);
    CHECK(c && c->supergroupId == 1001 && c->canSendBasic && c->memberStatus == 0);

    telim::TdClient td;
    telim::ApiWrap api(td, session);
    auto update = [&](const char *t) {
        Json u = Json::makeObj();
        u.set("@type", Json::makeStr(t));
        return u;
    };
    Json up = update("updateChatPermissions");
    up.set("chat_id", Json::makeInt(-1001));
    Json p2 = Json::makeObj();
    p2.set("can_send_basic_messages", Json::makeBool(false));
    up.set("permissions", p2);
    Json us = update("updateSupergroup");
    Json sg = Json::makeObj();
    sg.set("id", Json::makeInt(1001));
    Json st = Json::makeObj();
    st.set("@type", Json::makeStr("chatMemberStatusMember"));
    sg.set("status", st);
    us.set("supergroup", sg);
    Json uf = update("updateSupergroupFullInfo");
    uf.set("supergroup_id", Json::makeInt(1001));
    Json fi = Json::makeObj();
    fi.set("slow_mode_delay", Json::makeInt(30));
    fi.set("slow_mode_delay_expires_in", Json::makeNum(12.5));
    uf.set("supergroup_full_info", fi);
    api.handleUpdates({up, us, uf}, 0);
    c = session.chat(-1001);
    CHECK(!c->canSendBasic && c->memberStatus == 1 && c->slowModeDelay == 30 &&
          c->slowModeExpiresAt > 0);
    telim::composer::Rights r = [&] {
        telim::composer::Rights x;
        x.kind = c->kind;
        x.canSendBasic = c->canSendBasic;
        x.member = static_cast<telim::composer::Member>(c->memberStatus);
        return x;
    }();
    CHECK(telim::composer::availability(r, 0).block == telim::composer::Block::NoRights);

    // Admin with rights; restricted member.
    Json st2 = Json::makeObj();
    st2.set("@type", Json::makeStr("chatMemberStatusAdministrator"));
    Json rights = Json::makeObj();
    rights.set("can_post_messages", Json::makeBool(true));
    st2.set("rights", rights);
    sg.set("status", st2);
    session.applySupergroup(sg);
    CHECK(session.chat(-1001)->memberStatus == 2 && session.chat(-1001)->canPostMessages);
    Json st3 = Json::makeObj();
    st3.set("@type", Json::makeStr("chatMemberStatusRestricted"));
    st3.set("is_member", Json::makeBool(true));
    st3.set("restricted_until_date", Json::makeInt(1900000000));
    Json rp = Json::makeObj();
    rp.set("can_send_basic_messages", Json::makeBool(false));
    st3.set("permissions", rp);
    sg.set("status", st3);
    session.applySupergroup(sg);
    CHECK(session.chat(-1001)->memberStatus == 5 &&
          !session.chat(-1001)->memberCanSendBasic &&
          session.chat(-1001)->restrictedUntil == 1900000000);

    // Send-as: request -> chatMessageSenders routed by @extra.
    int64_t ex = api.getChatAvailableMessageSenders(-1001);
    Json senders = update("chatMessageSenders");
    senders.set("@extra", Json::makeInt(ex));
    Json list = Json::makeArr();
    auto sender = [](const char *t, const char *key, int64_t id, bool premium) {
        Json cs = Json::makeObj();
        Json s = Json::makeObj();
        s.set("@type", Json::makeStr(t));
        s.set(key, Json::makeInt(id));
        cs.set("sender", s);
        cs.set("needs_premium", Json::makeBool(premium));
        return cs;
    };
    list.push(sender("messageSenderUser", "user_id", 5, false));
    list.push(sender("messageSenderChat", "chat_id", -1001, true));
    senders.set("senders", list);
    api.handleUpdates({senders}, 0);
    c = session.chat(-1001);
    CHECK(c->sendAsOptions.size() == 2 && c->sendAsOptions[1].isChat &&
          c->sendAsOptions[1].needsPremium && c->sendAsOptions[1].name == "Club");
    Json ums = update("updateChatMessageSender");
    ums.set("chat_id", Json::makeInt(-1001));
    Json msid = Json::makeObj();
    msid.set("@type", Json::makeStr("messageSenderChat"));
    msid.set("chat_id", Json::makeInt(-1001));
    ums.set("message_sender_id", msid);
    api.handleUpdates({ums}, 0);
    CHECK(session.chat(-1001)->sendAsIsChat && session.chat(-1001)->sendAsId == -1001);
    CHECK(api.setChatMessageSender(-1001, -1001, true) != 0);

    // Sends: formatted text echoes the plain text; a voice note needs an
    // existing file and echoes "[Voice message]".
    size_t before = session.chat(-1001)->messages.size();
    cp::FormattedText ft = cp::parseMarkup("**hi** there");
    CHECK(api.sendFormattedText(-1001, ft.text, cp::formattedTextJson(ft)) != 0);
    CHECK(session.chat(-1001)->messages.size() == before + 1 &&
          session.chat(-1001)->messages.back().text == "hi there");
    CHECK(api.sendVoiceNote(-1001, "/nonexistent/voice.ogg", 3, {1, 2}) == 0);
    std::string vp = (std::filesystem::temp_directory_path() / "telim-v.ogg").string();
    { FILE *f = std::fopen(vp.c_str(), "wb"); if (f) { std::fputs("x", f); std::fclose(f); } }
    CHECK(api.sendVoiceNote(-1001, vp, 3, cp::packWaveform5({1, 2, 3})) != 0);
    CHECK(session.chat(-1001)->messages.back().kind == "Voice");
    std::error_code ec;
    std::filesystem::remove(vp, ec);
    CHECK(api.searchChatMessagesFrom(-1001, "q", 5, 0, 20) != 0);
}

}  // namespace

int main() {
    testParser();
    testApplyFormat();
    testComposerState();
    testRecordGesture();
    testWaveform();
    testVoiceEncode();
    testPasteAndLayout();
    testSearchNavigation();
    testRightsRouting();
    std::printf("composer: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
