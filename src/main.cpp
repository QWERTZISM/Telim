// Telim Fluid — Telegram Fluid redesign on top of P1 (TDLib wiring).
//
// Shell: Fluid 4-column layout (rail 76 / chat list 320 / message area
// / inspector 306 at 1440x900, with the responsive rules in
// DESIGN_SYSTEM.md), Fluid light/dark themes from tokens.json, stories
// row omitted (no stories backend in P1 — see README "Not yet built"),
// pinned strip omitted (no pinned-message data in P1).
//
// Data: unchanged from P1. Two sources feed the same display model:
//   * --mock mode: the P0 hard-coded chats (dev only, clearly labelled).
//   * live mode (default): telim::TdClient over TDLib's JSON interface.
// Login screens (phone -> code -> 2FA -> registration, plus QR) are
// shown until authorizationStateReady; the session persists in TDLib's
// database. Credentials come ONLY from TELIM_API_ID / TELIM_API_HASH or
// ~/.config/telim/api.env — never hard-coded, never logged, never entered
// in the UI. Without them the app shows setup help instead of logging in.
//
// UI state (theme, filter, inspector, split ratios) lives in
// fluid::FluidState (src/ui/fluid/state.h) and persists to
// ~/.config/telim/fluid.conf. UI intents reach TDLib through ApiWrap
// (src/apiwrap/api_wrap.h); no network calls happen in paint callbacks.
//
// UI: CUI v1.5.0 (immediate-mode C99). This file is C++17, so it uses
// CUI's _ex / _begin / _end functions with options structs filled in
// by hand. Fluid modules live in src/ui/fluid/ (theme, layout, state,
// widgets, screens).

#include <cui/cui.h>
#include <cui/cui_app.h>
#include <cui/cui_icons.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <set>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <spawn.h>
#include <unistd.h>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "apiwrap/api_wrap.h"
#include "data/accounts.h"
#include "data/model.h"
#include "data/profile.h"
#include "data/secret_chat.h"
#include "data/settings_store.h"
#include "media/audio.h"
#include "media/demo_media.h"
#include "media/ffmpeg_util.h"
#include "media/mpris.h"
#include "media/notify_sound.h"
#include "platform/notifications.h"
#include "platform/notify_center.h"
#include "news/news_model.h"
#include "tdlib_client.h"
#include "ui/boxes/peer_list_box.h"
#include "ui/boxes_b.h"
#include "ui/boxes_c.h"
#include "ui/calls.h"
#include "calls/call_controller.h"
#include "ui/chat_helpers.h"
#include "ui/completion.h"
#include "ui/dialogs.h"
#include "ui/editor.h"
#include "ui/export.h"
#include "ui/fluid/layout.h"
#include "ui/fluid/screens.h"
#include "ui/fluid/state.h"
#include "ui/fluid/theme.h"
#include "ui/fluid/widgets.h"
#include "ui/fluid_assets.h"
#include "ui/history.h"
#include "ui/info.h"
#include "ui/info_stats.h"
#include "ui/inline_bots.h"
#include "ui/iv.h"
#include "ui/kit.h"
#include "ui/live_stream.h"
#include "ui/live_stream_feeder.h"
#include "ui/media_viewer.h"
#include "ui/chat_actions.h"
#include "ui/menu.h"
#include "ui/composer.h"
#include "media/voice_recorder.h"
#include "ui/news.h"
#include "ui/passport.h"
#include "ui/payments.h"
#include "ui/premium_view.h"
#include "ui/player_bar.h"
#include "ui/qr.h"
#include "ui/settings.h"
#include "ui/shell.h"
#include "ui/stories.h"
#include "ui/rich_text.h"
#include "ui/history_view.h"
#include "ui/stories_strip.h"
#include "ui/inspector.h"
#include "ui/polls.h"
#include "ui/sections.h"
#include "ui/admin_view.h"
#include "ui/forum_view.h"
#include "ui/stickers_view.h"
#include "ui/tgw.h"
#include "ui/tray.h"
#include "ui/wallet.h"
#include "wallet/journal.h"
#include "ui/webauthn.h"
#include "ui/window_icon.h"
#include "ui/bots.h"
#include "ui/msg_extras.h"
#include "ui/i18n.h"

namespace {

using telim::AuthState;
using telim::Json;
using telim::TdClient;
using fluid::FluidShell;
using fluid::InspectorMode;

// Client, session and facade. Construction order matters: ApiWrap holds
// references to both, so it is declared last.
telim::TdClient g_td;
telim::data::Session g_session;
telim::ApiWrap g_api(g_td, g_session);

// ---------------------------------------------------------------- display model
// The display model IS the data model now (foundation tranche): the
// Session in src/data/model.h owns peers, chats, messages, drafts,
// folders, stickers, stories and options, fed by TDLib via ApiWrap
// (src/apiwrap/api_wrap.h). Mock mode seeds the same Session with
// local data, so the UI cannot tell the two apart.

// ---------------------------------------------------------------- mock data (P0)
int64_t mockDate(int daysAgo, int hour, int minute) {
    std::time_t now = std::time(nullptr);
    std::tm local = *std::localtime(&now);
    local.tm_hour = hour;
    local.tm_min = minute;
    local.tm_sec = 0;
    local.tm_mday -= daysAgo;
    return (int64_t)std::mktime(&local);
}

// Days back to the most recent weekday (0=Sun..6=Sat), at least 2 so the
// list shows the weekday name instead of a time.
int daysSinceWeekday(int targetWday) {
    std::time_t now = std::time(nullptr);
    std::tm local = *std::localtime(&now);
    int ago = (local.tm_wday - targetWday + 7) % 7;
    if (ago < 2) ago += 7;
    return ago;
}

telim::data::Message mockMsg(int64_t id, const char *text, bool mine,
                             int64_t date, const char *status) {
    telim::data::Message m;
    m.id = id;
    m.text = text;
    m.mine = mine;
    m.date = date;
    m.status = (std::string(status) == "Read")
                   ? telim::data::Message::Status::Read
                   : telim::data::Message::Status::Sent;
    return m;
}

void addMockChat(int64_t id, const char *title, const char *kind,
                 const char *status, int unread, bool pinned, bool typing,
                 std::vector<telim::data::Message> msgs) {
    telim::data::Chat c;
    c.id = id;
    c.title = title;
    c.kind = kind;
    c.status = status;
    c.unread = unread;
    c.pinned = pinned;
    c.typing = typing;
    c.historyLoaded = true;
    c.historyAtStart = true;  // the whole mock history is in the window
    // Mock chats carry a reportable photo so the chat-menu
    // "Report photo" entry is reachable offline (labelled MOCK in-box).
    c.canBeReported = std::string(kind) != "Saved";
    c.hasPhoto = c.canBeReported;
    // Chat-list batch 1: TDLib's deletion capabilities, as a real
    // account would report them. Private chats can be deleted for both
    // sides; groups/channels default to "member, not owner" (seedMockData
    // makes one group the user's own).
    const std::string k = kind;
    c.canBeDeletedOnlyForSelf = k == "Chat" || k == "Bot" || k == "Saved";
    c.canBeDeletedForAllUsers = k == "Chat";
    g_session.addChat(c);
    for (auto &m : msgs) g_session.addMessage(id, m);
}

// P2 media tranche: mock fixtures (tests/fixtures — photo.png,
// photo2.jpg, video.mp4, voice.wav, audio.mp3, anim.gif, doc.txt).
// The binary fixtures were removed from the repo (tests generate
// their media in-test now, see tests/media_gen.h); the dir is found
// via $TELIM_FIXTURES_DIR, ./tests/fixtures, or the workspace
// checkout. A dir without the media files counts as absent —
// seedMockData() then falls back to the runtime-generated demo media
// (src/media/demo_media.*), so the Media chat still appears in a
// plain checkout.
std::string g_fixturesDir;

std::string findFixturesDir() {
    std::string dir;
    if (const char *e = std::getenv("TELIM_FIXTURES_DIR")) {
        if (std::filesystem::is_directory(e)) dir = e;
    }
    if (dir.empty()) {
        for (const char *cand : {"tests/fixtures", "Telim/tests/fixtures",
                                 "/home/hatch/workspace/telim/Telim/tests/fixtures"}) {
            if (std::filesystem::is_directory(cand)) {
                dir = cand;
                break;
            }
        }
    }
    if (!dir.empty() &&
        !std::filesystem::is_regular_file(dir + "/photo.png"))
        return "";
    return dir;
}

// One mock message carrying a media attachment. `kind` is the
// Message::Media kind ("photo"|"video"|"voice"|"audio"|"document"|
// "animation"); `tlKind` is the TDLib content @type.
telim::data::Message mockMediaMsg(int64_t id, const char *kind,
                                  const char *tlKind,
                                  const std::string &path, bool mine,
                                  int64_t date, const char *caption,
                                  int width, int height, int duration,
                                  const char *fileName, const char *mime) {
    telim::data::Message m;
    m.id = id;
    m.kind = tlKind;
    m.mine = mine;
    m.date = date;
    m.status = telim::data::Message::Status::Sent;
    m.media.kind = kind;
    m.media.localPath = path;
    m.media.isLocal = !path.empty();
    if (!path.empty()) {
        std::error_code ec;
        m.media.size = (int64_t)std::filesystem::file_size(path, ec);
        m.media.isDownloadingCompleted = true;
    }
    m.media.caption = caption ? caption : "";
    m.media.width = width;
    m.media.height = height;
    m.media.duration = duration;
    m.media.fileName = fileName ? fileName : "";
    m.media.mimeType = mime ? mime : "";
    if (std::string(kind) == "voice") {
        // 5-bit waveform samples (0..31), a simple swell.
        for (int i = 0; i < 40; i++)
            m.media.waveform.push_back(
                (uint8_t)(8 + 20 * (i < 20 ? i : 40 - i) / 20));
    }
    std::string label = std::string(kind) == "photo"      ? "[Photo]"
                        : std::string(kind) == "video"    ? "[Video]"
                        : std::string(kind) == "voice"    ? "[Voice message]"
                        : std::string(kind) == "audio"    ? "[Audio]"
                        : std::string(kind) == "document" ? "[File]"
                        : std::string(kind) == "animation" ? "[GIF]"
                                                          : "[Media]";
    m.text = label + (m.media.caption.empty()
                          ? std::string()
                          : " " + m.media.caption);
    return m;
}

// ---------------------------------------------------------------- batch 2 mock
// History-core mock data (batch 2): a group chat in the shape of the
// Fluid reference (senders with avatars and names, an album, a voice
// note, reactions, a reply, a pinned message) on top of a long history
// that lives in a mock "server" archive. Only the newest page is in the
// Session window at start; older / newer / around pages are served
// from the archive through the same Session merge path the live
// getChatHistory responses use, so paging, anchoring and jumps are
// exercised offline. The other mock chats hold their whole (short)
// history in the window (historyAtStart), so they never page.
constexpr int64_t kMockWeekendClub = -12;
// Batch 7: the mock forum supergroup (topics; the viewer owns it).
constexpr int64_t kMockTrailClub = -13;
std::string g_debugHistoryCore;  // TELIM_DEBUG_HISTORY_CORE (mock)
int g_debugHistoryFrames = 0;
constexpr int64_t kMockPinnedId = 40;  // old message, not in the window
std::map<int64_t, std::vector<telim::data::Message>> g_mockArchive;

void mockArchiveSync(int64_t chatId) {
    // Fold window messages the archive does not know (mock sends,
    // forwards) into it, so a later page does not lose them.
    const telim::data::Chat *c = g_session.chat(chatId);
    if (!c) return;
    std::vector<telim::data::Message> &arc = g_mockArchive[chatId];
    for (const telim::data::Message &m : c->messages) {
        if (m.id <= 0) continue;
        bool known = false;
        for (telim::data::Message &a : arc)
            if (a.id == m.id) {
                a = m;  // edits, reactions, status
                known = true;
                break;
            }
        if (!known) arc.push_back(m);
    }
    std::sort(arc.begin(), arc.end(),
              [](const telim::data::Message &a, const telim::data::Message &b) {
                  return a.id < b.id;
              });
}

// Serve one getChatHistory-shaped page from the archive: messages with
// id <= from (newest first in TDLib; order does not matter for the
// merge), shifted by a negative offset toward newer messages.
std::vector<telim::data::Message> mockHistoryPage(int64_t chatId,
                                                  int64_t fromId,
                                                  int32_t offset,
                                                  int32_t limit) {
    std::vector<telim::data::Message> out;
    auto it = g_mockArchive.find(chatId);
    if (it == g_mockArchive.end() || limit <= 0) return out;
    const std::vector<telim::data::Message> &arc = it->second;
    int n = (int)arc.size();
    // Index of the newest message with id <= fromId (fromId 0 = newest).
    int pos = n - 1;
    if (fromId != 0) {
        pos = -1;
        for (int i = 0; i < n; i++)
            if (arc[i].id <= fromId) pos = i;
        if (pos < 0) return out;
    }
    int hi = std::min(n - 1, pos - offset);  // offset <= 0 adds newer
    int lo = std::max(0, hi - limit + 1);
    for (int i = lo; i <= hi; i++) out.push_back(arc[i]);
    return out;
}

void seedMockHistoryCore() {
    using telim::data::Message;
    using telim::data::Peer;
    g_mockArchive.clear();
    auto peer = [](int64_t id, const char *name) {
        Peer p;
        p.id = id;
        p.name = name;
        g_session.upsertPeer(p);
    };
    peer(101, "Alex Morgan");
    peer(102, "Maya Patel");
    peer(103, "Emma Wilson");
    peer(104, "Oliver James");
    peer(105, "Mum");
    peer(106, "Dad");
    // Family Group: real senders, so names and avatars render.
    if (telim::data::Chat *fam = g_session.chat(-3)) {
        for (Message &m : fam->messages)
            if (!m.mine) m.senderId = m.id == 1 ? 105 : 106;
    }
    if (telim::data::Chat *dt = g_session.chat(-6)) {
        for (Message &m : dt->messages)
            if (!m.mine) m.senderId = m.id == 1 ? 103 : 104;
    }

    std::vector<Message> all;
    auto msg = [&](int64_t id, int64_t sender, const std::string &text,
                   int64_t date) {
        Message m;
        m.id = id;
        m.chatId = kMockWeekendClub;
        m.senderId = sender;
        m.mine = sender == 0;
        m.text = text;
        m.date = date;
        m.status = Message::Status::Read;
        return m;
    };
    // Long history: 600 older messages over the last three weeks.
    static const char *kLines[] = {
        "Anyone up for climbing on Thursday?",
        "I can bring the van this time",
        "Booked the court for 7pm",
        "Who has the speaker?",
        "Running late, start without me",
        "That trail was brutal but worth it",
        "Pics from Saturday are in the album",
        "Next weekend works for me",
        "Let's keep it under 30 each",
        "Can someone send the address again?",
        "Great idea — count me in",
        "I'll make a playlist for the drive, any requests? Long drives "
        "need at least four hours of music and nobody wants the same "
        "ten songs again.",
    };
    const int64_t senders[] = {101, 102, 0, 103, 104, 101, 0, 102};
    for (int i = 1; i <= 600; i++) {
        int daysAgo = 21 - (i * 20) / 600;
        int64_t date = mockDate(daysAgo, 8 + (i % 12), (i * 7) % 60);
        all.push_back(msg(i, senders[(i / 3) % 8],
                          kLines[(i * 5) % 12], date));
    }
    all[kMockPinnedId - 1].text = "Barcelona weekend · itinerary & tickets";
    all[kMockPinnedId - 1].senderId = 101;
    all[kMockPinnedId - 1].mine = false;
    all[kMockPinnedId - 1].isPinned = true;
    // Batch 5: yesterday's last messages are a public poll (voted), a
    // quiz (answered wrong), a pinned checklist, a multiple-answer
    // anonymous poll (not voted) and a message with a reply thread.
    {
        auto opt = [](const char *t, int votes, bool chosen) {
            Message::PollOption o;
            o.text = t;
            o.voterCount = votes;
            o.chosen = chosen;
            return o;
        };
        auto pct = [](Message::Poll &p) {
            for (auto &o : p.options)
                o.percent = p.totalVoters ? (o.voterCount * 100 + p.totalVoters / 2) /
                                                p.totalVoters
                                          : 0;
        };
        Message &a = all[595];
        a.senderId = 101;
        a.mine = false;
        a.kind = "messagePoll";
        a.text = "[Poll] Where should we eat on Saturday?";
        a.poll.valid = true;
        a.poll.id = 7001;
        a.poll.question = "Where should we eat on Saturday?";
        a.poll.options = {opt("Tapas bar in El Born", 5, true),
                          opt("Seafood at Barceloneta", 2, false),
                          opt("Pizza near the hotel", 1, false)};
        a.poll.totalVoters = 8;
        a.poll.anonymous = false;
        a.poll.canGetVoters = true;
        a.poll.recentVoters = {101, 102, 104};
        pct(a.poll);
        Message &q = all[596];
        q.senderId = 102;
        q.mine = false;
        q.kind = "messagePoll";
        q.text = "[Poll] Which city is the Sagrada Família in?";
        q.poll.valid = true;
        q.poll.id = 7002;
        q.poll.question = "Which city is the Sagrada Família in?";
        q.poll.quiz = true;
        q.poll.revoting = false;
        q.poll.options = {opt("Madrid", 2, true), opt("Barcelona", 6, false),
                          opt("Valencia", 1, false)};
        q.poll.totalVoters = 9;
        q.poll.correct = {1};
        q.poll.explanation = "Gaudí's basilica is in Barcelona — we're seeing it "
                             "on Sunday at 15:00.";
        pct(q.poll);
        Message &c = all[597];
        c.senderId = 0;
        c.mine = true;
        c.kind = "messageChecklist";
        c.text = "[Checklist] Packing list";
        c.isPinned = true;
        c.checklist.valid = true;
        c.checklist.title = "Packing list";
        c.checklist.canMarkDone = true;
        c.checklist.canAddTasks = true;
        auto task = [](int32_t id, const char *t, int64_t by) {
            Message::ChecklistTask k;
            k.id = id;
            k.text = t;
            k.completedBy = by;
            k.completionDate = by ? 1 : 0;
            return k;
        };
        c.checklist.tasks = {task(1, "Passports", 101), task(2, "Phone chargers", 0),
                             task(3, "Sunscreen", 100), task(4, "Printed tickets", 0)};
        Message &m = all[598];
        m.senderId = 104;
        m.mine = false;
        m.kind = "messagePoll";
        m.text = "[Poll] What time should we leave on Friday?";
        m.poll.valid = true;
        m.poll.id = 7003;
        m.poll.question = "What time should we leave on Friday?";
        m.poll.multiple = true;
        m.poll.options = {opt("Straight after work (17:30)", 3, false),
                          opt("After dinner (20:00)", 2, false),
                          opt("Early Saturday (06:00)", 2, false),
                          opt("Whatever the group picks", 1, false)};
        m.poll.totalVoters = 6;
        pct(m.poll);
        Message &r = all[599];
        r.senderId = 103;
        r.mine = false;
        r.text = "Plan for Sunday: beach in the morning, Sagrada Família at 15:00. "
                 "Thoughts in the thread 👇";
        r.hasReplyInfo = true;
        r.replyCount = 5;
    }
    // Today, in the shape of the Fluid reference.
    std::string F = g_fixturesDir.empty() ? std::string() : g_fixturesDir + "/";
    all.push_back(msg(900, 101,
                      "Good morning, everyone! ☀️\nWho's ready for the "
                      "Barcelona trip?",
                      mockDate(0, 10, 32)));
    {
        // Album of four photos with one caption.
        for (int k = 0; k < 4; k++) {
            Message p = mockMediaMsg(901 + k, "photo", "messagePhoto",
                                     F.empty() ? std::string()
                                               : F + (k % 2 ? "photo2.jpg"
                                                            : "photo.png"),
                                     false, mockDate(0, 10, 34),
                                     k == 0 ? "Here are a few highlights "
                                              "from last weekend."
                                            : "",
                                     640, 480, 0, "", "image/jpeg");
            p.chatId = kMockWeekendClub;
            p.senderId = 101;
            p.mediaAlbumId = 77001;
            if (k == 3) {
                Message::Reaction fire;
                fire.emoji = "👍";
                fire.count = 4;
                Message::Reaction heart;
                heart.emoji = "❤️";
                heart.count = 2;
                heart.mine = true;
                p.reactions = {fire, heart};
            }
            all.push_back(p);
        }
        // Reactions belong to the album's first item for display.
        all[all.size() - 4].reactions = all.back().reactions;
        all.back().reactions.clear();
    }
    all.push_back(msg(905, 0,
                      "These look incredible! Count me in for the next one.",
                      mockDate(0, 10, 36)));
    {
        Message v = mockMediaMsg(906, "voice", "messageVoiceNote",
                                 F.empty() ? std::string() : F + "voice.wav",
                                 false, mockDate(0, 10, 41), "", 0, 0, 24, "",
                                 "audio/ogg");
        v.chatId = kMockWeekendClub;
        v.senderId = 102;
        all.push_back(v);
    }
    {
        Message r = msg(907, 103, "Is the hotel the one near the beach?",
                        mockDate(0, 10, 43));
        r.replyToId = kMockPinnedId;  // quote of an old, unloaded message
        all.push_back(r);
    }
    {
        Message r = msg(908, 0, "Tickets are booked. See you all on Friday! 🙌",
                        mockDate(0, 10, 46));
        r.replyToId = 900;
        r.status = Message::Status::Sent;
        all.push_back(r);
    }
    // Batch 4 (TELIM_DEBUG_ENTITIES=1): formatted bubbles, incoming
    // and outgoing, built through the composer's markup parser so the
    // entities are exactly what a send would carry.
    if (const char *de = std::getenv("TELIM_DEBUG_ENTITIES"); de && *de) {
        auto formatted = [&](int64_t id, int64_t sender, const char *markup,
                             int minute) {
            telim::composer::FormattedText ft =
                telim::composer::parseMarkup(markup);
            Message m = msg(id, sender, ft.text, mockDate(0, 10, minute));
            for (const telim::composer::Entity &e : ft.entities) {
                telim::data::TextEntity te;
                te.offset = e.offset;
                te.length = e.length;
                te.type = e.type;
                te.url = e.url;
                te.language = e.language;
                m.entities.push_back(te);
            }
            if (sender == 0) m.status = Message::Status::Read;
            return m;
        };
        all.push_back(formatted(
            909, 101,
            "Plan: **bold**, __italic__, ++underline++, ~~strike~~ and a "
            "||hidden spoiler||. Run `make -j3` first, details on "
            "[telegram.org](https://telegram.org).",
            47));
        all.push_back(formatted(
            910, 0,
            "**Checklist** for __Friday__:\n```\nmeet 18:30\ngate B\n```\n"
            "~~bring snacks~~ ++bring tickets++ ||surprise||",
            48));
    }
    g_mockArchive[kMockWeekendClub] = all;
    // The Session window starts with the newest page only.
    std::vector<Message> window(all.end() - 40, all.end());
    addMockChat(kMockWeekendClub, "Weekend Club", "Group",
                "8 members, 3 online", 3, true, false, {});
    if (telim::data::Chat *wc = g_session.chat(kMockWeekendClub)) {
        wc->canBeDeletedOnlyForSelf = true;
        wc->historyAtStart = false;
        wc->historyAtEnd = true;
    }
    for (Message &m : window) g_session.addMessage(kMockWeekendClub, m);
    if (telim::data::Chat *wc = g_session.chat(kMockWeekendClub))
        wc->lastMessageId = all.back().id;
}

// Batch 4 mock data: stories for the strip in every ring state, and
// the Weekend Club member list (the viewer owns the group, so the
// member actions are reachable). Mock mode only.
constexpr int64_t kMockSelfChat = -1;  // "Your story" posts here in mock
void seedMockBatch4() {
    std::string F = g_fixturesDir.empty() ? std::string() : g_fixturesDir + "/";
    int64_t base = mockDate(0, 9, 0);
    auto story = [&](int64_t chatId, int32_t id, int minutes, bool read,
                     const char *kind, const char *file, const char *caption) {
        telim::data::Story s;
        s.chatId = chatId;
        s.id = id;
        s.date = base + minutes * 60;
        s.expiresAt = s.date + 86400;
        s.isRead = read;
        s.mediaKind = kind;
        s.caption = caption;
        if (!F.empty() && file[0]) {
            s.localPath = F + file;
            s.isLocal = std::filesystem::exists(s.localPath);
        }
        s.width = 640;
        s.height = 480;
        g_session.addLocalStory(s);
    };
    // Bob: one unseen story (full gradient ring).
    story(-5, 11, 40, false, "Photo", "photo2.jpg", "Morning ride");
    // Dave: three stories, the first seen (segmented, mixed).
    story(-10, 21, 10, true, "Photo", "photo.png", "Packing");
    story(-10, 22, 50, false, "Photo", "photo2.jpg", "Airport");
    story(-10, 23, 70, false, "Photo", "photo.png", "Landed");
    // Carol: one story, already seen (neutral ring).
    story(-8, 31, 20, true, "Photo", "photo2.jpg", "Coffee");
    // Telegram News: two stories, both seen (segmented, neutral).
    story(-4, 41, 5, true, "Photo", "photo.png", "Update 12.3");
    story(-4, 42, 25, true, "Photo", "photo2.jpg", "Stories tips");
    // Music Channel: hidden from the strip (View all > Hidden).
    story(-9, 51, 30, false, "Photo", "photo.png", "New release");
    g_session.setStoriesHidden(-9, true);
    // Own stories only for TELIM_DEBUG_STORIES=own|viewers (otherwise
    // "Your story" is the dashed create tile, as in the Fluid render).
    if (const char *ds = std::getenv("TELIM_DEBUG_STORIES")) {
        std::string v = ds;
        if (v == "own" || v == "viewers" || v == "delete") {
            story(kMockSelfChat, 61, 15, true, "Photo", "photo.png", "My first story");
            story(kMockSelfChat, 62, 60, true, "Photo", "photo2.jpg", "");
        }
    }
    // Weekend Club members (the viewer is the owner: memberStatus 3).
    auto member = [](int64_t id, const char *name, const char *status,
                     telim::data::Member::Role role, const char *rank) {
        telim::data::Member m;
        m.userId = id;
        m.name = name;
        m.status = status;
        m.role = role;
        m.customRank = rank;
        return m;
    };
    using R = telim::data::Member::Role;
    g_session.setMembers(
        kMockWeekendClub,
        {member(100, "You", "online", R::Owner, ""),
         member(101, "Alex Morgan", "online", R::Admin, ""),
         member(102, "Maya Patel", "online", R::Member, ""),
         member(103, "Emma Wilson", "last seen 8 min ago", R::Member, ""),
         member(104, "Oliver James", "online", R::Member, ""),
         member(107, "Ruby Chen", "last seen recently", R::Member, ""),
         member(108, "Noah Silva", "last seen yesterday", R::Member, ""),
         member(109, "Liam Brooks", "last seen 2 hours ago", R::Admin, "Organiser")},
        8);
    if (telim::data::Chat *wc = g_session.chat(kMockWeekendClub)) {
        wc->memberStatus = 3;  // composer::Member::Creator
        wc->canBeReported = true;
    }
}

// Batch 5 mock data: comments on Telegram News posts and the Weekend
// Club scheduled messages (polls / checklist / thread are in
// seedMockHistoryCore). Mock mode only.
// Batch 7 mock data: "Trail Club", a forum supergroup the viewer owns
// (its topics come from forum::mockTopics), added after every other mock
// chat so the earlier TELIM_DEBUG_CHAT indexes still select the same
// chats. Saved Messages sub-chats are built by forum::mockSaved.
void seedMockBatch7() {
    addMockChat(kMockTrailClub, "Trail Club", "Group", "214 members, 18 online", 20, false,
                false,
                {mockMsg(1, "Ridge path is muddy after the rain", false,
                         mockDate(0, 7, 40), "")});
    if (telim::data::Chat *c = g_session.chat(kMockTrailClub)) {
        c->isForum = true;
        c->memberStatus = 3;
        c->supergroupId = 913;
        c->canCreateTopics = true;
    }
    auto member = [](int64_t id, const char *name, const char *status) {
        telim::data::Member m;
        m.userId = id;
        m.name = name;
        m.status = status;
        return m;
    };
    g_session.setMembers(kMockTrailClub,
                         {member(100, "You", "online"), member(101, "Alex Morgan", "online"),
                          member(102, "Maya Patel", "online"),
                          member(103, "Emma Wilson", "last seen 8 min ago"),
                          member(104, "Oliver James", "online")},
                         214);
}

void seedMockBatch5() {
    if (telim::data::Chat *news = g_session.chat(-4)) {
        for (telim::data::Message &m : news->messages) {
            m.isChannelPost = true;
            m.hasReplyInfo = true;
            m.replyCount = m.id == 2 ? 6 : 0;
        }
    }
    telim::sections::seedMockScheduled(g_session, kMockWeekendClub,
                                       (int64_t)std::time(nullptr));
}

void seedMockBatch9();  // batch 9: settings + notification mock data
void seedMockBatch10();  // batch 10: translation, transcription, bots

void seedMockData() {
    int64_t mon = daysSinceWeekday(1);  // Monday
    int64_t sun = daysSinceWeekday(0);  // Sunday
    addMockChat(-1, "Saved Messages", "Saved", "Cloud storage", 0, false,
                false,
                { mockMsg(1, "Note to self: pick up the design tokens", true,
                          mockDate(0, 9, 12), "Read"),
                  mockMsg(2, "And the Telim roadmap draft", true,
                          mockDate(0, 9, 13), "Read") });
    addMockChat(-2, "Alice", "Chat", "online", 0, false, false,
                { mockMsg(11, "Sent you the tokens file", false,
                          mockDate(9, 11, 5), ""),
                  mockMsg(12, "Weekend plans?", true, mockDate(5, 18, 30),
                          "Read"),
                  mockMsg(13, "The old CUI demo still holds up", false,
                          mockDate(2, 9, 15), ""),
                  mockMsg(1, "Did you see the new CUI release?", false,
                          mockDate(0, 10, 32), ""),
                  mockMsg(2, "The chat component looks perfect for Telim",
                          false, mockDate(0, 10, 33), ""),
                  mockMsg(3, "Yes! The composer grows as you type, too",
                          true, mockDate(0, 10, 40), "Read"),
                  mockMsg(4, "Sounds good — see you at 6!", true,
                          mockDate(0, 10, 41), "Read") });
    addMockChat(-3, "Family Group", "Group", "6 members, 2 online", 3, true,
                true,
                { mockMsg(1, "Sunday lunch is at 1pm, don't be late", false,
                          mockDate(0, 9, 58), ""),
                  mockMsg(2, "I can bring the salad", true,
                          mockDate(0, 10, 2), "Read"),
                  mockMsg(3, "Who is bringing dessert?", false,
                          mockDate(0, 10, 15), "") });
    addMockChat(-4, "Telegram News", "Channel", "1.2M subscribers", 12, true,
                false,
                { mockMsg(1, "Telegram Desktop 7.5 is out", false,
                          mockDate(0, 8, 0), ""),
                  mockMsg(2,
                          "New: collectible gifts, improved stories and "
                          "faster media",
                          false, mockDate(0, 8, 1), "") });
    addMockChat(-5, "Bob", "Chat", "last seen recently", 1, false, false,
                { mockMsg(1,
                          "Can you review the draft when you get a chance?",
                          false, mockDate(1, 10, 0), ""),
                  mockMsg(2, "Of course — sending the file now", true,
                          mockDate(1, 10, 5), "Sent") });
    addMockChat(-6, "Design Team", "Group", "12 members", 5, false, false,
                { mockMsg(1, "New mockups are in Figma", false,
                          mockDate(1, 9, 0), ""),
                  mockMsg(2, "The chat list needs tighter spacing", false,
                          mockDate(1, 9, 5), ""),
                  mockMsg(3, "Agreed, I'll try 8px gaps", true,
                          mockDate(1, 9, 10), "Read") });
    addMockChat(-7, "BotFather", "Bot", "bot", 0, false, false,
                { mockMsg(1, "Choose a bot to manage", false,
                          mockDate(mon, 9, 0), ""),
                  mockMsg(2, "/newbot — create a new bot", false,
                          mockDate(mon, 9, 1), "") });
    addMockChat(-8, "Carol", "Chat", "online", 0, false, false,
                { mockMsg(1, "Happy birthday!", true, mockDate(mon, 10, 0),
                          "Read"),
                  mockMsg(2, "Thank you!!", false, mockDate(mon, 10, 1),
                          "") });
    addMockChat(-9, "Music Channel", "Channel", "48K subscribers", 0, false,
                false,
                { mockMsg(1, "New track: Midnight Drive", false,
                          mockDate(sun, 9, 0), ""),
                  mockMsg(2, "Full album drops Friday", false,
                          mockDate(sun, 9, 1), "") });
    // Batch 3 composer states in mock mode: the Music Channel is a
    // channel the user follows without posting rights (Mute / Unmute
    // bar), and Design Team offers a send-as choice (yourself or the
    // user's channel).
    if (telim::data::Chat *mc = g_session.chat(-9)) mc->memberStatus = 1;
    if (telim::data::Chat *dt = g_session.chat(-6)) {
        dt->memberStatus = 1;
        telim::data::Chat::SendAs me;
        me.id = 0;
        me.name = "You";
        telim::data::Chat::SendAs ch;
        ch.id = -9001;
        ch.isChat = true;
        ch.name = "Telim Dev Notes";
        dt->sendAsOptions = {me, ch};
    }
    addMockChat(-10, "Dave", "Chat", "last seen 2 hours ago", 2, false, false,
                { mockMsg(1, "Call me when you're free", false,
                          mockDate(sun, 10, 0), ""),
                  mockMsg(2, "Will do — after lunch", true,
                          mockDate(sun, 10, 5), "Read") });

    // Core-messaging demo data, so the history view shows the reply
    // quote, edited mark and forwarded header in mock mode: a reply
    // and a forwarded message in the Alice chat, and one archived
    // chat (Music Channel) so the archive band renders.
    if (telim::data::Chat *alice = g_session.chat(-2)) {
        telim::data::Message reply;
        reply.id = 5;
        reply.text = "The composer part is my favourite";
        reply.mine = true;
        reply.date = mockDate(0, 10, 42);
        reply.status = telim::data::Message::Status::Read;
        reply.replyToId = 2;  // replies to "The chat component..."
        g_session.addMessage(-2, reply);
        telim::data::Message fwd;
        fwd.id = 6;
        fwd.text = "Forwarded: Telegram Desktop 7.5 is out";
        fwd.mine = false;
        fwd.date = mockDate(0, 10, 43);
        fwd.forwardedFrom = "Telegram News";
        g_session.addMessage(-2, fwd);
        for (telim::data::Message &m : alice->messages)
            if (m.id == 3) m.edited = true;
    }
    if (telim::data::Chat *mc = g_session.chat(-9)) mc->archived = true;

    // Boxes-A mock data: a sticker set with per-sticker ids for the
    // picker cells, and saved GIFs for the GIF tab. All labelled MOCK
    // in the UI; live mode fills these from TDLib instead. (Older
    // messages for the calendar jump live in the Alice chat above.)
    {
        // One mock sticker set (ids are mock file ids, not TDLib's).
        telim::Json set = telim::Json::makeObj();
        set.set("@type", telim::Json::makeStr("stickerSet"));
        set.set("id", telim::Json::makeInt(9001));
        set.set("title", telim::Json::makeStr("Mock Stickers"));
        set.set("name", telim::Json::makeStr("mock_stickers"));
        telim::Json st = telim::Json::makeObj();
        st.set("@type", telim::Json::makeStr("stickerTypeRegular"));
        set.set("sticker_type", st);
        set.set("is_owned", telim::Json::makeBool(false));
        set.set("is_installed", telim::Json::makeBool(true));
        set.set("is_archived", telim::Json::makeBool(false));
        set.set("is_official", telim::Json::makeBool(false));
        set.set("needs_repainting", telim::Json::makeBool(false));
        set.set("is_allowed_as_chat_emoji_status",
                telim::Json::makeBool(false));
        set.set("is_viewed", telim::Json::makeBool(true));
        telim::Json stickers = telim::Json::makeArr();
        auto mockSticker = [](int64_t fileId, const char *emoji) {
            telim::Json s = telim::Json::makeObj();
            s.set("@type", telim::Json::makeStr("sticker"));
            s.set("id", telim::Json::makeInt(fileId));
            s.set("set_id", telim::Json::makeInt(9001));
            s.set("width", telim::Json::makeInt(512));
            s.set("height", telim::Json::makeInt(512));
            s.set("emoji", telim::Json::makeStr(emoji));
            telim::Json fmt = telim::Json::makeObj();
            fmt.set("@type", telim::Json::makeStr("stickerFormatWebp"));
            s.set("format", fmt);
            telim::Json ft = telim::Json::makeObj();
            ft.set("@type", telim::Json::makeStr("stickerFullTypeRegular"));
            s.set("full_type", ft);
            telim::Json file = telim::Json::makeObj();
            file.set("@type", telim::Json::makeStr("file"));
            file.set("id", telim::Json::makeInt((int32_t)fileId));
            s.set("sticker", file);
            return s;
        };
        stickers.push(mockSticker(1001, "😀"));
        stickers.push(mockSticker(1002, "😂"));
        stickers.push(mockSticker(1003, "❤️"));
        stickers.push(mockSticker(1004, "👍"));
        set.set("stickers", stickers);
        set.set("emojis", telim::Json::makeArr());
        g_session.setStickerSet(set);
    }
    // Batch 8 mock: an animated sticker and a custom emoji in Alice's
    // chat (both drawn from the offline TGS animation in stickers.cpp).
    if (g_session.chat(-2)) {
        telim::data::Message ce;
        ce.id = 8;
        ce.chatId = -2;
        ce.text = "Party time \xF0\x9F\x8E\x89 see you there";
        ce.mine = false;
        ce.date = mockDate(0, 10, 46);
        telim::data::TextEntity e;
        e.offset = 11;
        e.length = 2;
        e.type = "textEntityTypeCustomEmoji";
        e.customEmojiId = telim::stickers::kMockCustomEmojiId;
        ce.entities.push_back(e);
        g_session.addMessage(-2, ce);
        telim::data::Message sm;
        sm.id = 9;
        sm.chatId = -2;
        sm.mine = true;
        sm.date = mockDate(0, 10, 47);
        sm.status = telim::data::Message::Status::Read;
        sm.media.kind = "sticker";
        sm.media.fileId = 900203;
        sm.media.width = 512;
        sm.media.height = 512;
        sm.media.stickerEmoji = "\xE2\xAD\x90";
        sm.media.isAnimatedSticker = true;
        g_session.addMessage(-2, sm);
    }
    {
        // Mock saved GIFs (getSavedAnimations shape).
        telim::Json anims = telim::Json::makeObj();
        anims.set("@type", telim::Json::makeStr("animations"));
        telim::Json arr = telim::Json::makeArr();
        auto mockAnim = [](int32_t fileId, const char *name, int dur) {
            telim::Json a = telim::Json::makeObj();
            a.set("@type", telim::Json::makeStr("animation"));
            a.set("duration", telim::Json::makeInt(dur));
            a.set("width", telim::Json::makeInt(480));
            a.set("height", telim::Json::makeInt(270));
            a.set("file_name", telim::Json::makeStr(name));
            a.set("mime_type", telim::Json::makeStr("image/gif"));
            a.set("has_stickers", telim::Json::makeBool(false));
            telim::Json file = telim::Json::makeObj();
            file.set("@type", telim::Json::makeStr("file"));
            file.set("id", telim::Json::makeInt(fileId));
            a.set("animation", file);
            return a;
        };
        arr.push(mockAnim(2001, "celebration.gif", 2));
        arr.push(mockAnim(2002, "thumbs-up.gif", 1));
        arr.push(mockAnim(2003, "cat.gif", 3));
        anims.set("animations", arr);
        g_session.setSavedAnimations(anims);
    }

    // P2 media tranche: a "Media" chat with one message of each media
    // kind, backed by the generated fixtures, so the history media
    // rows, the viewer, the editor, the player bar and the inspector
    // tabs can all be exercised in mock mode. Skipped when the
    // fixtures dir is absent (e.g. a bare checkout without tests/).
    g_fixturesDir = findFixturesDir();
    if (g_fixturesDir.empty()) {
        // Completion C: no fixtures in the repo any more — generate
        // the demo media at runtime into the per-user cache dir
        // (src/media/demo_media.*) instead of hiding the Media chat.
        // A real fixtures dir (TELIM_FIXTURES_DIR) still wins above.
        std::string demoDir, demoErr;
        if (telim::media::ensureDemoMedia(demoDir, &demoErr))
            g_fixturesDir = demoDir;
    }
    if (!g_fixturesDir.empty()) {
        std::string F = g_fixturesDir + "/";
        addMockChat(-11, "Media", "Chat", "test fixtures", 0, false, false,
                    { mockMediaMsg(1, "photo", "messagePhoto", F + "photo.png",
                                   false, mockDate(0, 11, 0),
                                   "Sunset over the test pattern", 640, 480, 0,
                                   "", "image/png"),
                      mockMediaMsg(2, "video", "messageVideo", F + "video.mp4",
                                   false, mockDate(0, 11, 1),
                                   "Three seconds of testsrc", 320, 240, 3, "",
                                   "video/mp4"),
                      mockMediaMsg(3, "voice", "messageVoiceNote",
                                   F + "voice.wav", false, mockDate(0, 11, 2),
                                   "", 0, 0, 2, "", "audio/wav"),
                      mockMediaMsg(4, "audio", "messageAudio", F + "audio.mp3",
                                   false, mockDate(0, 11, 3), "", 0, 0, 3,
                                   "audio.mp3", "audio/mpeg"),
                      mockMediaMsg(5, "document", "messageDocument",
                                   F + "doc.txt", false, mockDate(0, 11, 4), "",
                                   0, 0, 0, "doc.txt", "text/plain"),
                      mockMediaMsg(6, "animation", "messageAnimation",
                                   F + "anim.gif", false, mockDate(0, 11, 5),
                                   "", 160, 120, 1, "anim.gif", "image/gif") });
        // A second photo in the Alice chat, so the main history view
        // shows a media row without opening the Media chat.
        if (g_session.chat(-2)) {
            g_session.addMessage(
                -2, mockMediaMsg(7, "photo", "messagePhoto", F + "photo2.jpg",
                                 false, mockDate(0, 10, 44),
                                 "The new colour bars", 640, 480, 0, "",
                                 "image/jpeg"));
        }
        // Mock stories for the Alice chat (photo + video), via the
        // same applyStory path the live getStory responses use.
        auto mockStory = [&](int32_t id, const char *contentType,
                             const std::string &path, const char *caption,
                             int w, int h, int dur) {
            telim::Json s = telim::Json::makeObj();
            s.set("@type", telim::Json::makeStr("story"));
            s.set("id", telim::Json::makeInt(id));
            s.set("poster_chat_id", telim::Json::makeInt(-2));
            s.set("date", telim::Json::makeInt(mockDate(0, 10, 0)));
            s.set("expires_at",
                  telim::Json::makeInt(mockDate(0, 10, 0) + 86400));
            telim::Json cap = telim::Json::makeObj();
            cap.set("@type", telim::Json::makeStr("formattedText"));
            cap.set("text", telim::Json::makeStr(caption));
            cap.set("entities", telim::Json::makeArr());
            s.set("caption", cap);
            telim::Json content = telim::Json::makeObj();
            content.set("@type", telim::Json::makeStr(contentType));
            if (std::string(contentType) == "storyContentPhoto") {
                telim::Json photo = telim::Json::makeObj();
                photo.set("@type", telim::Json::makeStr("photo"));
                telim::Json sizes = telim::Json::makeArr();
                telim::Json sz = telim::Json::makeObj();
                sz.set("@type", telim::Json::makeStr("photoSize"));
                sz.set("type", telim::Json::makeStr("x"));
                sz.set("width", telim::Json::makeInt(w));
                sz.set("height", telim::Json::makeInt(h));
                telim::Json file = telim::Json::makeObj();
                file.set("@type", telim::Json::makeStr("file"));
                file.set("id", telim::Json::makeInt(0));
                std::error_code ec;
                file.set("size", telim::Json::makeInt(
                                     (int64_t)std::filesystem::file_size(path, ec)));
                telim::Json local = telim::Json::makeObj();
                local.set("@type", telim::Json::makeStr("localFile"));
                local.set("path", telim::Json::makeStr(path));
                local.set("is_downloading_completed",
                          telim::Json::makeBool(true));
                file.set("local", local);
                sz.set("photo", file);
                sizes.push(sz);
                photo.set("sizes", sizes);
                content.set("photo", photo);
            } else {
                telim::Json video = telim::Json::makeObj();
                video.set("@type", telim::Json::makeStr("storyVideo"));
                video.set("width", telim::Json::makeInt(w));
                video.set("height", telim::Json::makeInt(h));
                video.set("duration", telim::Json::makeInt(dur));
                telim::Json file = telim::Json::makeObj();
                file.set("@type", telim::Json::makeStr("file"));
                file.set("id", telim::Json::makeInt(0));
                std::error_code ec;
                file.set("size", telim::Json::makeInt(
                                     (int64_t)std::filesystem::file_size(path, ec)));
                telim::Json local = telim::Json::makeObj();
                local.set("@type", telim::Json::makeStr("localFile"));
                local.set("path", telim::Json::makeStr(path));
                local.set("is_downloading_completed",
                          telim::Json::makeBool(true));
                file.set("local", local);
                video.set("file", file);
                content.set("video", video);
            }
            s.set("content", content);
            g_session.applyStory(-2, s);
        };
        mockStory(1, "storyContentPhoto", F + "photo.png",
                  "Morning story", 640, 480, 0);
        mockStory(2, "storyContentVideo", F + "video.mp4",
                  "Three-second clip", 320, 240, 3);
    }

    // Profiles + settings tranche mock data: members, full info,
    // statistics and the LiveInfo values the settings screens read.
    // (Live data cannot load here — the VM's egress gateway blocks
    // direct TCP to Telegram — so the screens render from these seeds
    // in mock mode and from TDLib responses when live.)
    auto mockMember = [](int64_t userId, const char *name,
                         const char *status, telim::data::Member::Role role,
                         const char *rank) {
        telim::data::Member m;
        m.userId = userId;
        m.name = name;
        m.status = status;
        m.role = role;
        m.customRank = rank;
        m.canRemove = role != telim::data::Member::Role::Owner;
        return m;
    };
    g_session.setMembers(
        -3,
        {mockMember(101, "Mum", "online", telim::data::Member::Role::Owner,
                    ""),
         mockMember(102, "Dad", "last seen recently",
                    telim::data::Member::Role::Admin, "Admin"),
         mockMember(103, "Sara", "online", telim::data::Member::Role::Member,
                    ""),
         mockMember(104, "Omid", "last seen 1 hour ago",
                    telim::data::Member::Role::Member, ""),
         mockMember(105, "Nina", "online", telim::data::Member::Role::Member,
                    ""),
         mockMember(106, "Kian", "last seen yesterday",
                    telim::data::Member::Role::Member, "")},
        6);
    g_session.setMembers(
        -6,
        {mockMember(201, "Layla", "online", telim::data::Member::Role::Owner,
                    ""),
         mockMember(202, "Ramin", "online", telim::data::Member::Role::Admin,
                    "Lead"),
         mockMember(203, "Mina", "online", telim::data::Member::Role::Member,
                    ""),
         mockMember(204, "Arman", "last seen recently",
                    telim::data::Member::Role::Member, ""),
         mockMember(205, "Diba", "online", telim::data::Member::Role::Member,
                    ""),
         mockMember(206, "Sina", "last seen 2 hours ago",
                    telim::data::Member::Role::Member, ""),
         mockMember(207, "Tara", "online", telim::data::Member::Role::Member,
                    ""),
         mockMember(208, "Nima", "last seen yesterday",
                    telim::data::Member::Role::Member, ""),
         mockMember(209, "Elham", "online", telim::data::Member::Role::Member,
                    ""),
         mockMember(210, "Kaveh", "last seen recently",
                    telim::data::Member::Role::Member, ""),
         mockMember(211, "Roya", "online", telim::data::Member::Role::Member,
                    ""),
         mockMember(212, "Parsa", "last seen 3 hours ago",
                    telim::data::Member::Role::Member, "")},
        12);
    // Full info for Alice (-2) + the two groups + the mock account.
    {
        telim::data::PeerFull alice;
        alice.peerId = -2;
        alice.photoFileId = 4242;  // mock full photo (report-photo box)
        alice.bio = "Design systems, CUI and way too many side projects.";
        alice.usernames = {"alice"};
        alice.phoneHidden = true;
        g_session.setPeerFull(alice);
        telim::data::PeerFull family;
        family.peerId = -3;
        family.bio = "Sunday lunch is at 1pm, don't be late.";
        family.memberCount = 6;
        g_session.setPeerFull(family);
        telim::data::PeerFull news;
        news.peerId = -4;
        news.bio = "Official Telegram news and updates.";
        news.memberCount = 1200000;
        news.canGetStatistics = true;
        g_session.setPeerFull(news);
        // The mock account (my user): the AccountInfo screen reads
        // peerFull(myUserId) + peer(myUserId).
        g_session.setMyUserId(1000);
        telim::Json me = telim::Json::makeObj();
        me.set("@type", telim::Json::makeStr("user"));
        me.set("id", telim::Json::makeInt(1000));
        me.set("first_name", telim::Json::makeStr("Demo"));
        me.set("last_name", telim::Json::makeStr("User"));
        me.set("username", telim::Json::makeStr("demo"));
        me.set("phone_number", telim::Json::makeStr(""));
        telim::Json utype = telim::Json::makeObj();
        utype.set("@type", telim::Json::makeStr("userTypeRegular"));
        me.set("type", utype);
        telim::Json ustatus = telim::Json::makeObj();
        ustatus.set("@type", telim::Json::makeStr("userStatusOnline"));
        ustatus.set("expires", telim::Json::makeInt(0));
        me.set("status", ustatus);
        g_session.applyUser(me);
        telim::data::PeerFull meFull;
        meFull.peerId = 1000;
        meFull.bio = "Mock account — no live connection.";
        meFull.usernames = {"demo"};
        meFull.phoneHidden = true;
        g_session.setPeerFull(meFull);
    }
    // Statistics for Telegram News (-4): overview tiles + two charts
    // + a ranked list + recent posts.
    {
        telim::data::ChatStatistics stats;
        stats.loaded = true;
        stats.period = "Last 30 days";
        stats.overview = {{"Members", 1200000, 1195000},
                          {"Mean views per post", 840000, 810000},
                          {"Mean shares per post", 12000, 11000},
                          {"Mean reactions per post", 45000, 42000}};
        int64_t nowMs = (int64_t)std::time(nullptr) * 1000;
        telim::data::StatChart views;
        views.title = "Views";
        views.kind = "line";
        views.lineNames = {"Views"};
        std::vector<int64_t> viewVals;
        for (int i = 29; i >= 0; i--) {
            views.x.push_back(nowMs - (int64_t)i * 86400000);
            viewVals.push_back(800000 + (int64_t)((i * 1371) % 90000));
        }
        views.lineValues = {viewVals};
        telim::data::StatChart members;
        members.title = "Members";
        members.kind = "bar";
        members.lineNames = {"Joined", "Left"};
        std::vector<int64_t> joined, left;
        for (int i = 29; i >= 0; i--) {
            members.x.push_back(nowMs - (int64_t)i * 86400000);
            joined.push_back(1200 + (int64_t)((i * 53) % 400));
            left.push_back(300 + (int64_t)((i * 29) % 200));
        }
        members.lineValues = {joined, left};
        stats.charts = {views, members};
        telim::data::StatRankedRow top;
        top.peerId = 301;
        top.name = "Top poster";
        top.messages = 48;
        top.invitations = 12;
        stats.ranked = {{"Members", {top}}};
        telim::data::StatRecentPost post;
        post.messageId = 2;
        post.preview = "New: collectible gifts, improved stories and "
                       "faster media";
        post.views = 912000;
        post.forwards = 15400;
        post.reactions = 48200;
        stats.recentPosts = {post};
        g_session.setChatStatistics(-4, stats);
    }
    // Mock LiveInfo values the settings screens read.
    {
        telim::ApiWrap::LiveInfo &li = g_api.liveInfo();
        auto makeSession = [](int64_t id, bool current, const char *app,
                              const char *device, const char *platform,
                              const char *ip) {
            telim::Json s = telim::Json::makeObj();
            s.set("@type", telim::Json::makeStr("session"));
            s.set("id", telim::Json::makeInt(id));
            s.set("is_current", telim::Json::makeBool(current));
            s.set("api_id", telim::Json::makeInt(0));
            s.set("application_name", telim::Json::makeStr(app));
            s.set("application_version", telim::Json::makeStr("0.1.0"));
            s.set("is_official_application", telim::Json::makeBool(false));
            s.set("device_model", telim::Json::makeStr(device));
            s.set("platform", telim::Json::makeStr(platform));
            s.set("system_version", telim::Json::makeStr("Linux"));
            s.set("log_in_date", telim::Json::makeInt(1700000000));
            s.set("last_active_date", telim::Json::makeInt(1700000000));
            s.set("ip", telim::Json::makeStr(ip));
            s.set("country", telim::Json::makeStr("—"));
            s.set("region", telim::Json::makeStr("—"));
            s.set("can_accept_calls", telim::Json::makeBool(true));
            s.set("can_accept_secret_chats", telim::Json::makeBool(false));
            return s;
        };
        telim::Json sessions = telim::Json::makeObj();
        sessions.set("@type", telim::Json::makeStr("sessions"));
        telim::Json sessArr = telim::Json::makeArr();
        sessArr.push(makeSession(123456, true, "Telim", "Linux Desktop",
                                 "Linux", "127.0.0.1"));
        sessArr.push(makeSession(789012, false, "Telegram Android",
                                 "Pixel 8", "Android", "10.0.0.2"));
        sessions.set("sessions", sessArr);
        sessions.set("inactive_session_ttl_days", telim::Json::makeInt(90));
        li.sessions = sessions;

        telim::Json blocked = telim::Json::makeObj();
        blocked.set("@type", telim::Json::makeStr("messageSenders"));
        blocked.set("total_count", telim::Json::makeInt(1));
        telim::Json blockedArr = telim::Json::makeArr();
        telim::Json sender = telim::Json::makeObj();
        sender.set("@type", telim::Json::makeStr("messageSenderUser"));
        sender.set("user_id", telim::Json::makeInt(999));
        blockedArr.push(sender);
        blocked.set("senders", blockedArr);
        li.blocked = blocked;

        telim::Json websites = telim::Json::makeObj();
        websites.set("@type", telim::Json::makeStr("connectedWebsites"));
        telim::Json webArr = telim::Json::makeArr();
        telim::Json site = telim::Json::makeObj();
        site.set("@type", telim::Json::makeStr("connectedWebsite"));
        site.set("id", telim::Json::makeInt(1));
        site.set("domain_name", telim::Json::makeStr("example.org"));
        site.set("bot_user_id", telim::Json::makeInt(0));
        site.set("browser", telim::Json::makeStr("Firefox"));
        site.set("platform", telim::Json::makeStr("Linux"));
        site.set("log_in_date", telim::Json::makeInt(1700000000));
        site.set("last_active_date", telim::Json::makeInt(1700000000));
        site.set("ip", telim::Json::makeStr("10.0.0.3"));
        site.set("location", telim::Json::makeStr("—"));
        webArr.push(site);
        websites.set("websites", webArr);
        li.websites = websites;

        telim::Json pw = telim::Json::makeObj();
        pw.set("@type", telim::Json::makeStr("passwordState"));
        pw.set("has_password", telim::Json::makeBool(false));
        pw.set("password_hint", telim::Json::makeStr(""));
        pw.set("has_recovery_email_address", telim::Json::makeBool(false));
        pw.set("has_passport_data", telim::Json::makeBool(false));
        pw.set("recovery_email_address_code_info",
               telim::Json::makeObj());
        pw.set("login_email_address_pattern", telim::Json::makeStr(""));
        pw.set("pending_reset_date", telim::Json::makeInt(0));
        li.passwordState = pw;

        telim::Json premium = telim::Json::makeObj();
        premium.set("@type", telim::Json::makeStr("premiumState"));
        telim::Json pstate = telim::Json::makeObj();
        pstate.set("@type",
                   telim::Json::makeStr("premiumStateNoPaymentOption"));
        premium.set("state", pstate);
        li.premiumState = premium;

        telim::Json passkeys = telim::Json::makeObj();
        passkeys.set("@type", telim::Json::makeStr("passkeys"));
        passkeys.set("passkeys", telim::Json::makeArr());
        li.passkeys = passkeys;

        telim::Json arch = telim::Json::makeObj();
        arch.set("@type", telim::Json::makeStr("archiveChatListSettings"));
        arch.set("archive_and_mute_new_chats_from_unknown_users",
                 telim::Json::makeBool(true));
        arch.set("keep_unmuted_chats_archived", telim::Json::makeBool(false));
        arch.set("keep_chats_from_folders_archived",
                 telim::Json::makeBool(false));
        li.archiveSettings = arch;

        telim::Json ttl = telim::Json::makeObj();
        ttl.set("@type", telim::Json::makeStr("messageAutoDeleteTime"));
        ttl.set("time", telim::Json::makeInt(0));
        li.defaultTtl = ttl;

        telim::Json attl = telim::Json::makeObj();
        attl.set("@type", telim::Json::makeStr("accountTtl"));
        attl.set("days", telim::Json::makeInt(90));
        li.accountTtl = attl;

        telim::Json bizLinks = telim::Json::makeObj();
        bizLinks.set("@type", telim::Json::makeStr("businessChatLinks"));
        bizLinks.set("links", telim::Json::makeArr());
        li.businessChatLinks = bizLinks;
    }
    // Chat-list batch 1 mock states, so every row variant is on screen:
    // Family Group is a basic group (history can be cleared for self),
    // Design Team is the user's own group (Delete group for everyone),
    // Telegram News is muted for good (grey badge + mute mark), Carol is
    // marked as unread (dot), Dave is muted for 8 hours.
    if (telim::data::Chat *c = g_session.chat(-3))
        c->canBeDeletedOnlyForSelf = true;
    if (telim::data::Chat *c = g_session.chat(-6)) {
        c->canBeDeletedOnlyForSelf = true;
        c->canBeDeletedForAllUsers = true;
    }
    if (telim::data::Chat *c = g_session.chat(-4)) {
        c->mute = telim::data::Chat::Mute::Muted;
        c->muteUntil = 0;
    }
    if (telim::data::Chat *c = g_session.chat(-8)) c->markedUnread = true;
    if (telim::data::Chat *c = g_session.chat(-10)) {
        c->mute = telim::data::Chat::Mute::Muted;
        c->muteUntil = (int64_t)std::time(nullptr) + 8 * 3600;
    }
    // One mock folder ("Work") so the Folders screen has a row.
    {
        telim::data::ChatFolder work;
        work.id = 1;
        work.name = "Work";
        work.includedChatIds = {-6};
        g_session.setFolder(work);
        // Batch 9: a second folder so reorder has something to move.
        telim::data::ChatFolder friends;
        friends.id = 2;
        friends.name = "Friends";
        friends.includeContacts = true;
        friends.excludeMuted = true;
        g_session.setFolder(friends);
    }
    seedMockHistoryCore();
    seedMockBatch4();
    seedMockBatch5();
    seedMockBatch7();
    seedMockBatch9();
    seedMockBatch10();
}

int g_selected = 1;  // Alice (mock) / first chat (live)
int64_t g_selectedChatId = 0;

// Core-messaging state (owned here, rendered by the dialogs/history/
// boxes modules). Drafts live in the Session now (history module) —
// the old g_draft/g_drafts stash is gone.
telim::dialogs::DialogsState g_dialogsState;
telim::history::HistoryState g_historyState;
bool g_globalSearchActive = false;  // list column shows search results
telim::boxes::PeerListBoxState g_newChatBoxState;
bool g_newChatBoxOpen = false;
int64_t g_pendingSelectChatId = 0;  // select once it arrives (new chat)

// Completion tranche state (owned here, drawn by drawOverlayBoxes /
// the chat view): reaction picker, schedule + mute pickers, send-files
// + share + pin + delete boxes, and the GIF-tab query state. The old
// forward PeerListBox (g_forwardBox*) is gone: forwarding goes through
// the share box (multi-select + comment); the plain delete confirm is
// gone too (the delete box carries the revoke choice).
telim::completion::ReactionPickerState g_reactPicker;
telim::completion::SchedulePickerState g_schedulePicker;
telim::completion::MutePickerState g_mutePicker;
telim::completion::SendFilesState g_sendFiles;
telim::completion::ShareState g_shareBox;
telim::completion::PinMessageState g_pinBox;
telim::completion::UnpinMessageState g_unpinBox;  // boxes-A
telim::completion::ReportBoxState g_reportBox;    // boxes-A
telim::completion::ReportPhotoState g_reportPhotoBox;  // boxes tail-A
telim::completion::UnpinAllState g_unpinAllBox;        // boxes tail-A
int64_t g_unpinAllPendingExtra = 0;  // unpinAllChatMessages in flight
int64_t g_unpinAllPendingChatId = 0;
std::string g_pendingToastText;  // toast queued from applyUpdates (no ui)
telim::completion::DeleteMessageState g_deleteBox;
telim::completion::GifTabState g_gifTab;
// Boxes B tranche state (owned here, drawn by drawOverlayBoxes):
// ringtones, self-destruction TTL, username, translate, URL auth.
telim::boxesb::RingtonesState g_ringtonesBox;
telim::boxesb::SelfDestructState g_selfDestructBox;
telim::boxesb::UsernameState g_usernameBox;
telim::boxesb::TranslateState g_translateBox;
// Batch 10: chat translation / transcription / sponsored messages and
// bots (start, info card, menu button, callbacks, inline mode).
telim::msgx::State g_msgx;
telim::bots::State g_bots;
std::string g_debugTranslate, g_debugTranscribe, g_debugBot;
bool g_debugSponsored = false;
int g_debugBatch10Frames = 0;
constexpr int64_t kMockNoticias = -14;   // Spanish channel (translate, ad)
constexpr int64_t kMockHelperBot = -15;  // mock bot
constexpr int64_t kMockMia = -16;        // voice + round video
telim::boxesb::UrlAuthState g_urlAuthBox;
int64_t g_gifBotRequestExtra = 0;  // @extra of searchPublicChat (GIF bot)
fluid::ChatFilter g_lastSyncedFilter = fluid::ChatFilter::All;
bool g_dialogsFilterSynced = false;

// ---------------------------------------------------------------- P2 media state
// Audio engine (shared by the player bar, the voice rows and the
// video player's audio chunks), media viewer, stories viewer, player
// bar, and the photo editor (one open editor at a time).
telim::media::AudioEngine g_audio;
// Completion B: multi-account registry (per-account TDLib data dirs),
// the MPRIS service for the audio engine, and the secret-chat flow.
telim::accounts::AccountManager g_accounts;
telim::media::MprisService g_mpris;
bool g_mprisStarted = false;  // start attempted once (never retried noisily)
bool g_accountsOpen = false;  // accounts panel
telim::boxes::PeerListBoxState g_secretBoxState;
bool g_secretBoxOpen = false;  // "New secret chat" contact picker
int64_t g_secretCreateExtra = 0;  // @extra of createNewSecretChat in flight
bool g_justRegistered = false;  // set on registerUser; toast once at Ready
bool g_closeSecretConfirmOpen = false;  // close-secret-chat confirm box
int64_t g_closeSecretChatId = 0;  // chat id awaiting close confirmation
std::string g_pendingRemoveAccountId;  // account awaiting remove confirm
telim::ui::mediaviewer::ViewerState g_viewer;
// OCR packaging dev override (TELIM_DEBUG_OCR=1): run recognition
// once the viewer has loaded — set in main(), consumed after
// drawMediaViewer (see above).
bool g_ocrAutoRun = false;
telim::ui::stories::StoriesState g_stories;
telim::ui::playerbar::PlayerBarState g_playerBar;
std::optional<telim::editor::EditorState> g_editor;
std::string g_editorPath;  // file the open editor is editing
bool g_storiesDirty = false;  // a StoryUpdated event arrived: rebuild items
// Batch 4: stories strip / own-story sheets and inspector dialogs.
telim::ui::storystrip::State g_storyStrip;
telim::inspector::State g_inspector;
// Batch 5: poll/checklist creation box, poll voters dialog, the
// scheduled / pinned sections and the thread view, the stop-poll
// confirmation, and the dev hooks that open each state (mock).
telim::polls::CreateState g_pollCreate;
telim::polls::VotersState g_pollVoters;
telim::sections::State g_sections;
// Batch 6: groups / channels administration (manage sheet, create,
// join by link, join requests bar). TELIM_DEBUG_ADMIN opens a screen.
telim::admin::View g_admin;
std::string g_debugAdmin;
int g_debugAdminFrames = 0;
// Batch 7: forum topics + Saved Messages topics. TELIM_DEBUG_FORUM
// opens a state (mock).
telim::forum::View g_forum;
// Batch 8: the stickers / emoji / GIF popover, the set box, the custom
// emoji cache. TELIM_DEBUG_PICKER=emoji|stickers|gifs|set|search opens it
// in mock mode.
telim::stickers::View g_stickers;
std::string g_debugPicker;
int g_debugPickerFrames = 0;
std::string g_debugForum;
int g_debugForumFrames = 0;
int64_t g_stopPollChatId = 0, g_stopPollId = 0;
std::string g_debugPolls;      // TELIM_DEBUG_POLLS
std::string g_debugScheduled;  // TELIM_DEBUG_SCHEDULED
std::string g_debugPinned;     // TELIM_DEBUG_PINNED (list|unpinall)
std::string g_debugThread;     // TELIM_DEBUG_THREAD (comments|replies)
int g_debugBatch5Frames = 0;
std::string g_debugStories;    // TELIM_DEBUG_STORIES (mock)
std::string g_debugInspector;  // TELIM_DEBUG_INSPECTOR=<members|media|...>
int g_debugB4Frames = 0;
int64_t g_storySeenChat = 0;   // last story marked viewed (chat, id)
int32_t g_storySeenId = 0;
// Thumbnail texture cache: local path -> cui_texture. cui_image_load
// decodes from disk on every call, so the cache is load-once (capped
// at 64 entries; the oldest entry is evicted). Textures live for the
// process lifetime of the CUI context.
std::map<std::string, cui_texture> g_thumbCache;
// Inspector shared-media request state (live mode): the (chat, tab)
// already requested, and the entries built for the current frame.
int64_t g_sharedRequestedChat = 0;
int g_sharedRequestedTab = -1;
std::vector<fluid::FluidInspectorData::SharedMediaEntry> g_sharedEntries;
// Profiles + settings tranche: the local settings store (loaded from
// ~/.config/telim/settings.conf at startup, saved on change), the
// settings dialog state and the info-pane dialog state.
telim::settings::Store g_settingsStore;
telim::settingsui::SettingsUiState g_settingsUi;
// Batch 9: desktop notifications (org.freedesktop.Notifications over
// the D-Bus wire code), the notification centre (policy, grouping,
// actions) and the frames it needs after handleUpdates.
telim::platform::NotificationBus g_notifyBus;
telim::notify::Center g_notify;
bool g_notifyStarted = false;
bool g_debugNotify = false;       // TELIM_DEBUG_NOTIFY=1
bool g_debugNotifyFired = false;
std::vector<std::string> g_notifyLog;
std::vector<Json> g_notifyIncoming;  // updateNewMessage messages
std::vector<std::pair<int64_t, int64_t>> g_notifyReads;  // chat, last read
int64_t g_colorSchemeAskedAt = 0;
int g_systemColorScheme = 0;  // portal value (0 = unknown)

// Batch 10 mock data: a Spanish channel the server marks translatable
// (translate bar, sponsored message), a bot with a description,
// commands and a web-app menu button (empty chat: info card + Start),
// and a private chat with a voice message and a round video.
void seedMockBatch10() {
    const auto &es = telim::msgx::mockSpanishPosts();
    std::vector<telim::data::Message> posts;
    for (size_t i = 0; i < es.size(); i++)
        posts.push_back(mockMsg((int64_t)i + 1, es[i].c_str(), false,
                                mockDate(0, 8 + (int)i, 5), ""));
    addMockChat(kMockNoticias, "Noticias Telim", "Channel", "86K subscribers", 4, false,
                false, posts);
    if (telim::data::Chat *c = g_session.chat(kMockNoticias)) {
        c->memberStatus = 1;
        for (auto &m : c->messages) m.isChannelPost = true;
    }
    g_msgx.chats[kMockNoticias].known = true;
    g_msgx.chats[kMockNoticias].translatable = true;
    // English channel, also translatable: no bar (already English).
    g_msgx.chats[-4].known = true;
    g_msgx.chats[-4].translatable = true;

    telim::data::Peer bot;
    bot.id = kMockHelperBot;
    bot.name = "Telim Helper";
    bot.username = "telimhelperbot";
    bot.isBot = true;
    g_session.upsertPeer(bot);
    addMockChat(kMockHelperBot, "Telim Helper", "Bot", "bot", 0, false, false, {});
    telim::bots::BotInfo info;
    info.loaded = true;
    info.shortDescription = "Looks things up, converts units and shares pictures.";
    info.description =
        "I look up words, convert units and find pictures for your chats.\n\n"
        "Type /help to see what I can do, or use me inline in any chat: "
        "@telimhelperbot cats";
    info.menuText = "Open app";
    info.menuUrl = "https://example.org/telim-helper";
    const char *cmds[][2] = {{"start", "Start the bot"},
                             {"help", "What this bot can do"},
                             {"define", "Look up a word"},
                             {"convert", "Convert units"},
                             {"settings", "Your preferences"}};
    for (auto &c : cmds) {
        telim::chathelpers::BotCommand bc;
        bc.command = c[0];
        bc.description = c[1];
        bc.botId = kMockHelperBot;
        bc.botUsername = "telimhelperbot";
        info.commands.push_back(bc);
    }
    g_bots.info[kMockHelperBot] = info;
    g_bots.infoRequested.insert(kMockHelperBot);

    std::string F = g_fixturesDir.empty() ? std::string() : g_fixturesDir + "/";
    std::vector<telim::data::Message> mia;
    mia.push_back(mockMsg(1, "Landing in 10, I'll send a voice note", false, mockDate(0, 9, 40), ""));
    {
        telim::data::Message v = mockMediaMsg(2, "voice", "messageVoiceNote",
                                              F.empty() ? std::string() : F + "voice.wav", false,
                                              mockDate(0, 9, 52), "", 0, 0, 14, "", "audio/ogg");
        v.text.clear();
        mia.push_back(v);
    }
    {
        telim::data::Message r = mockMediaMsg(3, "videoNote", "messageVideoNote", "", false,
                                              mockDate(0, 9, 55), "", 240, 240, 9, "", "video/mp4");
        r.text.clear();
        mia.push_back(r);
    }
    mia.push_back(mockMsg(4, "Safe travels!", true, mockDate(0, 9, 57), "Read"));
    addMockChat(kMockMia, "Mia", "Chat", "online", 2, false, false, mia);
}

void seedMockBatch9() {
    telim::settingsx::seedMock(g_settingsUi.extra, g_session);
    g_notify.seedMock(g_session, (int64_t)std::time(nullptr));
    g_settingsUi.center = &g_notify;
}

telim::info::InfoState g_infoState;
// Features tranche state (calls, inline bots, tgw, Passport, payments,
// IV, export, statistics pages, WebAuthn). Drawn by draw_features()
// below; opened by the TELIM_DEBUG_* dev overrides in main().
telim::calls::CallsState g_callsState;
// Batch 12: the 1:1 call controller (TDLib call flow <-> call engine).
// Created in main() once g_mock is known; the panel reaches it through
// telim::calls::callController().
std::unique_ptr<telim::calls::CallController> g_callCtl;

// Starts a 1:1 call from a chat header / profile / inspector button.
// Only private chats can be called (in TDLib a private chat's id is the
// user's id).
void startCallFromChat(cui_ctx *ui, int64_t chatId, bool video) {
    const telim::data::Chat *chat = g_session.chat(chatId);
    if (!chat || chat->kind != "Chat") {
        cui_toast_ex(ui, "Calls are available in one-on-one chats.", nullptr);
        return;
    }
    if (!g_callCtl) return;
    std::string err;
    if (!g_callCtl->startOutgoing(g_callsState.activeCall, chatId,
                                  chat->title, video, err))
        cui_toast_ex(ui, err.c_str(), nullptr);
    else
        g_callsState.callError.clear();
}
telim::webauthn::PasskeyState g_passkeyState;
telim::inline_bots::InlineBotsState g_inlineBotsState;
telim::tgw::TgwState g_tgwState;
telim::passport::PassportState g_passportState;
telim::payments::PaymentState g_paymentState;
// Batch 13: Premium / Stars / boosts / business / paid content dialogs.
telim::premium::State g_premium;
telim::iv::IvState g_ivState;
telim::exporter::ExportState g_exportState;
telim::info::StatsPageState g_statsPageState;
// Wallet + News tracks (P3): wallet UI state, News controller + view
// state. Drawn by draw_features() below; opened by the main-menu rows
// (activateMenuRow) and the TELIM_DEBUG_WALLET / TELIM_DEBUG_NEWS
// dev overrides in main().
telim::walletui::WalletUiState g_walletState;
telim::news::NewsController g_news;
telim::newsui::NewsUiState g_newsUi;
// Completion C: live-stream viewer state + its mock/local player.
// Opened by the main-menu "Live Streams" row and the
// TELIM_DEBUG_LIVESTREAM dev override in main().
telim::ui::livestream::LiveStreamState g_liveStream;
telim::ui::livestream::LivePlayer g_livePlayer;
// Stream tranche: the segment feeder driving the live panel (polls
// getGroupCallStreams, fetches segments in time order, appends them
// to the player's growing RangeFile). g_liveMockSource drives it in
// TELIM_DEBUG_LIVESTREAM_SEGMENTS mode with canned TDLib-shaped
// responses; g_liveMockResponses are those replies, queued during the
// feeder tick and routed to the feeder right after (the feeder
// matches them by @extra, which is only assigned once send()
// returns — so a synchronous mock reply cannot be routed inside
// send() itself).
telim::ui::livestream::SegmentFeeder g_liveFeeder;
std::unique_ptr<telim::ui::livestream::MockSegmentSource> g_liveMockSource;
std::vector<Json> g_liveMockResponses;
int64_t g_liveMockExtra = 0;
bool g_liveFeederStarted = false;  // start once per panel opening
bool g_liveMockViewers = false;    // simulate viewer counts in mock mode
bool g_liveEnded = false;          // end-of-stream tail grace finished
int64_t g_liveEndMs = 0;           // when the feeder reported Ended
std::string g_liveTempPath;        // live RangeFile temp file
int g_liveTempCounter = 0;
// Boxes group C: story boxes, reactions settings, star-gift /
// sticker-creator clusters, select-future-owner box. Drawn by
// draw_features() below; opened by the TELIM_DEBUG_STORY_DRAFT /
// TELIM_DEBUG_STORY_PRIVACY / TELIM_DEBUG_REACTIONS_SETTINGS /
// TELIM_DEBUG_STAR_GIFT / TELIM_DEBUG_STICKER_CREATOR /
// TELIM_DEBUG_OWNER dev overrides in main().
telim::boxes_c::BoxesCState g_boxesCState;
int g_statsOpen = 0;         // TELIM_DEBUG_STATS*: 0 none, 1 stats,
// 2 message statistics, 3 revenue statistics
int64_t g_statsMessageId = 0;
int64_t g_statsRevenueChatId = 0;

// ---------------------------------------------------------------- Fluid state
fluid::FluidState g_fluid;
bool g_focusSearch = false;   // Ctrl+K: focus the chat search next frame
float g_lastViewportW = 0;    // split ratios reset from tokens on resize
float g_savedListRatio = -1;  // ratios persisted when they move
float g_savedChatRatio = -1;

// Forward declarations (defined with frame() at the end of the file;
// the rail's menu button calls activateMenuRow).
void activateMenuRow(cui_ctx *ui, const std::string &id);
void handleTrayAction(cui_ctx *ui, const telim::tray::Action &a);
void selectChat(int index);  // defined with the Fluid selection helpers
void openShareBox(int64_t fromChatId, int64_t messageId);
void openDeleteBox(int64_t chatId, int64_t messageId);
void openSharedMediaMessage(int64_t chatId, int tab, int64_t messageId);
void pumpStreamingDownloads();  // media helpers, defined below applyUpdates
void openEditorForPath(const std::string &path);  // media helpers, below

// ---------------------------------------------------------------- live mode state
bool g_mock = false;
bool g_startAttempted = false;
bool g_chatsRequested = false;
bool g_wasReady = false;
char g_phone[64] = "";
char g_code[32] = "";
char g_password[128] = "";
char g_firstName[64] = "";
char g_lastName[64] = "";
telim::Credentials g_creds;  // kept for auth resets (never logged)

// ------------------------------------------------------------- login + shell
// QR-first login (review: intro_start.cpp:34): the welcome screen goes to
// the QR screen; phone is the fallback. The local screen is separate from
// the TDLib auth state: TDLib 1.8.71 has no call to return from
// WaitOtherDeviceConfirmation to WaitPhoneNumber, so going QR -> phone
// after the token arrived uses TdClient::resetAuth() (fresh database).
telim::shell::Shell g_shell;
telim::tray::Tray g_tray;
bool g_trayStarted = false;
bool g_windowIconSet = false;  // _NET_WM_ICON set once from the brand mark
bool g_windowVisible = true;

// The chat the user is looking at right now (0 when the window is
// hidden or minimised): messages there never pop a notification.
int64_t notifyFocusedChat() {
    if (!g_windowVisible) return 0;
    if (cui_app_window_state(nullptr) == CUI_WINDOW_MINIMIZED) return 0;
    return g_selectedChatId;
}

void notifyShow(const telim::notify::Incoming &in) {
    int64_t now = (int64_t)std::time(nullptr);
    g_notify.prefs = telim::notify::prefsFromStore(g_settingsStore);
    g_notify.inlineReply = g_notifyBus.hasCapability("inline-reply");
    uint64_t cookie = 0;
    telim::platform::Notification n;
    telim::notify::Decision d;
    if (!g_notify.onIncoming(g_session, in, now, notifyFocusedChat(), cookie,
                             n, d)) {
        if (g_debugNotify)
            std::fprintf(stderr, "telim: notification skipped (%s)\n",
                         telim::notify::skipName(d.skip));
        return;
    }
    bool sent = g_notifyBus.notify(cookie, n);
    if (d.sound) telim::media::playNotificationTone(g_notify.prefs.volume);
    if (g_debugNotify)
        std::fprintf(stderr, "telim: notification %s: %s — %s\n",
                     sent ? "sent" : "logged (no notification server)",
                     n.summary.c_str(), n.body.c_str());
}

// After handleUpdates: new messages -> notifications, reads -> close.
void processNotifications() {
    for (const Json &m : g_notifyIncoming) {
        telim::notify::Incoming in;
        if (telim::notify::parseIncoming(m, in)) notifyShow(in);
    }
    g_notifyIncoming.clear();
    for (const auto &r : g_notifyReads)
        for (uint64_t c : g_notify.onRead(r.first, r.second))
            g_notifyBus.close(c);
    g_notifyReads.clear();
}
bool g_firstFrame = true;
bool g_welcomeDone = false;    // user pressed "Start Messaging"
bool g_qrRequested = false;    // requestQrCodeAuthentication sent
bool g_phoneChosen = false;    // user picked the phone fallback
char g_countryCode[8] = "+1";  // dial code for the phone screen
char g_countryName[64] = "United States";
char g_pendingPhone[64] = "";   // phone to submit after a QR->phone reset
bool g_phonePending = false;    // reset done, submit g_pendingPhone next frame
char g_email[128] = "";
bool g_passwordRecoveryMode = false;
char g_recoveryCode[32] = "";
bool g_resetConfirmOpen = false;   // reset-account confirm box
bool g_termsOpen = false;          // terms modal (registration / pushed)
bool g_termsAgreed = false;        // registration terms agreed this run
bool g_termsDeclineOpen = false;   // terms-decline second box
bool g_termsDeleteOpen = false;    // terms-decline delete confirm
bool g_logoutConfirmOpen = false;
char g_passcodeTry[128] = "";
char g_passcodeError[128] = "";
char g_setupEmail[128] = "";
char g_setupEmailCode[32] = "";
char g_setupEmailError[128] = "";
telim::kit::QrCache g_qrCache;
telim::qr::Matrix g_qrMatrix;
std::string g_qrMatrixLink;
int g_codeLength = 5;              // from CodeInfo, default 5
int64_t g_codeDeadline = 0;        // unix time the SMS timeout ends
bool g_callTriggered = false;      // voice-call resend already sent
bool g_codeSubmitted = false;      // a code check is in flight
char g_codeError[128] = "";
// Dev-only (mock mode): TELIM_LOGIN_SCREEN=qr|phone|code|email|password|
// registration renders that login screen with fake data for screenshots.
std::string g_mockLoginScreen;

// Static country data for the phone screen (public dial-code facts,
// re-derived — not copied from tdesktop's countries/ data).
struct Country {
    const char *name;
    const char *code;
};
const Country kCountries[] = {
    {"United States", "+1"}, {"Canada", "+1"}, {"United Kingdom", "+44"},
    {"Germany", "+49"}, {"France", "+33"}, {"Italy", "+39"}, {"Spain", "+34"},
    {"Netherlands", "+31"}, {"Sweden", "+46"}, {"Poland", "+48"},
    {"Ukraine", "+380"}, {"Russia", "+7"}, {"Turkey", "+90"},
    {"Iran", "+98"}, {"India", "+91"}, {"Pakistan", "+92"},
    {"China", "+86"}, {"Japan", "+81"}, {"South Korea", "+82"},
    {"Brazil", "+55"}, {"Mexico", "+52"}, {"Australia", "+61"},
    {"United Arab Emirates", "+971"}, {"Saudi Arabia", "+966"},
    {"Israel", "+972"}, {"Egypt", "+20"}, {"Nigeria", "+234"},
    {"South Africa", "+27"},
};


void text(cui_ctx *ui, const char *s, cui_font font, float size, cui_color color,
          bool nowrap, cui_size width) {
    cui_text_opts o{};
    o.font = font;
    o.size = size;
    o.color = color;
    o.nowrap = nowrap;
    o.width = width;
    cui_text_ex(ui, s, &o);
}

float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

// ------------------------------------------------------- live store (TDLib -> UI)
// The Session (src/data/model.h) owns the store; ApiWrap (src/apiwrap/)
// routes TDLib updates into it and sends requests. This file keeps only
// the UI-side glue: which chat is selected and when to mark it read.

int findChatIndex(int64_t id) {
    const auto &chats = g_session.chats();
    for (int i = 0; i < (int)chats.size(); i++)
        if (chats[i].id == id) return i;
    return -1;
}

void onSelectChatLive(int index) {
    if (g_mock || index < 0 || index >= (int)g_session.chats().size()) return;
    telim::data::Chat *c = g_session.chat(g_session.chats()[index].id);
    if (!c || c->id == 0) return;  // placeholder rows have no live chat
    g_selectedChatId = c->id;
    c->unread = 0;
    if (!c->messages.empty())
        g_api.viewMessages(c->id, {c->messages.back().id}, true);
    if (!c->historyLoaded) {
        c->historyLoaded = true;
        g_api.requestHistory(c->id, 0, 50);
    }
    // Profiles tranche: the inspector shows the full info, the member
    // list and (for channels/groups) the statistics. Request each once
    // per chat; the responses land in Session (PeerFull / members /
    // ChatStatistics) via ApiWrap::handleUpdates.
    if (!g_session.peerFull(c->id)) {
        if (c->kind == "Group" || c->kind == "Channel") {
            if (c->kind == "Group")
                g_api.requestBasicGroupFullInfo(c->id);
            else
                g_api.requestSupergroupFullInfo(c->id);
        } else {
            g_api.requestUserFullInfo(c->id);
        }
    }
    if (c->kind == "Group" || c->kind == "Channel") {
        // Channels (supergroups) use getSupergroupMembers; basic
        // groups get their member list inside basicGroupFullInfo
        // (requested above), so no separate members request.
        if (c->kind == "Channel" && !g_session.membersLoaded(c->id))
            g_api.requestSupergroupMembers(c->id, 0, 200);
        if (!g_session.chatStatistics(c->id))
            g_api.requestChatStatistics(c->id);
    }
}

void applyUpdates(const std::vector<Json> &updates) {
    // Secret-chat create flow: the createNewSecretChat response is a
    // `chat` object carrying our @extra. Remember it for selection
    // once it lands in the Session (updateNewChat may arrive first;
    // the pending-select block below handles the ordering either way).
    if (g_secretCreateExtra != 0) {
        for (const Json &frame : updates) {
            const Json *extra = frame.find("@extra");
            if (!extra || extra->asInt() != g_secretCreateExtra) continue;
            if (frame.tdType() == "chat") {
                const Json *id = frame.find("id");
                if (id) g_pendingSelectChatId = id->asInt();
            }
            g_secretCreateExtra = 0;  // chat response or error: done
            break;
        }
    }
    // Some frames are responses owned by the core-messaging modules,
    // not updates: route them first and keep them out of handleUpdates
    // (which would ignore the pinned `message` response and has no
    // branch for foundMessages / chats).
    std::vector<Json> rest;
    rest.reserve(updates.size());
    // Batch 11: in live mode, sync the chosen language pack once
    // (bundled / cached strings were painted at startup).
    static bool langSynced = false;
    auto langSend = [](const telim::Json &r) -> int64_t {
        return g_mock ? 0 : g_api.client().send(r);
    };
    if (!g_mock && !langSynced) {
        langSynced = true;
        telim::i18n::Controller &lc = telim::i18n::controller();
        if (!lc.savedId.empty() && lc.savedId != "en")
            telim::i18n::switchLanguage(lc, lc.savedId, langSend, false);
    }
    for (const Json &frame : updates) {
        // Batch 11: language-pack answers and updateLanguagePackStrings.
        if (telim::i18n::applyFrame(telim::i18n::controller(), frame, langSend)) continue;
        // Batch 9: settings answers (consumed), folder order (observed);
        // notification settings (observed) and scope answers (consumed);
        // new messages / reads are kept for processNotifications().
        if (telim::settingsx::applyFrame(g_settingsUi.extra, g_session, frame))
            continue;
        // Batch 10: translation / transcription / sponsored answers and
        // bot info / callback / inline answers (observed updates pass).
        if (telim::msgx::applyFrame(g_msgx, frame)) continue;
        // Batch 13: Premium / Stars / boosts / business answers.
        if (telim::premium::applyFrame(g_premium, frame)) continue;
        if (telim::bots::applyFrame(
                g_bots, frame,
                (int64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now().time_since_epoch())
                    .count()))
            continue;
        if (g_notify.applyFrame(frame, (int64_t)std::time(nullptr))) continue;
        {
            const std::string ft = frame.tdType();
            if (ft == "updateNewMessage") {
                if (const Json *m = frame.find("message"))
                    g_notifyIncoming.push_back(*m);
            } else if (ft == "updateChatReadInbox") {
                const Json *cid = frame.find("chat_id");
                const Json *lr = frame.find("last_read_inbox_message_id");
                if (cid && lr) g_notifyReads.push_back({cid->asInt(), lr->asInt()});
            }
        }
        if (telim::dialogs::applyGlobalSearchResponse(
                telim::dialogs::globalSearchResults(), g_session, frame))
            continue;
        // Completion tranche: in-chat search + GIF-tab inline results.
        if (telim::completion::applyChatSearchResponse(
                g_historyState.search, g_session, frame))
            continue;
        if (telim::completion::applyGifSearchResponse(g_gifTab, frame))
            continue;
        // Boxes-A: report-box + calendar-jump responses (matched by
        // @extra in their routers; the frames never reach handleUpdates).
        if (telim::completion::applyReportResponse(g_reportBox, frame)) {
            // The server asked for messages: fill the picker choices
            // from the selected chat's window (capped at 10 rows).
            if (g_reportBox.step ==
                    telim::completion::ReportStep::Messages &&
                g_reportBox.messageChoices.empty()) {
                if (const telim::data::Chat *c =
                        g_session.chat(g_selectedChatId)) {
                    for (const auto &m : c->messages) {
                        if (g_reportBox.messageChoices.size() >= 10) break;
                        std::string label = m.text;
                        if (label.size() > 80)
                            label = label.substr(0, 80) + "…";
                        if (label.empty()) label = "(message)";
                        g_reportBox.messageChoices.push_back({m.id, label});
                    }
                    g_reportBox.messageSelected.assign(
                        g_reportBox.messageChoices.size(), false);
                }
            }
            continue;
        }
        if (telim::completion::applyReportPhotoResponse(g_reportPhotoBox,
                                                        frame))
            continue;
        // Unpin-all (boxes tail-A): pinned state clears only on the
        // server Ok — an error keeps every pin and says so (toast is
        // queued via g_pendingToastText since applyUpdates has no ui).
        if (g_unpinAllPendingExtra != 0) {
            const Json *extra = frame.find("@extra");
            if (extra && extra->asInt() == g_unpinAllPendingExtra) {
                g_unpinAllPendingExtra = 0;
                if (frame.tdType() == "ok") {
                    g_session.clearAllPinned(g_unpinAllPendingChatId);
                    if (g_unpinAllPendingChatId == g_selectedChatId) {
                        g_historyState.pinnedMessageId = 0;
                        g_historyState.pinnedText.clear();
                        g_historyState.pinnedIds.clear();
                        g_historyState.pinnedTexts.clear();
                    }
                    g_pendingToastText = "All messages unpinned";
                } else {
                    const Json *msg = frame.find("message");
                    g_pendingToastText =
                        "Could not unpin all messages: " +
                        (msg ? msg->asString() : std::string("error"));
                }
                g_unpinAllPendingChatId = 0;
                continue;
            }
        }
        if (telim::completion::applyCalendarResponse(
                g_historyState.calendar, frame))
            continue;
        // Boxes-A: pin/unpin echo for the open chat — keep the pinned
        // bar in sync with the message's new state. The Session flag
        // itself is flipped by ApiWrap::handleUpdates below (the frame
        // falls through to `rest`).
        if (frame.tdType() == "updateMessageIsPinned") {
            const Json *cid = frame.find("chat_id");
            const Json *mid = frame.find("message_id");
            const Json *pin = frame.find("is_pinned");
            if (cid && mid && cid->asInt() == g_selectedChatId) {
                bool pinned = pin ? pin->asBool(false) : false;
                // Batch 5: keep the bar's list of pins in step.
                if (!pinned)
                    telim::history::pinnedRemove(g_historyState, mid->asInt());
                else if (!g_historyState.pinnedIds.empty())
                    g_historyState.pinnedRequestedForChat = 0;  // refetch
                if (!pinned &&
                    mid->asInt() == g_historyState.pinnedMessageId) {
                    g_historyState.pinnedMessageId = 0;
                    g_historyState.pinnedText.clear();
                } else if (pinned) {
                    g_historyState.pinnedMessageId = mid->asInt();
                    if (const telim::data::Chat *c =
                            g_session.chat(g_selectedChatId)) {
                        if (const auto *m =
                                telim::history::findMessageInWindow(
                                    *c, mid->asInt()))
                            g_historyState.pinnedText = m->text;
                    }
                    g_historyState.pinnedBarDismissed = false;
                }
            }
        }
        // Boxes-A: the getSavedAnimations response clears the GIF
        // tab's loading flag (the Session list itself is filled by
        // ApiWrap::handleUpdates below — the frame falls through).
        if (g_gifTab.savedPendingExtra != 0 &&
            frame.tdType() == "animations") {
            const Json *extra = frame.find("@extra");
            if (extra && extra->asInt() == g_gifTab.savedPendingExtra)
                g_gifTab.savedPendingExtra = 0;
        }
        // Boxes B tranche: ringtones list, username check,
        // translation result, URL-auth info / URL.
        if (telim::boxesb::applyRingtonesResponse(g_ringtonesBox, frame))
            continue;
        if (telim::boxesb::applyUsernameCheckResponse(g_usernameBox,
                                                      frame))
            continue;
        if (telim::boxesb::applyTranslateResponse(g_translateBox, frame))
            continue;
        if (telim::boxesb::applyUrlAuthResponse(g_urlAuthBox, frame))
            continue;
        if (telim::boxes_c::applyStarGiftResponse(g_boxesCState.starGift,
                                                  frame))
            continue;
        if (telim::info::applyInfoGiftsResponse(g_infoState, frame))
            continue;
        // Batch 4: stories (post / viewers / archive) and inspector
        // (admins / member ops / add / invite / block) responses.
        if (telim::ui::storystrip::applyStoriesResponse(g_storyStrip, g_session,
                                                        frame))
            continue;
        if (telim::inspector::applyResponse(g_inspector, g_session, frame))
            continue;
        // Batch 5: voters pages, scheduled / pinned / thread responses
        // (consumed) and the thread / list observers (not consumed).
        if (telim::polls::applyVotersResponse(g_pollVoters, frame)) continue;
        if (telim::sections::applyFrame(g_sections, g_session, frame)) continue;
        // Batch 6: admin sheet / create / join responses (consumed);
        // pending join requests (observed).
        if (telim::admin::applyFrame(g_admin, g_session, frame)) continue;
        // Batch 7: topic lists / Saved Messages topics (answers consumed,
        // topic updates observed).
        if (telim::forum::applyFrame(g_forum, g_session, frame)) continue;
        // Batch 8: sticker / GIF / emoji answers (consumed), sticker and
        // file updates (observed).
        if (telim::stickers::applyFrame(g_stickers, frame)) continue;
        if (telim::history::applyPinnedListResponse(g_historyState, frame)) continue;
        // GIF search-bot resolution: the searchPublicChat response for
        // the animation bot username carries the bot's chat id.
        if (g_gifBotRequestExtra != 0) {
            const Json *extra = frame.find("@extra");
            if (extra && extra->asInt() == g_gifBotRequestExtra) {
                if (frame.tdType() == "chat") {
                    if (const Json *id = frame.find("id"))
                        g_gifTab.botUserId = id->asInt();
                }
                g_gifBotRequestExtra = 0;
                continue;
            }
        }
        // Features tranche: call updates go to the calls state machine
        // (updateCall / updateGroupCall / participants / verification).
        // Passport/payment responses are matched by @extra in their own
        // senders (applyPassportResponse / applyPaymentResponse) and are
        // not routed here — live flows are untestable in this sandbox.
        // Batch 12: the controller owns 1:1 calls (updateCall,
        // updateNewCallSignalingData, the createCall answer).
        if (g_callCtl && g_callCtl->handleFrame(g_callsState.activeCall, frame,
                                                &g_callsState.history))
            continue;
        if (telim::calls::applyUpdateGroupCall(
                g_callsState.activeGroupCall, frame))
            continue;
        if (telim::calls::applyUpdateGroupCallParticipant(
                g_callsState.activeGroupCall, frame))
            continue;
        if (telim::calls::applyUpdateGroupCallVerificationState(
                g_callsState.activeGroupCall, frame))
            continue;
        // Wallet (P3): TON wallet state/gasless updates and transfer
        // results go to the wallet UI state (journal + tx hash +
        // three-way outcome). Consumed frames never reach
        // handleUpdates.
        if (telim::walletui::applyTonWalletUpdate(g_walletState, frame))
            continue;
        if (telim::walletui::applyTonWalletResponse(g_walletState, frame))
            continue;
        // Stream tranche: the live-stream feeder observes
        // updateGroupCall (viewer count, stream ended) without
        // consuming the frame — the calls state machine still owns
        // it — and consumes getGroupCallStreams /
        // getGroupCallStreamSegment responses matched by @extra.
        g_liveFeeder.observeUpdateGroupCall(frame);
        if (g_liveFeeder.onResponse(frame)) continue;
        int64_t pinnedChatId = g_selectedChatId;
        if (const Json *cid = frame.find("chat_id"))
            pinnedChatId = cid->asInt();
        if (telim::history::applyPinnedMessageResponse(
                g_historyState, pinnedChatId, frame))
            continue;
        rest.push_back(frame);
    }
    if (!rest.empty()) g_api.handleUpdates(rest, g_selectedChatId);
    processNotifications();
    // Live streaming: deliver newly-landed download ranges to the
    // media viewer's player (see pumpStreamingDownloads).
    pumpStreamingDownloads();
    if (g_selectedChatId != 0) {
        int idx = findChatIndex(g_selectedChatId);
        if (idx >= 0) g_selected = idx;
    }
    // New-chat flow: the chat we asked for has arrived — select it.
    if (g_pendingSelectChatId != 0) {
        int idx = findChatIndex(g_pendingSelectChatId);
        if (idx >= 0) {
            g_pendingSelectChatId = 0;
            selectChat(idx);
            g_fluid.singleShowChat = true;
        }
    }
}

// ------------------------------------------------------------- media helpers (P2)
// Thumbnail texture cache: load once per path (cui_image_load
// decodes from disk on every call). Falls back to the FFmpeg decoder
// for formats CUI cannot load (GIF first frame, WebP, ...).
cui_texture thumbnailTexture(cui_ctx *ui, const std::string &path) {
    if (path.empty()) return 0;
    auto it = g_thumbCache.find(path);
    if (it != g_thumbCache.end()) return it->second;
    if (g_thumbCache.size() >= 64) {
        auto first = g_thumbCache.begin();
        cui_image_destroy(ui, first->second);
        g_thumbCache.erase(first);
    }
    int w = 0, h = 0;
    cui_texture t = cui_image_load(ui, path.c_str(), &w, &h);
    if (!t) {
        telim::media::Image img;
        if (telim::media::decodeImageFile(path, img))
            t = cui_image_create(ui, img.w, img.h, img.rgba.data());
    }
    if (t) g_thumbCache[path] = t;
    return t;
}

// History thumbnail callback: the message's thumbnail file first,
// the main file when there is none.
cui_texture historyThumbnail(cui_ctx *ui, const telim::data::Message &m) {
    // Batch 8: stickers draw through the sticker cache (WEBP still, TGS
    // via rlottie, WEBM via FFmpeg; animated ones play).
    if (m.media.kind == "sticker" && m.media.fileId != 0) {
        telim::stickers::Sticker st;
        const telim::stickers::Sticker *known =
            telim::stickers::byFile(g_stickers.store, m.media.fileId);
        if (known) st = *known;
        st.fileId = m.media.fileId;
        st.emoji = m.media.stickerEmoji;
        if (m.media.isLocal) st.localPath = m.media.localPath;
        if (m.media.isAnimatedSticker) st.format = telim::stickers::Format::Tgs;
        else if (m.media.isVideoSticker) st.format = telim::stickers::Format::Webm;
        else if (!known) st.format = telim::stickers::Format::Webp;
        cui_texture t = telim::stickers::stickerTexture(ui, g_stickers, st, 192, g_mock, true);
        if (t || g_mock) return t;
    }
    std::string path;
    if (!m.media.thumbLocalPath.empty()) path = m.media.thumbLocalPath;
    else if (m.media.isLocal) path = m.media.localPath;
    return thumbnailTexture(ui, path);
}

void openViewerForMessage(const telim::data::Message &m) {
    std::vector<telim::ui::mediaviewer::ViewerItem> album;
    int index = 0;
    if (const telim::data::Chat *c = g_session.chat(m.chatId)) {
        for (const auto &msg : c->messages) {
            if (!msg.hasMedia()) continue;
            if (msg.id == m.id) index = (int)album.size();
            album.push_back(telim::ui::mediaviewer::fromMessage(msg));
        }
    }
    if (album.empty())
        album.push_back(telim::ui::mediaviewer::fromMessage(m));
    g_viewer.onForward = [](int64_t, int64_t messageId) {
        openShareBox(g_selectedChatId, messageId);
    };
    g_viewer.onDelete = [](int64_t, int64_t messageId) {
        openDeleteBox(g_selectedChatId, messageId);
    };
    g_viewer.onGoToMessage = [](int64_t chatId, int64_t) {
        int idx = findChatIndex(chatId);
        if (idx >= 0) selectChat(idx);
        telim::ui::mediaviewer::closeViewer(g_viewer);
    };
    g_viewer.onEdit = [](const telim::ui::mediaviewer::ViewerItem &item) {
        openEditorForPath(item.path);
    };
    if (!g_mock && m.media.fileId != 0) {
        // Live streaming: the fetch handler issues downloadFile for
        // the range; pumpStreamingDownloads() (below) reads the
        // landed bytes out of the TDLib cache file and delivers them
        // to the player. Mock mode opens local files directly.
        int32_t fid = m.media.fileId;
        g_viewer.fetchFn = [fid](int64_t offset, int64_t limit,
                                 int32_t priority) {
            g_api.files().downloadFile(fid, priority, offset, limit, false);
        };
    } else {
        g_viewer.fetchFn = nullptr;
    }
    telim::ui::mediaviewer::openViewer(
        g_viewer, telim::ui::mediaviewer::fromMessage(m), std::move(album),
        index);
}

void playVoiceMessage(const telim::data::Message &m) {
    if (!m.media.isLocal || m.media.localPath.empty()) {
        if (!g_mock && m.media.fileId != 0)
            g_api.files().downloadFile(m.media.fileId, 16, 0, 0, false);
        return;
    }
    if (m.isAudio()) {
        // Songs play through the player bar: the queue is this chat's
        // audio messages, starting at this one.
        std::vector<telim::ui::playerbar::TrackItem> queue;
        int start = 0;
        if (const telim::data::Chat *c = g_session.chat(m.chatId)) {
            for (const auto &msg : c->messages) {
                if (!msg.isAudio() || !msg.media.isLocal) continue;
                if (msg.id == m.id) start = (int)queue.size();
                telim::ui::playerbar::TrackItem t;
                t.title = msg.media.fileName.empty()
                              ? (msg.media.title.empty() ? "Audio"
                                                        : msg.media.title)
                              : msg.media.fileName;
                t.artist = msg.media.performer;
                t.path = msg.media.localPath;
                t.chatId = msg.chatId;
                t.messageId = msg.id;
                t.duration = msg.media.duration;
                t.fileId = msg.media.fileId;
                queue.push_back(t);
            }
        }
        if (queue.empty()) {
            telim::ui::playerbar::TrackItem t;
            t.title = m.media.fileName;
            t.artist = m.media.performer;
            t.path = m.media.localPath;
            t.chatId = m.chatId;
            t.messageId = m.id;
            t.duration = m.media.duration;
            queue.push_back(t);
        }
        telim::ui::playerbar::playQueue(g_playerBar, std::move(queue),
                                        start, g_audio);
    } else {
        telim::media::TrackInfo info;
        info.title = "Voice message";
        info.duration = m.media.duration;
        info.messageId = m.id;
        info.chatId = m.chatId;
        g_audio.playFile(telim::media::AudioSlot::Voice, m.media.localPath,
                         info, 0);
    }
}

void downloadMessageMedia(const telim::data::Message &m) {
    if (g_mock) return;  // mock files are already local
    if (m.media.fileId != 0)
        g_api.files().downloadFile(m.media.fileId, 16, 0, 0, false);
}

// Live range watcher: TDLib's downloadFile(offset, limit) writes the
// range into the cache file, but the JSON `file` object only reports
// the contiguous downloaded prefix (downloaded_prefix_size) — not
// which ranges landed. A range is delivered to the player once the
// prefix covers its end; ranges beyond the prefix stay in flight and
// the player shows its waiting spinner meanwhile. This is the
// documented limitation of range-priority loading over TDLib
// (streaming.h): out-of-order ranges wait for the prefix to catch up.
void pumpStreamingDownloads() {
    if (g_mock || !g_viewer.player || g_viewer.item.isLocal) return;
    const telim::data::Session::FileProgress *prog =
        g_session.fileProgress(g_viewer.item.fileId);
    if (!prog || prog->localPath.empty()) return;
    for (const auto &r : g_viewer.player->inFlightRanges()) {
        if (prog->downloadedPrefixSize < r.end) continue;
        std::ifstream in(prog->localPath, std::ios::binary);
        if (!in) continue;
        in.seekg(r.begin);
        std::vector<uint8_t> bytes((size_t)r.size());
        in.read(reinterpret_cast<char *>(bytes.data()),
                (std::streamsize)bytes.size());
        if (in.gcount() != (std::streamsize)bytes.size()) continue;
        g_viewer.player->deliverRange(r.begin, bytes.data(), bytes.size());
    }
}

// Live-stream segment pump (Stream tranche): drives the feeder once
// per frame while the live panel is open. Called from frame() next to
// the panel draw. The feeder tick sends requests; mock replies are
// queued during the tick and routed right after (see the
// g_liveMockResponses note at the globals); a resync restarts the
// player on a fresh temp file before the feeder continues.
void pumpLiveStream() {
    using telim::ui::livestream::FeederState;
    using telim::ui::livestream::SegmentFeeder;
    if (!g_liveStream.open) {
        if (g_liveFeederStarted ||
            g_liveFeeder.state() != FeederState::Idle) {
            g_liveFeeder.stop();
            g_livePlayer.close();
            g_liveMockSource.reset();
            g_liveMockResponses.clear();
            g_liveFeederStarted = false;
            g_liveMockViewers = false;
            g_liveEnded = false;
            g_liveEndMs = 0;
            if (!g_liveTempPath.empty()) {
                std::error_code ec;
                std::filesystem::remove(g_liveTempPath, ec);
                g_liveTempPath.clear();
            }
        }
        return;
    }
    if (!g_liveStream.isSegmentTransport()) return;
    // Start the feeder once per panel opening.
    if (!g_liveFeederStarted) {
        g_liveFeederStarted = true;
        g_liveFeeder.setDeliverFn(
            [](int64_t offset, const uint8_t *data, size_t size) {
                g_livePlayer.appendLiveBytes(offset, data, size);
            });
        if (g_liveStream.groupCallId > 0) {
            if (!g_liveTempPath.empty()) {
                std::error_code ec;
                std::filesystem::remove(g_liveTempPath, ec);
            }
            g_liveTempPath =
                std::filesystem::temp_directory_path().string() +
                "/telim-live-" +
                std::to_string(g_liveTempCounter++) + ".bin";
            if (!g_livePlayer.openLiveStream(g_liveTempPath)) {
                g_liveStream.statusLine = "Could not open the live player.";
                g_liveFeeder.stop();
                return;
            }
            // Autoplay: a live stream is expected to play on open.
            // The player only accepts play() once Ready, so the pump
            // re-asserts it below when the decoders have opened.
            g_liveStream.playing = true;
            g_liveFeeder.start(g_liveStream.groupCallId);
        } else {
            // No call id (e.g. the menu placeholder): the feeder
            // reports honestly and stays Idle.
            g_liveFeeder.start(0);
        }
    }
    // Wall-clock ms for the feeder (same domain the mock source was
    // begun in).
    int64_t nowMs =
        (int64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count();
    SegmentFeeder::SendFn send = [&](const Json &req) -> int64_t {
        if (g_liveMockSource) {
            int64_t extra = ++g_liveMockExtra;
            Json resp;
            std::string type = req.tdType();
            if (type == "getGroupCallStreams") {
                resp = g_liveMockSource->streamsResponse(nowMs);
            } else if (type == "getGroupCallStreamSegment") {
                const Json *to = req.find("time_offset");
                std::optional<Json> seg =
                    to ? g_liveMockSource->segmentResponse(to->asInt(),
                                                           nowMs)
                       : std::nullopt;
                if (seg) {
                    resp = *seg;
                } else {
                    // Not recorded yet / dropped: empty Data — the
                    // feeder treats it as a gap (retry, then resync).
                    resp = Json::makeObj();
                    resp.set("@type", Json::makeStr("data"));
                    resp.set("data", Json::makeStr(""));
                }
            } else {
                return 0;  // not a request the mock answers
            }
            resp.set("@extra", Json::makeInt(extra));
            g_liveMockResponses.push_back(std::move(resp));
            return extra;
        }
        if (!g_td.available()) return 0;
        return g_td.send(req);
    };
    g_liveFeeder.tick(nowMs, send);
    // Drain the mock replies queued during the tick.
    for (const Json &resp : g_liveMockResponses)
        g_liveFeeder.onResponse(resp);
    g_liveMockResponses.clear();
    // Resync: restart the player on a fresh temp file, then let the
    // feeder re-deliver the cached init and continue at the edge.
    // The user's play/pause choice survives the restart.
    if (g_liveFeeder.resyncRequested()) {
        bool wasPlaying = g_liveStream.playing;
        g_livePlayer.close();
        if (!g_liveTempPath.empty()) {
            std::error_code ec;
            std::filesystem::remove(g_liveTempPath, ec);
        }
        g_liveTempPath =
            std::filesystem::temp_directory_path().string() +
            "/telim-live-" + std::to_string(g_liveTempCounter++) + ".bin";
        if (g_livePlayer.openLiveStream(g_liveTempPath))
            g_liveStream.playing = wasPlaying;
        else
            g_liveStream.playing = false;
        g_liveFeeder.acknowledgeResync();
    }
    // The player only accepts play() once its decoders have opened
    // (Ready); re-assert autoplay / the user's Play choice here.
    if (g_livePlayer.player && g_liveStream.playing &&
        !g_livePlayer.player->playing() &&
        g_livePlayer.player->stage() ==
            telim::media::StreamStage::Ready)
        g_livePlayer.player->play();
    // Sync feeder state into the panel.
    g_liveStream.statusLine = g_liveFeeder.statusText();
    if (g_liveFeeder.viewerCount() >= 0)
        g_liveStream.setViewerCount(g_liveFeeder.viewerCount());
    if (g_liveMockViewers) {
        // Mock viewer counts drift a little so the label visibly
        // updates while the mock stream plays.
        int64_t slot = nowMs / 2000;
        g_liveStream.setViewerCount(128 + (int32_t)(slot % 7) - 3);
    }
    if (g_liveFeeder.streamEnded()) {
        g_liveStream.streamEnded = true;
        // Mark the temp file complete so the decoders can play the
        // buffered tail, then pause once the tail has had a chance
        // to decode (2 s grace) instead of freezing mid-stream.
        if (!g_liveEnded) {
            g_liveEnded = true;
            g_liveEndMs = nowMs;
            if (g_livePlayer.player) g_livePlayer.player->finishLiveStream();
        }
        if (nowMs - g_liveEndMs >= 2000) {
            if (g_livePlayer.player) g_livePlayer.player->pause();
            g_liveStream.playing = false;
        }
    }
}

// The own chat: stories posted from "Your story" go here (live: the
// user's private chat, whose id is the user id; mock: Saved Messages).
int64_t selfStoryChatId() {
    if (g_mock) return kMockSelfChat;
    return g_session.myUserId();
}

std::string selfStoryName() {
    if (const telim::data::Peer *p = g_session.peer(g_session.myUserId()))
        if (!p->name.empty()) return p->name;
    return "You";
}

std::vector<telim::ui::stories::StoryItem> buildStoryItems(int64_t chatId) {
    const telim::data::Chat *chat = g_session.chat(chatId);
    bool own = chatId == selfStoryChatId();
    std::string name = own ? std::string("Your story")
                           : (chat ? chat->title : std::string());
    std::vector<telim::data::Story> stories = g_session.storiesForChat(chatId);
    std::sort(stories.begin(), stories.end(),
              [](const telim::data::Story &a, const telim::data::Story &b) {
                  return a.date != b.date ? a.date < b.date : a.id < b.id;
              });
    std::vector<telim::ui::stories::StoryItem> items;
    for (const auto &s : stories) {
        telim::ui::stories::StoryItem it;
        it.id = s.id;
        it.chatId = chatId;
        it.posterName = name;
        it.mediaKind = s.mediaKind == "Video" ? "video" : "photo";
        it.path = s.localPath;
        it.caption = s.caption;
        it.width = s.width;
        it.height = s.height;
        it.duration = s.duration;
        it.isLocal = s.isLocal;
        it.isRead = s.isRead;
        it.expiresAt = s.expiresAt;
        it.fileId = s.fileId;
        it.size = s.size;
        it.canBeReplied = !own;
        it.postedToProfile = s.isPostedToChatPage;
        items.push_back(it);
    }
    return items;
}

void openStoriesForChat(int64_t chatId) {
    std::vector<telim::ui::stories::StoryItem> items = buildStoryItems(chatId);
    if (items.empty()) return;  // no active stories: no viewer, no toast spam
    if (!g_mock) {
        // Fetch the full story media for items that are header-only.
        for (const auto &it : items)
            if (!it.isLocal) g_api.requestStory(chatId, it.id);
    }
    // Start at the first unseen story (all seen: the first one).
    int start = 0;
    for (int i = 0; i < (int)items.size(); i++)
        if (!items[i].isRead) {
            start = i;
            break;
        }
    bool own = chatId == selfStoryChatId();
    telim::ui::stories::openStories(g_stories, std::move(items), own ? 0 : start);
    g_stories.own = own;
}

// Rebuild the stories viewer's items from the Session (after a
// StoryUpdated event: a getStory response landed, a story was read or
// deleted). Keeps the index; reloads the media only when the current
// item's media changed.
void refreshStoriesItems() {
    if (!g_stories.open || g_stories.stories.empty()) return;
    int64_t chatId = g_stories.stories[0].chatId;
    const telim::ui::stories::StoryItem cur = g_stories.stories[g_stories.index];
    std::vector<telim::ui::stories::StoryItem> items = buildStoryItems(chatId);
    if (items.empty()) {
        telim::ui::stories::closeStories(g_stories);
        return;
    }
    int index = 0;
    for (int i = 0; i < (int)items.size(); i++)
        if (items[i].id == cur.id) index = i;
    bool mediaChanged = items[index].id != cur.id ||
                        items[index].path != cur.path ||
                        items[index].isLocal != cur.isLocal;
    g_stories.stories = std::move(items);
    g_stories.index = index;
    if (mediaChanged) {
        g_stories.loaded = false;
        g_stories.error.clear();
    }
}

// Inspector shared-media entries for one (chat, tab). Live mode
// requests the tab once per (chat, tab) and reads
// Session::sharedMedia; mock mode filters the chat window.
void buildInspectorSharedMedia(cui_ctx *ui, int64_t chatId, int tab) {
    g_sharedEntries.clear();
    auto addEntry = [&](const telim::data::Message &m) {
        fluid::FluidInspectorData::SharedMediaEntry e;
        e.messageId = m.id;
        e.kind = m.media.kind;
        e.title = m.media.fileName.empty()
                      ? (m.media.caption.empty() ? m.media.kind
                                                 : m.media.caption)
                      : m.media.fileName;
        e.localPath = m.media.localPath;
        e.isLocal = m.media.isLocal;
        e.size = m.media.size;
        e.duration = m.media.duration;
        std::string thumbPath = !m.media.thumbLocalPath.empty()
                                    ? m.media.thumbLocalPath
                                    : (m.media.isLocal ? m.media.localPath
                                                       : std::string());
        if (m.isPhoto() || m.isVideo())
            e.thumb = thumbnailTexture(ui, thumbPath);
        g_sharedEntries.push_back(std::move(e));
    };
    if (g_mock) {
        const telim::data::Chat *chat = g_session.chat(chatId);
        if (!chat) return;
        for (const auto &m : chat->messages) {
            if (!m.hasMedia()) continue;
            bool match =
                (tab == 0 && (m.isPhoto() || m.isVideo())) ||
                (tab == 1 && m.media.kind == "document") ||
                (tab == 2 && false) ||  // links: no URL messages in mock
                (tab == 3 && m.isVoice());
            if (match) addEntry(m);
        }
        return;
    }
    if (g_sharedRequestedChat != chatId || g_sharedRequestedTab != tab) {
        g_sharedRequestedChat = chatId;
        g_sharedRequestedTab = tab;
        g_api.requestSharedMedia(chatId, tab, 50);
    }
    for (const auto &m : g_session.sharedMedia(chatId, tab)) addEntry(m);
}

// Build the inspector data for a chat (profiles tranche): profile
// details from PeerFull, inline members (capped at 5) from the
// Session member list, mute state from the chat, shared media for
// the active tab.
fluid::FluidInspectorData buildInspectorData(cui_ctx *ui,
                                             const telim::data::Chat &chat) {
    fluid::FluidInspectorData d;
    d.title = chat.title.c_str();
    d.kind = chat.kind.c_str();
    d.status = chat.status.c_str();
    d.avatarName = chat.title.c_str();
    d.hasChat = true;
    buildInspectorSharedMedia(ui, chat.id, g_fluid.inspectorTab);
    d.sharedMedia = &g_sharedEntries;
    d.sharedMediaLoading =
        !g_mock &&
        !g_session.sharedMediaLoaded(chat.id, g_fluid.inspectorTab);
    if (!g_mock)
        d.sharedMediaError =
            g_session.sharedMediaError(chat.id, g_fluid.inspectorTab);
    const telim::data::PeerFull *full = g_session.peerFull(chat.id);
    if (full) {
        d.details = full->bio.c_str();
        // Batch 13: business opening hours and location on the profile.
        static std::string bizDetails;
        if (full->hasBusinessInfo) {
            bizDetails = full->bio;
            if (!full->businessHoursJson.empty()) {
                telim::Json oh;
                if (telim::jsonParse(full->businessHoursJson, oh)) {
                    telim::premium::OpeningHours h = telim::premium::parseOpeningHours(&oh);
                    std::tm lt{};
                    std::time_t now = std::time(nullptr);
                    localtime_r(&now, &lt);
                    // The business's own time zone is not resolvable
                    // offline; the device's offset is used (see docs).
                    bool open = telim::premium::isOpenAt(
                        h, telim::premium::minuteOfWeek((int64_t)now, (int32_t)lt.tm_gmtoff));
                    if (!bizDetails.empty()) bizDetails += "\n\n";
                    bizDetails += open ? "Open now" : "Closed now";
                    if (!h.timeZone.empty()) bizDetails += " (" + h.timeZone + ")";
                    for (const auto &line : telim::premium::formatOpeningHours(h))
                        bizDetails += "\n" + line;
                }
            }
            if (!full->businessLocation.empty()) {
                if (!bizDetails.empty()) bizDetails += "\n\n";
                bizDetails += "\xF0\x9F\x93\x8D " + full->businessLocation;
            }
            d.details = bizDetails.c_str();
        }
        if (!full->usernames.empty())
            d.username = full->usernames.front().c_str();
        // Admin/creator: the mock marks group chats as manageable.
        d.canManage = telim::admin::canManage(chat);
    }
    d.isMuted = chat.mute == telim::data::Chat::Mute::Muted;
    // Inline members (info.md §2.2, kMembersInlineMax = 5), owner and
    // admins first (batch 4), each with its role badge.
    static std::vector<telim::data::Member> inlineMembers;
    inlineMembers = telim::profile::inlineMembers(
        telim::inspector::sortMembers(g_session.members(chat.id)));
    d.inlineMembers = &inlineMembers;
    d.memberTotalCount = (int)g_session.memberTotalCount(chat.id);
    for (const auto &m : inlineMembers)
        d.memberBadges.push_back(telim::inspector::roleBadge(m));
    // Batch 4: quick tiles and the dangerous-actions group.
    for (telim::inspector::Tile t : telim::inspector::quickTiles(chat))
        d.tiles.push_back((int)t);
    for (const auto &item : telim::inspector::dangerousActions(chat)) {
        d.dangerLabels.push_back(item.label);
        using D = telim::inspector::Danger;
        d.dangerIcons.push_back(item.kind == D::Leave    ? "logout"
                                : item.kind == D::Delete ? "delete"
                                : item.kind == D::Block  ? "user-block"
                                                         : "flag");
    }
    return d;
}

void executeChatMenuAction(cui_ctx *ui, int action, int64_t chatId);
void openReportChatBox(int64_t chatId);

// Batch 4: the inspector's new click reports (tiles, members, media
// View all, dangerous actions).
void handleInspectorBatch4(cui_ctx *ui, const fluid::FluidInspectorData &d,
                           const telim::data::Chat &chat) {
    using telim::inspector::Tile;
    switch (d.clickedTile) {
        case (int)Tile::Mute:
            if (chat.mute == telim::data::Chat::Mute::Muted) {
                executeChatMenuAction(ui, (int)telim::menu::MenuAction::kUnmuteAction,
                                      chat.id);
            } else {
                // Fluid: "Mute duration selector".
                executeChatMenuAction(ui, (int)telim::menu::MenuAction::kMuteCustom,
                                      chat.id);
            }
            break;
        case (int)Tile::Add:
            telim::inspector::openAdd(g_inspector, chat.id);
            break;
        case (int)Tile::Call:
            startCallFromChat(ui, chat.id, false);
            break;
        case (int)Tile::Search:
            // Batch 3's Ctrl+F bar, scoped to this chat.
            g_historyState.search.active = true;
            g_historyState.search.focusField = true;
            if (cui_popover_is_open(ui, "inspector-popover")) {
                cui_popover_close(ui, "inspector-popover");
                g_fluid.inspectorOpen = false;
            }
            break;
        default:
            break;
    }
    if (d.clickedViewAllMembers || d.clickedMemberUserId != 0)
        telim::inspector::openMembers(g_inspector, chat.id);
    if (d.clickedViewAllMedia) g_inspector.mediaOpen = true, g_inspector.chatId = chat.id;
    if (d.clickedDanger >= 0) {
        std::vector<telim::inspector::DangerItem> items =
            telim::inspector::dangerousActions(chat);
        if (d.clickedDanger < (int)items.size()) {
            using D = telim::inspector::Danger;
            switch (items[d.clickedDanger].kind) {
                case D::Leave:
                    executeChatMenuAction(ui, (int)telim::menu::MenuAction::kLeaveChat,
                                          chat.id);
                    break;
                case D::Delete:
                    executeChatMenuAction(ui, (int)telim::menu::MenuAction::kDeleteChat,
                                          chat.id);
                    break;
                case D::Block:
                    telim::inspector::openBlock(g_inspector, chat.id, chat.title);
                    break;
                case D::Report:
                    openReportChatBox(chat.id);
                    break;
            }
        }
    }
}

// Act on the inspector's click reports (profiles tranche).
void handleInspectorClicks(cui_ctx *ui, const fluid::FluidInspectorData &d,
                           const telim::data::Chat &chat) {
    handleInspectorBatch4(ui, d, chat);
    if (d.clickedSharedMediaId != 0)
        openSharedMediaMessage(chat.id, g_fluid.inspectorTab,
                               d.clickedSharedMediaId);
    if (d.clickedMute) {
        bool muted = chat.mute == telim::data::Chat::Mute::Muted;
        if (g_mock) {
            if (telim::data::Chat *sel = g_session.chat(chat.id))
                sel->mute = muted ? telim::data::Chat::Mute::Unmuted
                                  : telim::data::Chat::Mute::Muted;
        } else {
            g_api.setChatMute(chat.id, !muted);
        }
    }
    if (d.clickedCall) {
        startCallFromChat(ui, chat.id, false);
    }
    if (d.clickedManage) {
        // Batch 6: the manage sheet (edit info, permissions, admins,
        // links, requests, recent actions).
        if (cui_popover_is_open(ui, "inspector-popover")) {
            cui_popover_close(ui, "inspector-popover");
            g_fluid.inspectorOpen = false;
        }
        telim::admin::openManage(g_admin, chat, g_session, g_api, g_mock);
    }
    if (d.clickedMore) {
        // "More" opens the full profile as the Members pane's parent —
        // the full panes live in the info dialogs.
        telim::info::openPane(g_infoState, telim::info::Pane::Members,
                              chat.id);
    }
    if (d.clickedInfoPane != 0) {
        telim::info::Pane pane = telim::info::Pane::None;
        switch (d.clickedInfoPane) {
            case 1: pane = telim::info::Pane::Members; break;
            case 2: pane = telim::info::Pane::Stories; break;
            case 3: pane = telim::info::Pane::Gifts; break;
            case 4: pane = telim::info::Pane::Statistics; break;
            case 5: pane = telim::info::Pane::Requests; break;
            case 6: pane = telim::info::Pane::Downloads; break;
            default: break;
        }
        if (pane != telim::info::Pane::None)
            telim::info::openPane(g_infoState, pane, chat.id);
    }
}

// Open the viewer for a shared-media entry the inspector reported
// as clicked. Live mode looks the message up in
// Session::sharedMedia; mock mode looks it up in the chat window.
void openSharedMediaMessage(int64_t chatId, int tab, int64_t messageId) {
    if (!g_mock) {
        for (const auto &m : g_session.sharedMedia(chatId, tab)) {
            if (m.id == messageId) {
                openViewerForMessage(m);
                return;
            }
        }
        return;
    }
    if (const telim::data::Chat *c = g_session.chat(chatId)) {
        for (const auto &m : c->messages) {
            if (m.id == messageId) {
                openViewerForMessage(m);
                return;
            }
        }
    }
}

// Open the photo editor for a local image file.
void openEditorForPath(const std::string &path) {
    telim::media::MediaInfo info = telim::media::probeFile(path);
    telim::media::Image img;
    if (!telim::media::decodeImageFile(path, img)) return;
    telim::editor::Image eimg;
    eimg.w = img.w;
    eimg.h = img.h;
    eimg.rgba = std::move(img.rgba);
    if (info.kind == telim::media::MediaKind::Video &&
        info.durationSeconds > 0) {
        // Video editor (editor.md §2.5): first frame as the canvas
        // plus the video/audio timelines; trim is exported on Done
        // by handleEditorOverlay().
        std::error_code ec;
        int64_t bytes = (int64_t)std::filesystem::file_size(path, ec);
        std::vector<float> peaks;
        if (info.hasAudio) peaks = telim::media::waveformPeaks(path);
        g_editor = telim::editor::makeVideoEditorState(
            eimg, info.durationSeconds, peaks, ec ? 0 : bytes);
    } else {
        g_editor = telim::editor::makeEditorState(eimg);
    }
    g_editor->hasSaveButton = true;
    g_editorPath = path;
}

void restartClient() {
    g_td.stop();
    g_startAttempted = false;
    g_chatsRequested = false;
    g_api.resetChatLoading();
    g_wasReady = false;
    g_session.clear();
    g_selected = 0;
    g_selectedChatId = 0;
    g_code[0] = '\0';
    g_password[0] = '\0';
}

// ------------------------------------------------- multi-account (Completion B)
// Each account has its own TDLib data dir (main-session.md §5.1: one
// TDLib client per account; switching is Telim-side client/session
// management). Switching stops the current client, clears the Session,
// and starts a fresh client on the new account's dir; dialogs/history
// reload from the new session's updates.
void clearLiveState();  // defined below (login section)
void startClientForAccount(const telim::accounts::Account &acc) {
    g_td.stop();
    clearLiveState();  // drops session + selection + request flags
    g_selected = 0;
    g_selectedChatId = 0;
    g_code[0] = '\0';
    g_password[0] = '\0';
    g_startAttempted = true;
    g_td.start(g_creds, acc.dataDir);
}

bool switchAccount(const std::string &id) {
    const telim::accounts::Account *acc = g_accounts.account(id);
    if (!acc) return false;
    if (g_accounts.activeId() == id) return true;
    g_accounts.setActive(id);
    if (g_mock) {
        // Mock mode: no client to restart; reseed the mock chats under
        // the new account.
        clearLiveState();
        g_selected = 0;
        g_selectedChatId = 0;
        seedMockData();
        return true;
    }
    if (!g_creds.present) return true;  // no login yet; dir applies on start
    startClientForAccount(*acc);
    return true;
}

// ------------------------------------------------------- Fluid selection/drafts
void clearLiveState();  // defined below (login section); used by the titlebar

bool chatMatchesFilter(const telim::data::Chat &c, fluid::ChatFilter f) {
    using fluid::ChatFilter;
    switch (f) {
        case ChatFilter::All: return true;
        case ChatFilter::Unread: return c.unread > 0;
        case ChatFilter::Groups: return c.kind == "Group";
        case ChatFilter::Channels: return c.kind == "Channel";
        case ChatFilter::Personal: return c.kind == "Chat";
        case ChatFilter::Bots: return c.kind == "Bot";
        case ChatFilter::Saved: return c.kind == "Saved";
        case ChatFilter::Archive: return c.archived;  // model carries it now
    }
    return true;
}

int unreadForFilter(fluid::ChatFilter f) {
    int total = 0;
    for (const telim::data::Chat &c : g_session.chats())
        if (chatMatchesFilter(c, f)) total += c.unread;
    return total;
}

void selectChat(int index) {
    if (index < 0 || index >= (int)g_session.chats().size() || index == g_selected) return;
    g_shell.noteActivity();  // auto-lock idle timer
    // Drafts are parked/restored by the history module through the
    // Session (per-chat Local drafts); this function only moves the
    // selection.
    g_selected = index;
    g_selectedChatId = g_session.chats()[index].id;
    if (telim::data::Chat *sel = g_session.chat(g_selectedChatId)) {
        // Batch 2: remember where the unread messages start before the
        // chat is marked read, for the history's unread bar.
        g_historyState.openUnreadChatId = sel->id;
        g_historyState.openUnreadAfter = telim::history_list::firstUnreadId(*sel);
        sel->unread = 0;
    }
    if (!g_mock) onSelectChatLive(index);
}

void toggleInspector() {
    g_fluid.inspectorOpen = !g_fluid.inspectorOpen;
    g_fluid.save();
}

// Map the rail filter (g_fluid.filter) into the dialogs module state
// when it changes. Tabs All/Unread/Groups/Channels map to DialogsTab;
// Personal/Bots/Saved map to a kind filter; Archive lists archived
// chats as the main list. Tab clicks inside the module persist until
// the rail filter moves again.
void syncDialogsFilter() {
    using fluid::ChatFilter;
    if (g_dialogsFilterSynced && g_fluid.filter == g_lastSyncedFilter)
        return;
    g_dialogsFilterSynced = true;
    g_lastSyncedFilter = g_fluid.filter;
    g_dialogsState.showArchiveOnly = false;
    g_dialogsState.kindFilter.clear();
    switch (g_fluid.filter) {
        case ChatFilter::All:
            g_dialogsState.tab = telim::dialogs::DialogsTab::All;
            break;
        case ChatFilter::Unread:
            g_dialogsState.tab = telim::dialogs::DialogsTab::Unread;
            break;
        case ChatFilter::Groups:
            g_dialogsState.tab = telim::dialogs::DialogsTab::Groups;
            break;
        case ChatFilter::Channels:
            g_dialogsState.tab = telim::dialogs::DialogsTab::Channels;
            break;
        case ChatFilter::Personal:
            g_dialogsState.tab = telim::dialogs::DialogsTab::All;
            g_dialogsState.kindFilter = "Chat";
            break;
        case ChatFilter::Bots:
            g_dialogsState.tab = telim::dialogs::DialogsTab::All;
            g_dialogsState.kindFilter = "Bot";
            break;
        case ChatFilter::Saved:
            g_dialogsState.tab = telim::dialogs::DialogsTab::All;
            g_dialogsState.kindFilter = "Saved";
            break;
        case ChatFilter::Archive:
            g_dialogsState.tab = telim::dialogs::DialogsTab::All;
            g_dialogsState.showArchiveOnly = true;
            break;
    }
}

// Send text, live or mock. Live: ApiWrap::sendText inserts the local
// echo first (foundation contract). Mock: append a sent message to the
// Session locally only (the old composer path, kept for --mock).
// Fresh ids for mock-mode messages created locally (mock sends and
// mock forwards). TDLib ids are positive; 1000+ never collides with
// the seeded mock ids (1..6) or with 0 ("no message" —
// findMessageInWindow refuses it and the model ignores it).
void openExternalUrl(cui_ctx *ui, const std::string &url);  // batch 4, below

// Batch 10: requests from the translation / bots modules go straight
// to TDLib; mock mode sends nothing (the modules fill mock data).
telim::msgx::Sender batch10Sender() {
    return [](const telim::Json &r) -> int64_t {
        if (g_mock) return 0;
        return g_api.client().send(r);
    };
}

int64_t nextMockMsgId() {
    static int64_t next = 1000;
    return ++next;
}

void sendTextOrMock(int64_t chatId, const std::string &text,
                    int64_t replyToId,
                    const telim::SendOptions &extra = telim::SendOptions()) {
    if (text.empty() || chatId == 0) return;
    // Batch 3: composer markup (**bold**, __italic__, ...) becomes
    // formattedText entities; unformatted text keeps the plain path.
    telim::composer::FormattedText ft = telim::composer::parseMarkup(text);
    if (ft.text.empty()) return;
    if (!g_mock) {
        telim::SendOptions opts = extra;
        opts.replyToMessageId = replyToId;
        if (ft.entities.empty())
            g_api.sendText(chatId, text, opts);
        else
            g_api.sendFormattedText(chatId, ft.text,
                                    telim::composer::formattedTextJson(ft), opts);
        return;
    }
    // Mock mode cannot schedule or send silently: scheduling needs the
    // server, and silent is a server-side flag. Say so instead of
    // pretending the message was scheduled.
    if (extra.scheduleDate != 0 || extra.sendWhenOnline) {
        // Batch 5: mock scheduling lands in the chat's scheduled list
        // (the server's job live); it is never sent from mock mode.
        telim::data::Message m;
        m.id = nextMockMsgId();
        m.chatId = chatId;
        m.text = ft.text;
        m.mine = true;
        m.date = (int64_t)std::time(nullptr);
        m.scheduled = true;
        m.scheduleDate = extra.scheduleDate;
        m.sendWhenOnline = extra.sendWhenOnline;
        m.replyToId = replyToId;
        g_session.upsertScheduled(m);
        return;
    }
    telim::data::Message m;
    m.id = nextMockMsgId();
    m.text = ft.text;
    // Batch 4: the mock echo keeps the formatting, as the server's
    // messageText would.
    for (const telim::composer::Entity &e : ft.entities) {
        telim::data::TextEntity te;
        te.offset = e.offset;
        te.length = e.length;
        te.type = e.type;
        te.url = e.url;
        te.language = e.language;
        m.entities.push_back(te);
    }
    m.mine = true;
    m.date = (int64_t)std::time(nullptr);
    m.status = telim::data::Message::Status::Sent;
    m.replyToId = replyToId;
    g_session.addMessage(chatId, m);
}

// ---- batch 3: voice recording, send-as, disabled-bar actions, paste ----
telim::media::VoiceRecorder g_voice;
bool g_voiceSynthetic = false;   // mock: no microphone -> test tone
double g_voiceSynthFed = 0;      // seconds of tone fed so far
std::string g_debugComposer;     // TELIM_DEBUG_COMPOSER (mock)
std::string g_debugSearch;       // TELIM_DEBUG_SEARCH (mock)
int g_debugComposerFrames = 0;
std::set<int64_t> g_sendAsRequested;

std::string voiceNotePath() {
    const char *home = std::getenv("HOME");
    std::string dir = std::string(home ? home : "/tmp") + "/.cache/telim/voice";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir + "/voice-" + std::to_string((long long)std::time(nullptr)) +
           ".ogg";
}

// Mock-mode tone while "recording" without a microphone: a 220 Hz tone
// whose loudness swells, so the waveform has a shape.
void feedSyntheticVoice(double elapsed) {
    const int rate = telim::media::kVoiceSampleRate;
    if (elapsed <= g_voiceSynthFed) return;
    size_t from = (size_t)(g_voiceSynthFed * rate);
    size_t to = (size_t)(elapsed * rate);
    std::vector<int16_t> pcm(to - from);
    for (size_t i = 0; i < pcm.size(); i++) {
        double t = (double)(from + i) / rate;
        double env = 0.25 + 0.7 * std::fabs(std::sin(t * 2.3));
        pcm[i] = (int16_t)(12000 * env * std::sin(2 * M_PI * 220 * t));
    }
    g_voice.feedForTest(pcm);
    g_voiceSynthFed = elapsed;
}

// Per frame, before drawHistory: feed the recorder's clock and levels
// into the composer, and handle a capture failure honestly.
void pumpVoiceRecorder(cui_ctx *ui) {
    auto &st = g_historyState;
    if (st.rec.state == telim::composer::RecState::Idle) {
        st.recElapsed = 0;
        st.recLevels.clear();
        return;
    }
    double now = cui_time(ui);
    double elapsed = now - st.rec.startedAt;
    if (g_voice.failed() && !g_voiceSynthetic) {
        std::string err = g_voice.error();
        if (g_mock) {
            g_voiceSynthetic = true;
            g_voiceSynthFed = 0;
            g_voice.useTestFeed();
            std::string msg = err + " — mock mode records a test tone";
            cui_toast_ex(ui, msg.c_str(), nullptr);
        } else {
            g_voice.cancel();
            st.rec = telim::composer::RecordGesture{};
            cui_toast_ex(ui, err.c_str(), nullptr);
            return;
        }
    }
    if (g_voiceSynthetic) feedSyntheticVoice(elapsed);
    st.recElapsed = elapsed;
    st.recLevels = g_voice.levels();
}

void executeComposerActions(cui_ctx *ui, const telim::data::Chat &chat,
                            const telim::history::HistoryAction &action) {
    if (action.voiceStart) {
        g_voiceSynthetic = false;
        g_voiceSynthFed = 0;
        g_voice.start(cui_time(ui));
    }
    if (action.voiceCancel) {
        g_voice.cancel();
        g_voiceSynthetic = false;
        if (action.voiceCancelReason == "too short")
            cui_toast_ex(ui, "Hold the mic to record a voice message", nullptr);
        else if (action.voiceCancelReason == "not allowed here")
            cui_toast_ex(ui, "Voice messages are not allowed here", nullptr);
    }
    if (action.voiceSend) {
        telim::media::VoiceRecorder::Result r = g_voice.finish(voiceNotePath());
        g_voiceSynthetic = false;
        if (!r.ok) {
            cui_toast_ex(ui, r.error.c_str(), nullptr);
        } else if (!g_mock) {
            telim::SendOptions opts;
            opts.replyToMessageId = g_historyState.replyToId;
            g_api.sendVoiceNote(chat.id, r.path, r.durationSeconds,
                                telim::composer::packWaveform5(r.waveform), opts);
            g_historyState.replyToId = 0;
        } else {
            telim::data::Message m = mockMediaMsg(
                nextMockMsgId(), "voice", "messageVoiceNote", r.path, true,
                (int64_t)std::time(nullptr), "", 0, 0, r.durationSeconds, "",
                "audio/ogg");
            m.media.waveform = r.waveform;  // mock keeps raw 0..31 samples
            m.replyToId = g_historyState.replyToId;
            g_session.addMessage(chat.id, m);
            g_historyState.replyToId = 0;
        }
    }
    if (!action.pastedFiles.empty()) {
        // Pasted files open the send box (compressed / as file there).
        if (!g_sendFiles.open || g_sendFiles.chatId != chat.id) {
            g_sendFiles = telim::completion::SendFilesState{};
            g_sendFiles.open = true;
            g_sendFiles.chatId = chat.id;
            g_sendFiles.replyToId = g_historyState.replyToId;
        }
        bool allImages = true;
        for (const std::string &p : action.pastedFiles) {
            telim::completion::sendFilesAdd(g_sendFiles, p);
            allImages = allImages && telim::composer::looksLikeImagePath(p);
        }
        g_sendFiles.asDocuments = !allImages;
    }
    if (!action.barAction.empty()) {
        telim::data::Chat *c = g_session.chat(chat.id);
        if (action.barAction == "Join") {
            if (g_mock) {
                if (c) c->memberStatus = 1;
            } else {
                g_api.joinChat(chat.id);
            }
        } else {
            bool muted = chat.mute == telim::data::Chat::Mute::Muted;
            if (!g_mock) g_api.setChatMute(chat.id, muted ? 0 : -1);
            if (c)
                c->mute = muted ? telim::data::Chat::Mute::Unmuted
                                : telim::data::Chat::Mute::Muted;
        }
    }
    if (action.sendAsChosen) {
        if (!g_mock)
            g_api.setChatMessageSender(chat.id, action.sendAsChosenId,
                                       action.sendAsChosenIsChat);
        if (telim::data::Chat *c = g_session.chat(chat.id)) {
            c->sendAsId = action.sendAsChosenId;
            c->sendAsIsChat = action.sendAsChosenIsChat;
        }
    }
    // Send-as choices: asked once per group/channel in live mode.
    if (!g_mock && (chat.kind == "Group" || chat.kind == "Channel") &&
        g_sendAsRequested.insert(chat.id).second)
        g_api.getChatAvailableMessageSenders(chat.id);
}

// TELIM_DEBUG_COMPOSER / TELIM_DEBUG_SEARCH (mock only): put the
// composer or the in-chat search into one state for screenshots.
void applyComposerDebug(cui_ctx *ui, const telim::data::Chat &chat) {
    if (g_debugComposer.empty() && g_debugSearch.empty()) return;
    if (g_debugComposerFrames < 6) cui_request_redraw(ui);
    if (++g_debugComposerFrames != 4) return;
    auto &st = g_historyState;
    telim::data::Chat *c = g_session.chat(chat.id);
    const std::string &d = g_debugComposer;
    auto setDraft = [&](const char *t) {
        std::snprintf(st.draftBuf, sizeof st.draftBuf, "%s", t);
        st.focusComposer = true;
    };
    if (d == "text") {
        setDraft("Sounds great, see you on Friday!");
    } else if (d == "multiline") {
        setDraft("Packing list for Barcelona:\n- passport and tickets\n"
                 "- sunscreen\n- the good camera\n- comfortable shoes for "
                 "the old town walk on Saturday morning");
    } else if (d == "format") {
        setDraft("**Tickets** are __booked__ — ~~maybe~~ ++definitely++ "
                 "`gate B12`, ||surprise dinner|| and the "
                 "[itinerary](https://example.org/trip)");
    } else if (d == "recording" || d == "locked") {
        st.rec = telim::composer::RecordGesture{};
        st.rec.state = d == "locked" ? telim::composer::RecState::Locked
                                     : telim::composer::RecState::Recording;
        st.rec.startedAt = cui_time(ui) - 7.4;
        st.rec.startX = 10000;  // pointer far away: no move/cancel
        st.rec.startY = 10000;
        g_voiceSynthetic = true;
        g_voiceSynthFed = 0;
        feedSyntheticVoice(7.4);
        if (d == "recording") st.prevMouseDown = true;
    } else if (c && d == "slowmode") {
        c->slowModeDelay = 60;
        c->slowModeExpiresAt = (double)std::time(nullptr) + 42;
        c->memberStatus = 1;
        setDraft("One more photo from the beach");
    } else if (c && d == "norights") {
        c->canSendBasic = false;
        c->memberStatus = 1;
    } else if (c && d == "restricted") {
        c->memberStatus = 5;
        c->memberCanSendBasic = false;
        c->restrictedUntil = (int64_t)std::time(nullptr) + 3 * 3600;
    } else if (c && d == "join") {
        c->memberStatus = 4;
    } else if (c && d == "sendas") {
        cui_popover_open(ui, "composer-send-as");
    }
    if (!g_debugSearch.empty()) {
        st.search.active = true;
        std::snprintf(st.search.query, sizeof st.search.query, "%s",
                      g_debugSearch.c_str());
        st.search.results =
            telim::completion::searchInWindowFrom(chat, g_debugSearch, 0);
        st.search.selected = st.search.results.empty() ? -1 : 0;
        if (st.search.results.size() > 1) st.search.selected = 1;
    }
}

void openReportPhotoBox(int64_t chatId);  // defined below (boxes tail-A)
void openUnpinAllBox(int64_t chatId);

// Chat-list batch 1: the open destructive-action confirmation (clear
// history / delete chat / leave / delete for everyone), drawn by
// drawOverlayBoxes. Opened only through chat_actions::openConfirm, which
// re-checks the chat's rights.
telim::chat_actions::ConfirmState g_chatConfirm;
int64_t g_debugOpenRowMenuChat = 0;  // TELIM_DEBUG_CHATLIST=menu (mock)

// Keep the selection on a chat that is still listed: after a chat leaves
// every list (deleted, left), select the first visible chat instead.
void resyncSelectionAfterListChange() {
    const telim::data::Chat *sel = g_session.chat(g_selectedChatId);
    if (sel && !sel->removedFromLists) {
        int idx = findChatIndex(g_selectedChatId);
        if (idx >= 0) g_selected = idx;
        return;
    }
    std::vector<const telim::data::Chat *> vis =
        telim::dialogs::visibleChats(g_session, g_dialogsState);
    if (vis.empty()) return;
    int idx = findChatIndex(vis.front()->id);
    if (idx >= 0) selectChat(idx);
}

// Execute a chat_actions plan. Live: one ApiWrap request per step; the
// Session follows TDLib's update echoes (updateChatPosition,
// updateChatIsMarkedAsUnread, updateChatReadInbox,
// updateChatNotificationSettings). Read state and mute are also applied
// locally right away so the row reacts on this frame, as before. Mock:
// the whole plan is applied to the Session (there is no server).
void executeChatPlan(const telim::chat_actions::Plan &plan) {
    using telim::chat_actions::StepKind;
    const int64_t now = (int64_t)std::time(nullptr);
    if (g_mock) {
        telim::chat_actions::applyPlan(g_session, plan, now);
        resyncSelectionAfterListChange();
        return;
    }
    telim::chat_actions::Plan local;
    for (const telim::chat_actions::Step &st : plan) {
        switch (st.kind) {
            case StepKind::AddToArchive: g_api.setChatArchived(st.chatId, true); break;
            case StepKind::AddToMain: g_api.setChatArchived(st.chatId, false); break;
            case StepKind::SetMarkedUnread:
                g_api.toggleChatIsMarkedAsUnread(st.chatId, st.flag);
                local.push_back(st);
                break;
            case StepKind::ViewMessages:
                g_api.viewMessages(st.chatId, {st.value}, true);
                local.push_back(st);
                break;
            case StepKind::ReadAllMentions:
                g_api.readAllChatMentions(st.chatId);
                local.push_back(st);
                break;
            case StepKind::ReadAllReactions:
                g_api.readAllChatReactions(st.chatId);
                local.push_back(st);
                break;
            case StepKind::ReadAllPollVotes:
                g_api.readAllChatPollVotes(st.chatId);
                local.push_back(st);
                break;
            case StepKind::DeleteHistory:
                g_api.deleteChatHistory(st.chatId, st.flag, st.flag2);
                break;
            case StepKind::DeleteChat: g_api.deleteChat(st.chatId); break;
            case StepKind::LeaveChat: g_api.leaveChat(st.chatId); break;
            case StepKind::TogglePinned:
                g_api.toggleChatIsPinned(st.chatId, st.flag, st.flag2);
                break;
            case StepKind::SetPinnedChats:
                g_api.setPinnedChats(st.ids, st.flag2);
                break;
            case StepKind::SetMute:
                g_api.setChatMute(st.chatId, st.value);
                local.push_back(st);
                break;
        }
    }
    telim::chat_actions::applyPlan(g_session, local, now);
}

// Execute one chat context-menu action (menu::MenuAction), returned by
// the dialogs module: destructive rows open the Fluid confirmation, the
// mute row opens the duration picker, everything else runs its plan.
// Batch 13: open the boosts dialog for a channel or group.
void openBoostsFor(const telim::data::Chat &chat) {
    std::string username;
    if (const telim::data::Peer *p = g_session.peer(chat.id)) username = p->username;
    telim::premium::openBoosts(g_premium, chat.id, chat.title, chat.kind == "Channel",
                               username, telim::admin::canManage(chat), g_mock,
                               batch10Sender());
}

// Batch 13: message actions on invoices, paid media, giveaways, gift
// codes and paid reactions. The raw content is kept on the message.
void executePremiumMessageAction(cui_ctx *ui, telim::menu::MenuAction act,
                                 int64_t chatId, int64_t messageId) {
    using telim::menu::MenuAction;
    const telim::data::Chat *c = g_session.chat(chatId);
    const telim::data::Message *m =
        c ? telim::history::findMessageInWindow(*c, messageId) : nullptr;
    if (!c || !m) return;
    telim::Json content;
    if (!m->commerceJson.empty()) telim::jsonParse(m->commerceJson, content);
    auto send = batch10Sender();
    switch (act) {
        case MenuAction::kPayInvoice:
        case MenuAction::kViewReceipt: {
            telim::premium::InvoiceMessage inv = telim::premium::parseInvoiceMessage(content);
            telim::premium::openInvoice(g_premium, chatId, messageId, inv, g_mock);
            break;
        }
        case MenuAction::kUnlockPaidMedia:
            telim::premium::openPaidMedia(g_premium, chatId, messageId,
                                          telim::premium::parsePaidMedia(content), g_mock);
            break;
        case MenuAction::kGiveawayInfo: {
            std::string prize;
            int32_t winners = 0;
            if (const telim::Json *w = content.find("winner_count")) winners = (int32_t)w->asInt();
            if (const telim::Json *pr = content.find("prize"); pr && pr->isObject()) {
                if (pr->tdType() == "giveawayPrizeStars")
                    prize = telim::premium::formatStars(pr->find("star_count") ? pr->find("star_count")->asInt() : 0);
                else
                    prize = telim::premium::monthsLabel(pr->find("month_count") ? (int32_t)pr->find("month_count")->asInt() : 0) +
                            " of Telegram Premium";
            }
            telim::premium::openGiveaway(g_premium, chatId, messageId, c->title, prize, winners,
                                         g_mock, send);
            break;
        }
        case MenuAction::kUseGiftCode: {
            const telim::Json *code = content.find("code");
            telim::premium::openGiftCode(g_premium, code ? code->asString() : "", g_mock, send);
            break;
        }
        case MenuAction::kSendStars: {
            telim::Json reactions;
            if (!m->reactionsJson.empty()) telim::jsonParse(m->reactionsJson, reactions);
            telim::premium::openPaidReaction(
                g_premium, chatId, messageId, c->title,
                telim::premium::parsePaidReactors(&reactions), g_mock, send);
            break;
        }
        default:
            break;
    }
    (void)ui;
}

// Batch 13: draw the dialogs and carry out what they hand back.
void drawPremiumHost(cui_ctx *ui) {
    using namespace telim;
    if (g_session.myUserId() != 0) g_premium.myUserId = g_session.myUserId();
    if (g_session.isPremium()) g_premium.isPremium = true;
    if (const telim::data::Chat *cur = g_session.chat(g_selectedChatId);
        cur && cur->kind == "Chat" && !g_premium.open) {
        g_premium.giftUserId = cur->id;
        g_premium.giftUserName = cur->title;
    }
    for (const auto &c : g_session.chats())
        if (!g_premium.names.count(c.id)) g_premium.names[c.id] = c.title;
    if (premium::Screen req = premium::takeRequestedScreen(); req != premium::Screen::None) {
        if (g_mock && !g_premium.mock) premium::seedMock(g_premium);
        premium::openScreen(g_premium, req, g_mock, batch10Sender());
    }
    premium::draw(ui, g_premium, batch10Sender(), g_mock);
    if (!g_premium.toast.empty()) {
        if (g_premium.toast.rfind("copy:", 0) == 0) {
            std::string v = g_premium.toast.substr(5);
            cui_set_clipboard_text(ui, v.c_str());
            cui_toast_ex(ui, "Link copied", nullptr);
        } else {
            cui_toast_ex(ui, g_premium.toast.c_str(), nullptr);
        }
        g_premium.toast.clear();
    }
    if (!g_premium.handOffUrl.empty()) {
        std::string url = g_premium.handOffUrl;
        g_premium.handOffUrl.clear();
        if (premium::isHandOffUrl(url)) openExternalUrl(ui, url);
    }
    if (g_premium.payMessageId != 0) {
        int64_t chat = g_premium.payChatId, msg = g_premium.payMessageId;
        g_premium.payChatId = g_premium.payMessageId = 0;
        if (g_mock) {
            if (g_premium.screen == premium::Screen::PaidMedia)
                payments::seedMockStarsPayment(g_paymentState);
            else
                payments::seedMockPayment(g_paymentState);
        } else {
            payments::openPayment(g_paymentState, payments::buildInputInvoiceMessage(chat, msg));
        }
    }
    if (g_premium.receiptMessageId != 0) {
        int64_t chat = g_premium.receiptChatId, msg = g_premium.receiptMessageId;
        g_premium.receiptChatId = g_premium.receiptMessageId = 0;
        if (g_mock) payments::seedMockPayment(g_paymentState);
        payments::openPaymentReceipt(g_paymentState, chat, msg);
    }
}

void executeChatMenuAction(cui_ctx *ui, int action, int64_t chatId) {
    using telim::menu::MenuAction;
    telim::data::Chat *chat = g_session.chat(chatId);
    if (!chat) return;
    if (static_cast<MenuAction>(action) == MenuAction::kBoosts) {
        openBoostsFor(*chat);
        return;
    }
    auto act = static_cast<MenuAction>(action);
    telim::chat_actions::ConfirmKind ck =
        telim::chat_actions::confirmKindFor(act);
    if (ck != telim::chat_actions::ConfirmKind::None) {
        g_chatConfirm = telim::chat_actions::openConfirm(*chat, ck);
        if (!g_chatConfirm.open)
            cui_toast_ex(ui, "This action is not available for this chat",
                         nullptr);
        return;
    }
    switch (act) {
        case MenuAction::kMute:
        case MenuAction::kMuteForever:
        case MenuAction::kMute1Hour:
        case MenuAction::kMute8Hours:
        case MenuAction::kMute2Days: {
            // Preset rows (kept for callers that still emit them).
            int64_t seconds = telim::menu::muteActionSeconds(act);
            executeChatPlan(telim::chat_actions::planMute(chatId, seconds));
            std::string label =
                "Chat muted for " +
                telim::completion::muteDurationLabel(seconds);
            cui_toast_ex(ui, label.c_str(), nullptr);
            return;
        }
        case MenuAction::kMuteCustom:
            // "Mute…" — the duration picker (1h / 8h / 2d / 1w /
            // forever / custom). The choice is executed in
            // drawOverlayBoxes.
            g_mutePicker = telim::completion::MutePickerState{};
            g_mutePicker.open = true;
            g_mutePicker.chatId = chatId;
            return;
        case MenuAction::kReportPhoto:  // boxes tail-A
            openReportPhotoBox(chatId);
            return;
        case MenuAction::kCloseSecretChat:
            // Secret chat close: confirm first (the chat and its
            // messages are gone on this device). The confirm box is
            // drawn by drawOverlayBoxes; the close itself happens
            // there, after the user confirms.
            if (chat->isSecret()) {
                g_closeSecretChatId = chatId;
                g_closeSecretConfirmOpen = true;
            }
            return;
        default:
            break;
    }
    telim::chat_actions::Plan plan =
        telim::chat_actions::planMenuAction(g_session, chatId, act);
    if (plan.empty()) return;
    std::string toast = telim::chat_actions::toastFor(act, *chat);
    executeChatPlan(plan);
    if (!toast.empty()) cui_toast_ex(ui, toast.c_str(), nullptr);
}

// Completion tranche helpers: open the share box (forward), the
// delete box (revoke choice), and the reaction picker for one message.
void openShareBox(int64_t fromChatId, int64_t messageId) {
    g_shareBox = telim::completion::ShareState{};
    g_shareBox.open = true;
    g_shareBox.fromChatId = fromChatId;
    g_shareBox.messageId = messageId;
}

void openDeleteBox(int64_t chatId, int64_t messageId) {
    g_deleteBox = telim::completion::DeleteMessageState{};
    g_deleteBox.open = true;
    g_deleteBox.chatId = chatId;
    g_deleteBox.messageId = messageId;
    bool mine = false;
    if (const telim::data::Chat *c = g_session.chat(chatId)) {
        if (const telim::data::Message *m =
                telim::history::findMessageInWindow(*c, messageId))
            mine = m->mine;
    }
    g_deleteBox.mine = mine;
    // Delete-for-everyone is offered for the user's own messages; for
    // others' messages the model carries no admin rights, so the
    // checkbox is hidden and the delete is for-self only.
    g_deleteBox.revoke = mine;
    g_deleteBox.revokeOffered = mine;
}

// Boxes-A: open the report box for one message. Live: the first
// reportChat is issued by drawOverlayBoxes (requestSent == false).
// Mock: there is no server, so the box is seeded with mock reason
// options (labelled by the mock flow) and the submits below advance
// it through canned steps instead of calling TDLib.
void openReportBox(int64_t chatId, int64_t messageId) {
    g_reportBox = telim::completion::ReportBoxState{};
    g_reportBox.open = true;
    g_reportBox.chatId = chatId;
    g_reportBox.messageIds = {messageId};
    if (g_mock) {
        g_reportBox.title = "Why are you reporting this? (MOCK)";
        g_reportBox.options = {
            {"mock-spam", "Spam"},
            {"mock-violence", "Violence"},
            {"mock-other", "Other"},
        };
        g_reportBox.requestSent = true;
    }
}

// Batch 4: report the whole chat from the inspector (reportChat with
// no message ids). Same box and mock flow as a message report.
void openReportChatBox(int64_t chatId) {
    openReportBox(chatId, 0);
    g_reportBox.messageIds.clear();
}

// Boxes-A (mock only): advance the report box one canned step, in
// place of a server ReportChatResult. Options -> Text (details
// required) -> Done; Messages -> Done.
void mockAdvanceReport() {
    using telim::completion::ReportStep;
    if (g_reportBox.step == ReportStep::Options) {
        g_reportBox.step = ReportStep::Text;
        g_reportBox.textOptional = false;
        g_reportBox.details[0] = '\0';
        g_reportBox.detailsError = false;
    } else if (g_reportBox.step == ReportStep::Text ||
               g_reportBox.step == ReportStep::Messages) {
        g_reportBox.step = ReportStep::Done;
    }
}

// Boxes-A: open the unpin confirm box for one message.
void openUnpinBox(int64_t chatId, int64_t messageId) {
    g_unpinBox = telim::completion::UnpinMessageState{};
    g_unpinBox.open = true;
    g_unpinBox.chatId = chatId;
    g_unpinBox.messageId = messageId;
}

// Boxes tail-A: open the report-photo box for a chat. The full-photo
// file id comes from PeerFull (fullInfo.photo); if full info has not
// landed yet the box waits (WaitingPhoto) while we request it —
// drawOverlayBoxes fills fileId in when it arrives. Mock: labelled,
// seeded file id, submits advance locally (never TDLib).
void openReportPhotoBox(int64_t chatId) {
    g_reportPhotoBox = telim::completion::ReportPhotoState{};
    g_reportPhotoBox.open = true;
    g_reportPhotoBox.chatId = chatId;
    g_reportPhotoBox.mock = g_mock;
    if (const telim::data::PeerFull *full = g_session.peerFull(chatId))
        g_reportPhotoBox.fileId = full->photoFileId;
    if (g_mock && g_reportPhotoBox.fileId == 0)
        g_reportPhotoBox.fileId = 4242;  // mock photo, labelled in-box
    if (g_reportPhotoBox.fileId != 0) {
        g_reportPhotoBox.step = telim::completion::ReportPhotoStep::Reason;
    } else {
        g_reportPhotoBox.step =
            telim::completion::ReportPhotoStep::WaitingPhoto;
        if (!g_mock) g_api.requestFullInfo(chatId);
    }
}

// Boxes tail-A: open the unpin-all confirm box for a chat.
void openUnpinAllBox(int64_t chatId) {
    g_unpinAllBox = telim::completion::UnpinAllState{};
    g_unpinAllBox.open = true;
    g_unpinAllBox.chatId = chatId;
    g_unpinAllBox.mock = g_mock;
}

// Batch 2: execute the history-core parts of a HistoryAction — history
// pages (live: getChatHistory; mock: the mock archive), multi-select
// forward / delete, reaction-chip toggles, typing actions, cloud
// drafts, and the getMessageLink answer.
void executeHistoryCoreActions(cui_ctx *ui, int64_t chatId,
                               const telim::history::HistoryAction &action) {
    using Dir = telim::data::Session::HistoryDir;
    if (action.pageDirection >= 0) {
        int d = action.pageDirection;
        Dir dir = d == 0 ? Dir::Older : d == 1 ? Dir::Newer
                         : d == 2 ? Dir::Around : Dir::Latest;
        if (!g_mock) {
            g_api.requestHistoryPage(chatId, action.page.fromMessageId,
                                     action.page.offset, action.page.limit, d);
        } else if (g_mockArchive.count(chatId)) {
            mockArchiveSync(chatId);
            g_session.mergeHistoryMessages(
                chatId,
                mockHistoryPage(chatId, action.page.fromMessageId,
                                action.page.offset, action.page.limit),
                dir);
        } else if (telim::data::Chat *c = g_session.chat(chatId)) {
            // A mock chat without an archive holds its whole history.
            if (dir == Dir::Older) c->historyAtStart = true;
            if (dir == Dir::Newer || dir == Dir::Latest) c->historyAtEnd = true;
            c->historyPageSerial++;
        }
    }
    if (!action.bulkForwardIds.empty()) {
        g_shareBox = telim::completion::ShareState{};
        g_shareBox.open = true;
        g_shareBox.fromChatId = chatId;
        g_shareBox.messageId = action.bulkForwardIds.front();
        g_shareBox.messageIds = action.bulkForwardIds;
    }
    if (!action.bulkDeleteIds.empty()) {
        g_deleteBox = telim::completion::DeleteMessageState{};
        g_deleteBox.open = true;
        g_deleteBox.chatId = chatId;
        g_deleteBox.messageId = action.bulkDeleteIds.front();
        g_deleteBox.messageIds = action.bulkDeleteIds;
        bool allMine = true;
        if (const telim::data::Chat *c = g_session.chat(chatId))
            for (int64_t id : action.bulkDeleteIds)
                if (const telim::data::Message *m =
                        telim::history::findMessageInWindow(*c, id))
                    allMine = allMine && m->mine;
        g_deleteBox.mine = allMine;
        g_deleteBox.revokeOffered = action.bulkDeleteRevokeAllowed;
        g_deleteBox.revoke = false;  // explicit opt-in for everyone
    }
    if (action.reactionMessageId != 0 && !action.reactionEmoji.empty()) {
        bool mineNow = false;
        if (const telim::data::Chat *c = g_session.chat(chatId))
            if (const telim::data::Message *m =
                    telim::history::findMessageInWindow(*c,
                                                        action.reactionMessageId))
                for (const auto &r : m->reactions)
                    if (r.emoji == action.reactionEmoji) mineNow = r.mine;
        if (!g_mock) {
            telim::Json reaction =
                telim::completion::reactionTypeJson(action.reactionEmoji);
            if (mineNow)
                g_api.reactions().removeMessageReaction(
                    chatId, action.reactionMessageId, reaction);
            else
                g_api.reactions().addMessageReaction(
                    chatId, action.reactionMessageId, reaction, false, true);
        }
        g_session.applyLocalReaction(chatId, action.reactionMessageId,
                                     action.reactionEmoji, !mineNow);
    }
    if (!action.openUrl.empty()) openExternalUrl(ui, action.openUrl);
    if (!action.chatAction.empty() && action.chatActionChatId != 0 && !g_mock)
        g_api.sendChatAction(action.chatActionChatId, action.chatAction);
    if (action.cloudDraft.save) {
        if (!g_mock) {
            g_api.setChatDraftMessage(action.cloudDraft.chatId,
                                      action.cloudDraft.text,
                                      action.cloudDraft.replyToId);
        } else {
            // Mock: mirror what the server's updateChatDraftMessage
            // would do, so the chat row shows the draft.
            if (action.cloudDraft.text.empty()) {
                g_session.clearCloudDraft(action.cloudDraft.chatId);
            } else {
                telim::Json dm = telim::Json::makeObj();
                dm.set("@type", telim::Json::makeStr("draftMessage"));
                telim::Json content = telim::Json::makeObj();
                content.set("@type",
                            telim::Json::makeStr("draftMessageContentText"));
                telim::Json ft = telim::Json::makeObj();
                ft.set("@type", telim::Json::makeStr("formattedText"));
                ft.set("text", telim::Json::makeStr(action.cloudDraft.text));
                content.set("text", ft);
                dm.set("content", content);
                dm.set("date", telim::Json::makeInt((int64_t)std::time(nullptr)));
                g_session.applyCloudDraft(action.cloudDraft.chatId, dm);
            }
        }
    }
    telim::ApiWrap::MessageLinkResult link = g_api.takeMessageLink();
    if (link.ready) {
        if (link.ok && !link.link.empty()) {
            cui_set_clipboard_text(ui, link.link.c_str());
            cui_toast_ex(ui, "Message link copied", nullptr);
        } else {
            std::string t = "Couldn't get the link";
            if (!link.link.empty()) t += ": " + link.link;
            cui_toast_ex(ui, t.c_str(), nullptr);
        }
    }
}

// Execute one message context-menu action (menu::MenuAction), returned
// by the history module. Forward opens the share box; Edit arms the
// composer's edit mode; Delete opens the delete box (drawn by
// drawOverlayBoxes); React opens the reaction picker; Pin opens the
// pin-message confirm box.
// Batch 5: vote / retract (empty) on a poll, live or mock.
void pollVote(cui_ctx *ui, int64_t chatId, int64_t messageId,
              const std::vector<int> &options) {
    if (g_mock) {
        bool inThread = g_sections.thread.open;
        bool done = g_session.applyLocalPollVote(chatId, messageId, options,
                                                 g_session.myUserId());
        if (!done && inThread) {
            // A poll inside the open thread (not in the Session window).
            for (auto &m : g_sections.thread.messages)
                if (m.id == messageId && m.poll.valid) {
                    for (auto &o : m.poll.options) {
                        if (o.chosen) { o.voterCount--; m.poll.totalVoters--; }
                        o.chosen = false;
                    }
                    for (int i : options) { m.poll.options[i].chosen = true; m.poll.options[i].voterCount++; }
                    if (!options.empty()) m.poll.totalVoters++;
                    for (auto &o : m.poll.options)
                        o.percent = m.poll.totalVoters > 0 ? o.voterCount * 100 / m.poll.totalVoters : 0;
                }
        }
        if (options.empty()) cui_toast_ex(ui, "Vote retracted", nullptr);
        return;
    }
    g_api.client().send(telim::polls::setPollAnswerRequest(chatId, messageId, options));
    // Optimistic: mark the options as being chosen until updatePoll.
    if (telim::data::Message *m = g_session.findWindowMessage(chatId, messageId))
        for (int i = 0; i < (int)m->poll.options.size(); i++)
            m->poll.options[i].beingChosen =
                std::find(options.begin(), options.end(), i) != options.end();
}

// Batch 5: the poll / checklist / thread / pinned actions a message
// list returned (main chat or the thread view).
void executeBatch5Actions(cui_ctx *ui, int64_t chatId,
                          const telim::history::HistoryAction &action) {
    if (action.pollVoteMessageId != 0)
        pollVote(ui, chatId, action.pollVoteMessageId, action.pollVoteOptions);
    if (action.pollVotersMessageId != 0)
        telim::polls::openVoters(g_pollVoters, chatId, action.pollVotersMessageId);
    if (action.pollStopMessageId != 0) {
        g_stopPollChatId = chatId;
        g_stopPollId = action.pollStopMessageId;
    }
    if (action.checklistMessageId != 0) {
        if (g_mock) {
            g_session.applyLocalChecklistToggle(
                chatId, action.checklistMessageId, action.checklistTaskId,
                action.checklistDone, g_session.myUserId(),
                (int32_t)std::time(nullptr));
        } else {
            std::vector<int32_t> on, off;
            (action.checklistDone ? on : off).push_back(action.checklistTaskId);
            g_api.client().send(telim::polls::markTasksRequest(
                chatId, action.checklistMessageId, on, off));
        }
    }
    if (action.openThreadMessageId != 0)
        telim::sections::openThread(g_sections, chatId, action.openThreadMessageId,
                                    g_session, g_api, g_mock);
    if (action.openPinnedList) {
        telim::sections::openPinned(g_sections, chatId, g_session, g_api, g_mock);
        if (g_mock) {
            // Pins outside the window (the mock archive) join the list.
            auto it = g_mockArchive.find(chatId);
            if (it != g_mockArchive.end())
                for (auto r = it->second.rbegin(); r != it->second.rend(); ++r) {
                    bool listed = std::find(g_historyState.pinnedIds.begin(),
                                            g_historyState.pinnedIds.end(), r->id) !=
                                  g_historyState.pinnedIds.end();
                    bool have = false;
                    for (const auto &p : g_sections.pinned) have = have || p.id == r->id;
                    if (listed && !have) g_sections.pinned.push_back(*r);
                }
            std::sort(g_sections.pinned.begin(), g_sections.pinned.end(),
                      [](const telim::data::Message &a, const telim::data::Message &b) {
                          return a.id > b.id;
                      });
        }
    }
    if (action.unpinBarMessageId != 0) openUnpinBox(chatId, action.unpinBarMessageId);
}

void executeMessageMenuAction(cui_ctx *ui, int action, int64_t chatId,
                              int64_t messageId) {
    using telim::menu::MenuAction;
    auto act = static_cast<MenuAction>(action);
    switch (act) {
        case MenuAction::kReply:
            g_historyState.replyToId = messageId;
            break;
        case MenuAction::kForward:
            openShareBox(chatId, messageId);
            break;
        case MenuAction::kCopy: {
            const telim::data::Message *m = nullptr;
            if (const telim::data::Chat *c = g_session.chat(chatId))
                m = telim::history::findMessageInWindow(*c, messageId);
            if (m && !m->text.empty()) {
                cui_set_clipboard_text(ui, m->text.c_str());
                cui_toast_ex(ui, "Copied", nullptr);
            }
            break;
        }
        case MenuAction::kEdit: {
            const telim::data::Message *m = nullptr;
            if (const telim::data::Chat *c = g_session.chat(chatId))
                m = telim::history::findMessageInWindow(*c, messageId);
            if (!m) break;
            // Stash the composer's current draft before loading the
            // message text (profiles tranche polish: cancel restores
            // the pre-edit draft, not the edited text).
            telim::history::beginEditDraft(
                g_historyState, chatId, messageId,
                m->hasMedia() ? m->media.caption : m->text);
            break;
        }
        case MenuAction::kCopyLink: {
            // getMessageLink (supergroups / channels). Live: the answer
            // lands via ApiWrap::takeMessageLink (polled each frame).
            // Mock: there is no server to mint a link — say so.
            if (!g_mock) {
                g_api.trackMessageLink(g_api.getMessageLink(chatId, messageId));
            } else {
                cui_toast_ex(ui, "Message links need a live connection",
                             nullptr);
            }
            break;
        }
        case MenuAction::kSelect:
            // Selection is entered by the history view itself.
            break;
        case MenuAction::kDelete:
            openDeleteBox(chatId, messageId);
            break;
        case MenuAction::kReact: {
            // Open the quick-reaction picker for this message. The
            // picker's choice is executed in drawOverlayBoxes (live:
            // add/removeMessageReaction + optimistic local update;
            // mock: local update only).
            g_reactPicker = telim::completion::ReactionPickerState{};
            g_reactPicker.open = true;
            g_reactPicker.chatId = chatId;
            g_reactPicker.messageId = messageId;
            if (const telim::data::Chat *c = g_session.chat(chatId)) {
                if (const telim::data::Message *m =
                        telim::history::findMessageInWindow(*c, messageId)) {
                    for (const telim::data::Message::Reaction &r :
                         m->reactions)
                        if (r.mine) g_reactPicker.mineEmoji.push_back(r.emoji);
                }
            }
            break;
        }
        case MenuAction::kPinMessage:
            g_pinBox = telim::completion::PinMessageState{};
            g_pinBox.open = true;
            g_pinBox.chatId = chatId;
            g_pinBox.messageId = messageId;
            break;
        case MenuAction::kUnpinMessage:  // boxes-A
            openUnpinBox(chatId, messageId);
            break;
        // Batch 5: threads and polls from the message menu.
        case MenuAction::kViewReplies:
            telim::sections::openThread(g_sections, chatId, messageId, g_session,
                                        g_api, g_mock);
            break;
        case MenuAction::kRetractVote:
            pollVote(ui, chatId, messageId, {});
            break;
        case MenuAction::kPollResults:
            telim::polls::openVoters(g_pollVoters, chatId, messageId);
            break;
        case MenuAction::kPayInvoice:
        case MenuAction::kViewReceipt:
        case MenuAction::kUnlockPaidMedia:
        case MenuAction::kGiveawayInfo:
        case MenuAction::kUseGiftCode:
        case MenuAction::kSendStars:
            executePremiumMessageAction(ui, act, chatId, messageId);
            break;
        case MenuAction::kStopPoll:
            g_stopPollChatId = chatId;
            g_stopPollId = messageId;
            break;
        case MenuAction::kReportMessage:  // boxes-A
            openReportBox(chatId, messageId);
            break;
        case MenuAction::kUnpinAllMessages:  // boxes tail-A
            openUnpinAllBox(chatId);
            break;
        case MenuAction::kTranslate: {
            // Open the translate box for this message (Boxes B).
            // Live: translateMessageText via requestTranslate (the
            // response lands via applyTranslateResponse). Mock: the
            // canned table in seedMockTranslate.
            const telim::data::Message *m = nullptr;
            if (const telim::data::Chat *c = g_session.chat(chatId))
                m = telim::history::findMessageInWindow(*c, messageId);
            if (!m || m->text.empty()) break;
            g_translateBox = telim::boxesb::TranslateState{};
            g_translateBox.open = true;
            g_translateBox.chatId = chatId;
            g_translateBox.messageId = messageId;
            g_translateBox.originalText = m->text;
            // Batch 10: the box opens on the user's translate-to
            // language and shares the don't-translate list.
            {
                std::string to = telim::msgx::targetFor(g_msgx, chatId);
                const auto &langs = telim::api::supportedTranslateLanguages();
                for (size_t i = 0; i < langs.size(); i++)
                    if (langs[i] == to) {
                        g_translateBox.toLanguage = to;
                        g_translateBox.langIdx = (int)i;
                    }
                g_translateBox.skipLanguages = g_msgx.settings.doNotTranslate;
            }
            if (g_mock) {
                std::string to = g_translateBox.toLanguage;
                int toIdx = g_translateBox.langIdx;
                telim::boxesb::seedMockTranslate(g_translateBox, chatId,
                                                 messageId, m->text);
                // Batch 10: keep the user's language and list; the
                // seeded Spanish posts have canned results.
                g_translateBox.toLanguage = to;
                g_translateBox.langIdx = toIdx;
                g_translateBox.skipLanguages = g_msgx.settings.doNotTranslate;
                std::string mt = telim::msgx::mockTranslate(m->text, to);
                g_translateBox.translatedText =
                    mt.rfind("[MOCK", 0) == 0
                        ? telim::boxesb::mockTranslateText(m->text, to)
                        : mt;
            } else {
                (void)telim::boxesb::requestTranslate(g_api,
                                                      g_translateBox);
            }
            break;
        }
        default:
            break;
    }
}

// Execute one bot-keyboard button press (chathelpers::KeyboardAction),
// returned by the history module. Callback answers go through the
// BotsManager; URLs are copied (there is no in-app browser); a custom
// keyboard's text button sends as a message.
void executeKeyboardAction(cui_ctx *ui,
                           const telim::chathelpers::KeyboardAction &ka,
                           int64_t chatId, int64_t messageId) {
    if (!ka.pressed) return;
    const telim::chathelpers::InlineButton &b = ka.button;
    if (b.type == "callback") {
        // Batch 10: the answer (toast / alert / url) lands via
        // bots::applyFrame; mock mode answers locally.
        telim::bots::pressCallback(g_bots, chatId, messageId, b, batch10Sender(), g_mock);
    } else if (b.type == "callbackWithPassword") {
        cui_toast_ex(ui, "This button needs your 2-step password; not supported yet", nullptr);
    } else if (b.type == "url" || b.type == "webApp") {
        // Batch 10: links open in the browser after a confirm (no
        // in-app browser / web view).
        if (!b.url.empty()) {
            g_bots.confirm.open = true;
            g_bots.confirm.url = b.url;
            g_bots.confirm.webApp = b.type == "webApp";
        }
    } else if (b.type == "loginUrl") {
        // "Log in with Telegram" button (Boxes B): open the URL-auth
        // box instead of copying the link. Live: getLoginUrlInfo
        // first (the box shows the domain / write-access request);
        // mock: the seeded confirm screen. button_id is the button's
        // flattened row-major index in the inline keyboard (TDLib
        // counts buttons across rows in order — the same index
        // getLoginUrlInfo expects).
        int64_t buttonId = 0;
        if (const telim::data::Chat *c = g_session.chat(chatId)) {
            if (const telim::data::Message *m =
                    telim::history::findMessageInWindow(*c, messageId)) {
                telim::chathelpers::InlineKeyboard kb =
                    telim::chathelpers::parseReplyMarkup(
                        m->replyMarkupJson);
                int64_t idx = 0;
                for (size_t r = 0; r < kb.rows.size(); r++) {
                    for (size_t col = 0; col < kb.rows[r].size();
                         col++, idx++) {
                        if ((int)r == ka.row && (int)col == ka.col)
                            buttonId = idx;
                    }
                }
            }
        }
        g_urlAuthBox = telim::boxesb::UrlAuthState{};
        g_urlAuthBox.open = true;
        g_urlAuthBox.variant = telim::boxesb::UrlAuthVariant::LoginConfirm;
        g_urlAuthBox.chatId = chatId;
        g_urlAuthBox.messageId = messageId;
        g_urlAuthBox.buttonId = buttonId;
        g_urlAuthBox.url = b.url;
        if (g_mock) {
            telim::boxesb::seedMockUrlAuthLogin(g_urlAuthBox);
        } else {
            (void)telim::boxesb::requestUrlAuthInfo(g_api, g_urlAuthBox);
        }
    } else if (b.type == "text") {
        sendTextOrMock(chatId, b.text, 0);
    } else if (b.type == "copyText") {
        if (!b.data.empty()) {
            cui_set_clipboard_text(ui, b.data.c_str());
            cui_toast_ex(ui, "Copied", nullptr);
        }
    } else if (b.type == "switchInline") {
        // Batch 10: put "@bot query" into this chat's composer (the
        // inline panel takes over from there).
        std::string user;
        if (const telim::data::Peer *p = g_session.peer(chatId)) user = p->username;
        if (user.empty())
            if (const telim::data::Chat *c = g_session.chat(chatId))
                if (const telim::data::Message *m =
                        telim::history::findMessageInWindow(*c, messageId))
                    if (const telim::data::Peer *p = g_session.peer(m->senderId))
                        user = p->username;
        if (user.empty()) {
            cui_toast_ex(ui, "Couldn't find the bot's username", nullptr);
        } else {
            std::snprintf(g_historyState.draftBuf, sizeof g_historyState.draftBuf, "@%s %s",
                          user.c_str(), b.data.c_str());
            g_historyState.focusComposer = true;
        }
    } else if (b.type == "buy" || b.type == "game") {
        cui_toast_ex(ui, "Not available yet", nullptr);
    } else {
        cui_toast_ex(ui, "This button type is not implemented yet", nullptr);
    }
}

// Modal overlays owned by main.cpp: the PeerListBox flows (forward,
// new chat) and the delete-message confirm box. Drawn once per frame
// at the end of draw_chat_layout, so they render in both panes.
// P2 media: the photo editor is a full-screen layer (editor.md §2.1),
// not a dialog — frame() draws it instead of the chat layout (see the
// note there). On Done/Cancel it saves the result back over the source
// file and closes.
void handleEditorOverlay(cui_ctx *ui) {
    if (!g_editor) return;
    if (telim::editor::drawPhotoEditor(ui, *g_editor)) {
        if (g_editor->ok && !g_editorPath.empty()) {
            if (g_editor->hasVideo && g_editor->videoTrimChanged()) {
                // Video trim: export the trimmed range (stream-copy
                // re-mux, editor_timelines.h) next to the source
                // instead of overwriting it with a PNG still.
                std::filesystem::path src(g_editorPath);
                std::filesystem::path dst =
                    src.parent_path() /
                    (src.stem().string() + "-trimmed.mp4");
                std::string err;
                bool ok = telim::editor::exportTrimmedVideo(
                    g_editorPath, dst.string(), g_editor->videoResult,
                    &err);
                cui_toast_ex(ui,
                             ok ? ("Trimmed video saved to " + dst.string())
                                    .c_str()
                                  : ("Trim export failed: " + err).c_str(),
                             nullptr);
            } else {
                // Save the edited result back over the source file:
                // PNG-encode via the FFmpeg wrapper, then write the bytes out.
                telim::media::Image out;
                out.w = g_editor->result.w;
                out.h = g_editor->result.h;
                out.rgba = g_editor->result.rgba;
                std::vector<uint8_t> png;
                bool saved = false;
                if (telim::media::encodePng(out, png)) {
                    std::ofstream f(g_editorPath, std::ios::binary);
                    if (f) {
                        f.write(reinterpret_cast<const char *>(png.data()),
                                (std::streamsize)png.size());
                        saved = f.good();
                    }
                }
                cui_toast_ex(ui, saved ? "Photo saved" : "Save failed",
                             nullptr);
            }
        }
        g_editor.reset();
        g_editorPath.clear();
    }
}

// ------------------------------------------------------------- batch 4
// Act on a stories-strip / sheet action.
void runStoryAction(cui_ctx *ui, const telim::ui::storystrip::Action &a) {
    namespace ss = telim::ui::storystrip;
    if (a.openChatId != 0) {
        if (!g_mock) g_api.stories().getChatActiveStories(a.openChatId);
        openStoriesForChat(a.openChatId);
    }
    if (a.openOwn) openStoriesForChat(selfStoryChatId());
    auto setHidden = [&](int64_t chatId, bool hidden) {
        if (!g_mock) g_api.client().send(ss::setStoriesHiddenRequest(chatId, hidden));
        // Mirror the server's updateChatActiveStories(list) right away.
        g_session.setStoriesHidden(chatId, hidden);
        const telim::data::Chat *c = g_session.chat(chatId);
        std::string t = (hidden ? "Stories hidden: " : "Stories shown: ") +
                        (c ? c->title : std::string("chat"));
        cui_toast_ex(ui, t.c_str(), nullptr);
    };
    if (a.hideChatId != 0) setHidden(a.hideChatId, true);
    if (a.unhideChatId != 0) setHidden(a.unhideChatId, false);
    if (a.post) {
        ss::PostDraft d = ss::draftFromState(g_storyStrip);
        bool premium = g_session.isPremium();
        std::string err = ss::validatePostDraft(
            d, std::filesystem::exists(d.mediaPath), premium);
        if (!err.empty()) {
            g_storyStrip.postError = err;
        } else if (g_mock) {
            // Mock: the story appears locally as the server's echo would.
            telim::data::Story st;
            st.chatId = selfStoryChatId();
            static int32_t nextId = 900;
            st.id = ++nextId;
            st.date = (int64_t)std::time(nullptr);
            st.expiresAt = st.date + (int64_t)d.periodHours * 3600;
            st.isRead = true;
            st.mediaKind = ss::storyMediaKind(d.mediaPath) == "video" ? "Video" : "Photo";
            st.caption = d.caption;
            st.localPath = d.mediaPath;
            st.isLocal = true;
            st.isPostedToChatPage = d.postToProfile;
            g_session.addLocalStory(st);
            g_storyStrip.postOpen = false;
            cui_toast_ex(ui, "Story posted (mock)", nullptr);
        } else {
            if (d.mediaPath.size() && ss::storyMediaKind(d.mediaPath) == "video") {
                telim::media::MediaInfo info = telim::media::probeFile(d.mediaPath);
                d.videoDuration = info.durationSeconds;
            }
            g_storyStrip.postError.clear();
            g_storyStrip.postExtra =
                g_api.client().send(ss::postStoryRequest(selfStoryChatId(), d));
        }
    }
    if (a.confirmDelete) {
        int64_t chatId = g_storyStrip.deleteChatId;
        int32_t id = g_storyStrip.deleteStoryId;
        if (!g_mock) g_api.client().send(ss::deleteStoryRequest(chatId, id));
        // updateStoryDeleted follows live; drop it locally now.
        g_session.removeStory(chatId, id);
        cui_toast_ex(ui, "Story deleted", nullptr);
    }
    if (a.togglePostedId != 0) {
        int64_t chatId = g_storyStrip.archiveChatId;
        if (!g_mock)
            g_api.client().send(ss::togglePostedToProfileRequest(
                chatId, a.togglePostedId, a.togglePostedTo));
        for (auto &arch : g_storyStrip.archive)
            if (arch.id == a.togglePostedId) arch.postedToProfile = a.togglePostedTo;
        cui_toast_ex(ui, a.togglePostedTo ? "Pinned to your profile"
                                          : "Removed from your profile",
                     nullptr);
    }
}

// Strip drawn inside the chat list (between search and tabs).
void drawStoriesStripInList(cui_ctx *ui) {
    // Live: ask TDLib for the active stories once (it answers with
    // updateChatActiveStories per chat, main and hidden lists).
    if (!g_mock && !g_storyStrip.liveLoadRequested &&
        g_td.authState() == AuthState::Ready) {
        g_storyStrip.liveLoadRequested = true;
        g_api.client().send(telim::ui::storystrip::loadActiveStoriesRequest(false));
        g_api.client().send(telim::ui::storystrip::loadActiveStoriesRequest(true));
    }
    telim::ui::storystrip::Action a = telim::ui::storystrip::drawStrip(
        ui, g_session, g_storyStrip, selfStoryChatId(), selfStoryName().c_str(),
        g_fluid.dark);
    runStoryAction(ui, a);
}

// Viewer bookkeeping: mark the visible story viewed (openStory live,
// local read state always) and run the own-story actions.
void handleStoriesViewerBatch4(cui_ctx *ui) {
    namespace ss = telim::ui::storystrip;
    if (!g_stories.open || g_stories.stories.empty()) {
        g_storySeenChat = 0;
        g_storySeenId = 0;
        return;
    }
    const telim::ui::stories::StoryItem &it = g_stories.stories[g_stories.index];
    if (!g_stories.own && (it.chatId != g_storySeenChat || it.id != g_storySeenId)) {
        g_storySeenChat = it.chatId;
        g_storySeenId = it.id;
        if (!g_mock) g_api.client().send(ss::openStoryRequest(it.chatId, it.id));
        if (!it.isRead) g_session.markStoriesRead(it.chatId, it.id);
    }
    switch (g_stories.ownAction) {
        case 1:  // viewers
            ss::openViewers(g_storyStrip, it.chatId, it.id);
            if (g_mock) {
                ss::seedMockViewers(g_storyStrip, g_session);
            } else {
                g_storyStrip.viewersLoading = true;
                g_storyStrip.viewersExtra = g_api.client().send(
                    ss::storyViewersRequest(it.chatId, it.id, "", 50));
            }
            break;
        case 2: {  // pin / unpin to profile
            bool to = !it.postedToProfile;
            if (!g_mock)
                g_api.client().send(
                    ss::togglePostedToProfileRequest(it.chatId, it.id, to));
            if (const telim::data::Story *s = g_session.story(it.chatId, it.id)) {
                telim::data::Story copy = *s;
                copy.isPostedToChatPage = to;
                g_session.addLocalStory(copy);
            }
            cui_toast_ex(ui, to ? "Pinned to your profile" : "Removed from your profile",
                         nullptr);
            break;
        }
        case 3:  // delete (confirm first)
            ss::openDeleteConfirm(g_storyStrip, it.chatId, it.id);
            break;
        case 4:  // archived stories
            ss::openArchive(g_storyStrip, it.chatId);
            if (g_mock) {
                ss::seedMockArchive(g_storyStrip);
            } else {
                g_storyStrip.archiveLoading = true;
                g_storyStrip.archiveExtra =
                    g_api.client().send(ss::archivedStoriesRequest(it.chatId, 0, 50));
            }
            break;
        default:
            break;
    }
    g_stories.ownAction = 0;
}

// TELIM_DEBUG_STORIES / TELIM_DEBUG_INSPECTOR (mock): put one state on
// screen a few frames in, for screenshots.
void runBatch4Debug(cui_ctx *ui) {
    namespace ss = telim::ui::storystrip;
    if (!g_mock || (g_debugStories.empty() && g_debugInspector.empty())) return;
    int f = ++g_debugB4Frames;
    if (f == 2 && g_debugInspector == "actions")
        cui_scroll_to(ui, "inspector-scroll", 100000.0f);
    const std::string &v = g_debugStories;
    // Viewers / delete sheets open over the story viewer: wait until the
    // viewer has drawn once so it already holds the lower modal layer,
    // as it does when the user presses the button.
    if (f == 5 && v == "viewers") {
        ss::openViewers(g_storyStrip, selfStoryChatId(), 61);
        ss::seedMockViewers(g_storyStrip, g_session);
    } else if (f == 5 && v == "delete") {
        ss::openDeleteConfirm(g_storyStrip, selfStoryChatId(), 61);
    }
    if (f != 3) return;
    std::string F = g_fixturesDir.empty() ? std::string() : g_fixturesDir + "/";
    if (v == "viewer") {
        openStoriesForChat(-10);  // Dave: segmented, first one seen
    } else if (v == "own" || v == "viewers" || v == "delete") {
        openStoriesForChat(selfStoryChatId());
    } else if (v == "post") {
        ss::openPost(g_storyStrip);
        std::snprintf(g_storyStrip.postPath, sizeof g_storyStrip.postPath, "%s",
                      (F + "photo.png").c_str());
        std::snprintf(g_storyStrip.postCaption, sizeof g_storyStrip.postCaption,
                      "%s", "Weekend in Barcelona");
    } else if (v == "posted") {
        // Post through the real mock path, then show the strip.
        ss::openPost(g_storyStrip);
        std::snprintf(g_storyStrip.postPath, sizeof g_storyStrip.postPath, "%s",
                      (F + "photo.png").c_str());
        ss::Action a;
        a.post = true;
        runStoryAction(ui, a);
    } else if (v == "all") {
        g_storyStrip.viewAllOpen = true;
    } else if (v == "archive") {
        ss::openArchive(g_storyStrip, selfStoryChatId());
        ss::seedMockArchive(g_storyStrip);
    }
    const std::string &iv = g_debugInspector;
    int64_t chatId = g_selectedChatId;
    if (iv == "members") {
        telim::inspector::openMembers(g_inspector, chatId);
    } else if (iv == "admins") {
        telim::inspector::openMembers(g_inspector, chatId, true);
    } else if (iv == "kick" || iv == "promote") {
        telim::inspector::openMembers(g_inspector, chatId);
        g_inspector.op = iv == "kick" ? telim::inspector::State::Op::Kick
                                      : telim::inspector::State::Op::Promote;
        g_inspector.opUserId = 103;
        g_inspector.opName = "Emma Wilson";
    } else if (iv == "media") {
        g_inspector.mediaOpen = true;
        g_inspector.chatId = chatId;
    } else if (iv == "add") {
        telim::inspector::openAdd(g_inspector, chatId);
    } else if (iv == "block") {
        if (const telim::data::Chat *c = g_session.chat(-2))
            telim::inspector::openBlock(g_inspector, c->id, c->title);
    } else if (iv == "leave") {
        executeChatMenuAction(ui, (int)telim::menu::MenuAction::kLeaveChat, chatId);
    }
}

// ---- batch 5: poll box, voters, scheduled / pinned sections ----------
void runBatch5Debug(cui_ctx *ui) {
    if (!g_mock || (g_debugPolls.empty() && g_debugScheduled.empty() &&
                    g_debugPinned.empty() && g_debugThread.empty()))
        return;
    int f = ++g_debugBatch5Frames;
    if (f < 8) cui_request_redraw(ui);
    if (f == 2) {
        int64_t target = g_debugThread == "comments" ? -4 : kMockWeekendClub;
        int idx = findChatIndex(target);
        if (idx >= 0) selectChat(idx);
    }
    if (f != 4) return;
    const int64_t wc = kMockWeekendClub;
    namespace hl = telim::history_list;
    const std::string &p = g_debugPolls;
    if (p == "results" || p == "vote" || p == "quiz" || p == "checklist" ||
        p == "explain") {
        int64_t id = p == "results" ? 596 : p == "quiz" || p == "explain" ? 597
                     : p == "checklist" ? 598 : 599;
        hl::requestJump(g_historyState.jump, id, cui_time(ui));
        if (p == "explain") g_historyState.pollExplainId = 597;
        if (p == "vote") g_historyState.pollSelection[599] = {1, 2};
    } else if (p == "create" || p == "quiz-create" || p == "checklist-create" ||
               p == "create-error") {
        telim::polls::openCreate(g_pollCreate, wc, 0, p == "checklist-create");
        auto &d = g_pollCreate.poll;
        std::snprintf(d.question, sizeof d.question, "%s",
                      p == "quiz-create" ? "Which beach is closest to the hotel?"
                                         : "Dinner on Sunday?");
        std::snprintf(d.options[0], sizeof d.options[0], "%s",
                      p == "quiz-create" ? "Barceloneta" : "Paella by the sea");
        std::snprintf(d.options[1], sizeof d.options[1], "%s",
                      p == "quiz-create" ? "Bogatell" : "Tapas crawl");
        telim::polls::addOption(d);
        std::snprintf(d.options[2], sizeof d.options[2], "%s",
                      p == "quiz-create" ? "Nova Icària" : "Cook at the flat");
        if (p == "quiz-create") {
            d.quiz = true;
            d.correct = 0;
            std::snprintf(d.explanation, sizeof d.explanation, "%s",
                          "Barceloneta is a 5 minute walk from the hotel.");
        }
        if (p == "checklist-create") {
            auto &c = g_pollCreate.list;
            std::snprintf(c.title, sizeof c.title, "%s", "Before we fly");
            std::snprintf(c.tasks[0], sizeof c.tasks[0], "%s", "Check in online");
            std::snprintf(c.tasks[1], sizeof c.tasks[1], "%s", "Print boarding passes");
        }
        if (p == "create-error") {
            d.question[0] = '\0';
            g_pollCreate.submitted = true;
        }
    } else if (p == "voters") {
        telim::polls::openVoters(g_pollVoters, wc, 596);
    } else if (p == "stop") {
        hl::requestJump(g_historyState.jump, 599, cui_time(ui));
        g_stopPollChatId = wc;
        g_stopPollId = 599;
    }
    const std::string &sc = g_debugScheduled;
    if (!sc.empty()) {
        if (sc == "empty") {
            telim::sections::openScheduled(g_sections, -2, g_session, g_api, true);
        } else {
            telim::sections::openScheduled(g_sections, wc, g_session, g_api, true);
            if (sc == "edit") {
                g_sections.editId = 9002;
                std::snprintf(g_sections.editBuf, sizeof g_sections.editBuf, "%s",
                              "Happy birthday, Maya! 🎂 See you tonight");
            } else if (sc == "delete") {
                g_sections.deleteId = 9003;
            } else if (sc == "reschedule") {
                g_sections.reschedule = telim::completion::SchedulePickerState{};
                g_sections.reschedule.open = true;
                g_sections.reschedule.chatId = wc;
                g_sections.reschedule.text = "Don't forget the passports";
                g_sections.rescheduleId = 9003;
            }
        }
    }
    const std::string &pn = g_debugPinned;
    if (pn == "list" || pn == "unpinall") {
        telim::history::HistoryAction a;
        a.openPinnedList = true;
        executeBatch5Actions(ui, wc, a);
        if (pn == "unpinall") g_sections.unpinAllOpen = true;
    } else if (pn == "cycle") {
        telim::history::pinnedCycleNext(g_historyState);
    }
    if (g_debugThread == "comments") {
        telim::sections::openThread(g_sections, -4, 2, g_session, g_api, true);
    } else if (g_debugThread == "replies") {
        telim::sections::openThread(g_sections, wc, 600, g_session, g_api, true);
    } else if (g_debugThread == "empty") {
        telim::sections::openThread(g_sections, -4, 1, g_session, g_api, true);
    }
}

void drawBatch5Overlays(cui_ctx *ui) {
    runBatch5Debug(ui);
    // Poll / quiz / checklist creation box.
    if (g_pollCreate.open) {
        telim::polls::CreateResult r =
            telim::polls::drawCreateBox(ui, g_pollCreate, g_mock || g_session.isPremium());
        if (r.send) {
            int64_t chatId = g_pollCreate.chatId;
            int64_t now = (int64_t)std::time(nullptr);
            if (g_mock) {
                telim::data::Message m =
                    r.isChecklist ? telim::polls::mockMessage(g_pollCreate.list, nextMockMsgId(), now)
                                  : telim::polls::mockMessage(g_pollCreate.poll, nextMockMsgId(), now);
                m.chatId = chatId;
                if (g_pollCreate.threadId != 0 && g_sections.thread.open) {
                    m.threadId = g_pollCreate.threadId;
                    g_sections.thread.messages.push_back(m);
                } else {
                    g_session.addMessage(chatId, m);
                }
            } else {
                g_api.client().send(telim::polls::sendPollRequest(
                    chatId, r.content, g_pollCreate.threadId, 0));
            }
            cui_toast_ex(ui, r.isChecklist ? "Checklist sent" : "Poll sent", nullptr);
            g_pollCreate.open = false;
        }
    }
    // Poll voters / results.
    if (g_pollVoters.open) {
        const telim::data::Message *m = nullptr;
        if (const telim::data::Chat *c = g_session.chat(g_pollVoters.chatId))
            m = telim::history::findMessageInWindow(*c, g_pollVoters.messageId);
        if (!m && g_sections.thread.open)
            for (const auto &tm : g_sections.thread.messages)
                if (tm.id == g_pollVoters.messageId) m = &tm;
        telim::polls::drawVoters(ui, g_pollVoters, m, g_session, g_api, g_mock);
    }
    // Stop poll confirmation.
    if (g_stopPollId != 0) {
        bool open = true;
        cui_dialog_opts d{};
        d.width = 380;
        if (cui_dialog_begin(ui, "Stop poll?", &open, &d)) {
            cui_text_opts to{};
            to.size = 14;
            to.color = CUI_COLOR_TEXT_SECONDARY;
            cui_text_ex(ui, "Nobody can vote after this and the final results are shown. "
                            "This can't be undone.", &to);
            cui_dialog_footer_begin(ui);
            cui_button_opts cb{};
            cb.variant = CUI_BUTTON_GHOST;
            if (cui_button_ex(ui, "Cancel", &cb)) open = false;
            cui_button_opts ok{};
            ok.variant = CUI_BUTTON_DANGER;
            if (cui_button_ex(ui, "Stop poll", &ok)) {
                if (g_mock)
                    g_session.applyLocalPollClose(g_stopPollChatId, g_stopPollId);
                else
                    g_api.client().send(
                        telim::polls::stopPollRequest(g_stopPollChatId, g_stopPollId));
                cui_toast_ex(ui, "Poll stopped", nullptr);
                open = false;
            }
            cui_dialog_footer_end(ui);
            cui_dialog_end(ui);
        }
        if (!open) g_stopPollId = 0;
    }
    // Scheduled + pinned sections.
    telim::sections::Result sr =
        telim::sections::drawSections(ui, g_sections, g_session, g_api, g_mock);
    if (sr.jumpToMessageId != 0)
        telim::history_list::requestJump(g_historyState.jump, sr.jumpToMessageId,
                                         cui_time(ui));
    for (int64_t id : sr.unpinned) telim::history::pinnedRemove(g_historyState, id);
    if (sr.unpinnedAll) {
        g_historyState.pinnedIds.clear();
        g_historyState.pinnedTexts.clear();
        g_historyState.pinnedMessageId = 0;
        g_historyState.pinnedText.clear();
    }
    if (!g_sections.toast.empty()) {
        cui_toast_ex(ui, g_sections.toast.c_str(), nullptr);
        g_sections.toast.clear();
    }
}

// ---- batch 6: groups / channels admin ---------------------------------
// TELIM_DEBUG_ADMIN=create|create-channel|edit|edit-channel|type|perms|
// reactions|linked|admins|admin-edit|banned|restricted|restrict-edit|
// links|link-edit|link-members|requests|log|log-filter|join|join-request|
// confirm (mock only).
void runBatch6Debug(cui_ctx *ui) {
    if (!g_mock || g_debugAdmin.empty()) return;
    int f = ++g_debugAdminFrames;
    if (f < 8) cui_request_redraw(ui);
    namespace ad = telim::admin;
    const std::string &d = g_debugAdmin;
    const bool channel = d == "edit-channel";
    const int64_t target = channel ? -4 : kMockWeekendClub;
    if (f == 2) {
        if (channel)
            if (telim::data::Chat *c = g_session.chat(-4)) c->memberStatus = 3;
        int idx = findChatIndex(target);
        if (idx >= 0) selectChat(idx);
    }
    if (f != 4) return;
    const telim::data::Chat *chat = g_session.chat(target);
    if (!chat) return;
    auto manage = [&](ad::Screen s) { ad::openManage(g_admin, *chat, g_session, g_api, true, s); };
    if (d == "create") {
        ad::openCreate(g_admin, ad::ChatKind::BasicGroup);
        g_admin.create.members = {-2, -5};
    } else if (d == "create-details") {
        ad::openCreate(g_admin, ad::ChatKind::BasicGroup);
        g_admin.create.members = {-2, -5};
        g_admin.createStep = 1;
        std::snprintf(g_admin.createTitle, sizeof g_admin.createTitle, "%s", "Trail Runners");
    } else if (d == "create-channel") {
        ad::openCreate(g_admin, ad::ChatKind::Channel);
        std::snprintf(g_admin.createTitle, sizeof g_admin.createTitle, "%s", "Weekend Digest");
        std::snprintf(g_admin.createDesc, sizeof g_admin.createDesc, "%s",
                      "The best of the club, every Friday.");
        g_admin.create.isPublic = true;
        std::snprintf(g_admin.createUser, sizeof g_admin.createUser, "%s", "weekend_digest");
    } else if (d == "edit" || d == "edit-channel") {
        manage(ad::Screen::Edit);
    } else if (d == "type") {
        manage(ad::Screen::ChatType);
        g_admin.wantPublic = true;
        std::snprintf(g_admin.userBuf, sizeof g_admin.userBuf, "%s", "weekendclub");
        g_admin.edit.username = "weekendclub";
    } else if (d == "perms") {
        manage(ad::Screen::Permissions);
    } else if (d == "reactions") {
        manage(ad::Screen::Reactions);
        g_admin.edit.reactions = ad::Reactions::Some;
        g_admin.edit.reactionEmoji = {ad::defaultReactions()[0], ad::defaultReactions()[3]};
    } else if (d == "linked") {
        manage(ad::Screen::Linked);
    } else if (d == "admins") {
        manage(ad::Screen::Admins);
    } else if (d == "admin-edit") {
        manage(ad::Screen::Admins);
        auto &admins = g_admin.data[target].admins;
        if (admins.size() > 1) {
            g_admin.adminDraft = admins[1];
            g_admin.adminDraftNew = false;
            std::snprintf(g_admin.adminTitle, sizeof g_admin.adminTitle, "%s",
                          admins[1].customTitle.c_str());
            g_admin.stack.push_back(ad::Screen::AdminEdit);
        }
    } else if (d == "banned") {
        manage(ad::Screen::Removed);
    } else if (d == "restricted") {
        manage(ad::Screen::Restricted);
    } else if (d == "restrict-edit") {
        manage(ad::Screen::Restricted);
        auto &r = g_admin.data[target].restricted;
        if (!r.empty()) {
            g_admin.restrictDraft = r[0];
            g_admin.stack.push_back(ad::Screen::RestrictEdit);
        }
    } else if (d == "links") {
        manage(ad::Screen::Links);
    } else if (d == "link-edit") {
        manage(ad::Screen::Links);
        g_admin.linkDraft = telim::admin::InviteLink{};
        g_admin.linkDraftNew = true;
        std::snprintf(g_admin.linkName, sizeof g_admin.linkName, "%s", "Sunday brunch");
        g_admin.expiryIndex = 2;
        g_admin.limitIndex = 1;
        g_admin.stack.push_back(ad::Screen::LinkEdit);
    } else if (d == "link-members") {
        manage(ad::Screen::Links);
        g_admin.linkMembersOf = g_admin.data[target].links.front().link;
        g_admin.stack.push_back(ad::Screen::LinkMembers);
    } else if (d == "requests") {
        manage(ad::Screen::Requests);
    } else if (d == "log") {
        manage(ad::Screen::Log);
    } else if (d == "log-filter") {
        manage(ad::Screen::Log);
        g_admin.logFiltersOpen = true;
        g_admin.logFilter.kinds[(int)ad::EventKind::Joins] = false;
        g_admin.logFilter.kinds[(int)ad::EventKind::Leaves] = false;
    } else if (d == "join" || d == "join-request") {
        ad::openJoin(g_admin, d == "join" ? "https://t.me/+M0unta1nTra1ls" : "t.me/+Req0nly2026x",
                     g_session, g_api, true);
    } else if (d == "join-box") {
        ad::openJoin(g_admin, "", g_session, g_api, true);
    } else if (d == "confirm") {
        manage(ad::Screen::Links);
        const auto &links = g_admin.data[target].links;
        if (links.size() > 1) {
            g_admin.confirm = ad::Confirm::RevokeLink;
            g_admin.confirmSubject = ad::linkTitle(links[1]);
            g_admin.confirmLink = links[1].link;
        }
    }
}

// ---- batch 7: forum topics + Saved Messages topics --------------------
// TELIM_DEBUG_FORUM=list|topic|closed|create|edit|menu|delete|general|
// saved|saved-topic|saved-menu|tag|tag-edit|toggle|messages (mock only).
void runBatch7Debug(cui_ctx *ui) {
    if (!g_mock || g_debugForum.empty()) return;
    int f = ++g_debugForumFrames;
    if (f < 10) cui_request_redraw(ui);
    namespace fo = telim::forum;
    const std::string &d = g_debugForum;
    const bool saved = d.rfind("saved", 0) == 0 || d.rfind("tag", 0) == 0 || d == "messages";
    const bool toggle = d == "toggle";
    const int64_t target = saved ? -1 : (toggle ? kMockWeekendClub : kMockTrailClub);
    if (f == 2) {
        int idx = findChatIndex(target);
        if (idx >= 0) selectChat(idx);
    }
    if (f != 5) return;
    const telim::data::Chat *chat = g_session.chat(target);
    if (!chat) return;
    if (toggle) {
        telim::admin::openManage(g_admin, *chat, g_session, g_api, true);
        g_admin.edit.forum = true;
        return;
    }
    if (saved) {
        fo::ensureSaved(g_forum, *chat, g_session, g_api, true);
        if (d == "saved-topic") fo::openSaved(g_sections, g_forum, *chat, 103, -1, g_session, g_api, true);
        else if (d == "tag") fo::openSaved(g_sections, g_forum, *chat, 0, 2, g_session, g_api, true);
        else if (d == "tag-edit") {
            g_forum.tagEditOpen = true;
            g_forum.tagEditIndex = 1;
            std::snprintf(g_forum.tagBuf, sizeof g_forum.tagBuf, "Favourites");
        } else if (d == "saved-menu") {
            g_forum.savedMenu = 103;
            g_forum.savedMenuPending = true;
        } else if (d == "messages") {
            g_forum.viewAsMessages = true;
        }
        return;
    }
    fo::ensureTopics(g_forum, *chat, g_session, g_api, true);
    if (d == "topic") fo::openTopic(g_sections, g_forum, *chat, 12, g_session, g_api, true);
    else if (d == "general") fo::openTopic(g_sections, g_forum, *chat, 1, g_session, g_api, true);
    else if (d == "closed") {
        // A member's view of a closed topic (no Manage topics right).
        if (telim::data::Chat *c = g_session.chat(target)) c->memberStatus = 1;
        fo::openTopic(g_sections, g_forum, *g_session.chat(target), 14, g_session, g_api, true);
    } else if (d == "create") {
        fo::openCreateBox(g_forum, target);
        std::snprintf(g_forum.boxName, sizeof g_forum.boxName, "Winter gear");
        g_forum.boxColor = 2;
    } else if (d == "edit") {
        fo::openEditBox(g_forum, target, 17);
    } else if (d == "menu") {
        g_forum.menuChat = target;
        g_forum.menuTopic = 12;
        g_forum.menuPending = true;
    } else if (d == "delete") {
        g_forum.confirmOpen = true;
        g_forum.confirmChat = target;
        g_forum.confirmTopic = 19;
    }
}

// Batch 10 (mock): select the chat a hook is about and put it in the
// requested state.
void runBatch10Debug(cui_ctx *ui) {
    if (!g_mock) return;
    if (g_debugTranslate.empty() && g_debugTranscribe.empty() && !g_debugSponsored &&
        g_debugBot.empty())
        return;
    int f = ++g_debugBatch10Frames;
    if (f < 14) cui_request_redraw(ui);
    int64_t target = !g_debugTranslate.empty() || g_debugSponsored ? kMockNoticias
                     : !g_debugTranscribe.empty()                  ? kMockMia
                     : g_debugBot == "inline"                      ? -2
                                                                   : kMockHelperBot;
    if (f == 2) {
        int idx = findChatIndex(target);
        if (idx >= 0) {
            selectChat(idx);
            g_selectedChatId = target;
        }
    }
    if (f != 5) return;
    const telim::data::Chat *chat = g_session.chat(target);
    if (!chat) return;
    auto send = batch10Sender();
    if (g_debugTranslate == "on") {
        telim::msgx::setChatTranslated(g_msgx, *chat, true, send, true);
    } else if (g_debugTranslate == "message") {
        const telim::data::Message &m = chat->messages[1];
        executeMessageMenuAction(ui, (int)telim::menu::MenuAction::kTranslate, target, m.id);
    }
    if (!g_debugTranscribe.empty()) {
        for (const telim::data::Message &m : chat->messages) {
            if (!telim::msgx::canTranscribe(m)) continue;
            telim::msgx::Transcript &t =
                g_msgx.transcripts[telim::msgx::messageKey(target, m.id)];
            t.expanded = true;
            if (g_debugTranscribe == "pending") {
                t.state = 2;
                t.text = m.media.kind == "voice" ? "Hey, just landed. I'll grab" : "";
            } else if (g_debugTranscribe == "error") {
                t.state = m.media.kind == "voice" ? 4 : 0;
                t.text = "Transcription needs Telegram Premium (this week's free tries are "
                         "used up)";
            } else {
                t.state = 3;
                t.text = telim::msgx::mockTranscript(m);
            }
        }
    }
    if (g_debugBot == "menu") {
        telim::bots::pressStart(g_bots, g_session, *chat, send, true);
        g_bots.confirm.open = true;
        g_bots.confirm.url = g_bots.info[kMockHelperBot].menuUrl;
        g_bots.confirm.webApp = true;
    } else if (g_debugBot == "commands") {
        telim::bots::pressStart(g_bots, g_session, *chat, send, true);
        std::snprintf(g_historyState.draftBuf, sizeof g_historyState.draftBuf, "/");
    } else if (g_debugBot == "keyboard" || g_debugBot == "alert") {
        telim::bots::pressStart(g_bots, g_session, *chat, send, true);
        telim::data::Message kb;
        kb.id = 50;
        kb.chatId = target;
        kb.date = (int64_t)std::time(nullptr);
        kb.text = "Choose a topic with the keyboard below.";
        kb.status = telim::data::Message::Status::Sent;
        kb.replyMarkupJson = telim::bots::mockReplyKeyboardJson();
        g_session.addMessage(target, kb);
        if (g_debugBot == "alert") {
            telim::chathelpers::InlineButton b;
            b.type = "callback";
            b.text = "Show alert";
            b.data = "YWxlcnQ=";
            telim::bots::pressCallback(g_bots, target, 2, b, send, true);
        }
    } else if (g_debugBot == "inline") {
        std::snprintf(g_historyState.draftBuf, sizeof g_historyState.draftBuf,
                      "@telimhelperbot cats");
    }
}

// Batch 8 (mock): open the picker on a tab / the set box once the
// first chat with a composer is on screen.
void runBatch8Debug(cui_ctx *ui) {
    if (!g_mock || g_debugPicker.empty()) return;
    int f = ++g_debugPickerFrames;
    if (f < 12) cui_request_redraw(ui);
    if (f == 2) {
        int idx = findChatIndex(-2);  // Alice: a chat with a composer
        if (idx >= 0) selectChat(idx);
    }
    if (f == 5) telim::stickers::applyDebug(g_stickers, g_debugPicker, g_api);
}

void drawBatch6Overlays(cui_ctx *ui) {
    static bool seeded = false;
    if (g_mock && !seeded) {
        seeded = true;
        telim::admin::seedMockPending(g_admin, g_session, kMockWeekendClub);
    }
    runBatch6Debug(ui);
    telim::admin::draw(ui, g_admin, g_session, g_api, g_mock);
    runBatch7Debug(ui);
    runBatch8Debug(ui);
    runBatch10Debug(ui);
    telim::forum::drawOverlays(ui, g_forum, g_sections, g_session, g_api, g_mock);
    telim::stickers::drawSetBox(ui, g_stickers, g_session, g_api, g_mock);
    if (!g_stickers.toast.empty()) {
        cui_toast_ex(ui, g_stickers.toast.c_str(), nullptr);
        g_stickers.toast.clear();
    }
    if (!g_forum.toast.empty()) {
        cui_toast_ex(ui, g_forum.toast.c_str(), nullptr);
        g_forum.toast.clear();
    }
    if (!g_admin.toast.empty()) {
        cui_toast_ex(ui, g_admin.toast.c_str(), nullptr);
        g_admin.toast.clear();
    }
    if (g_admin.openChatId != 0) {
        int idx = findChatIndex(g_admin.openChatId);
        if (idx >= 0) {
            selectChat(idx);
            g_fluid.singleShowChat = true;
        } else if (!g_mock) {
            g_api.requestChat(g_admin.openChatId);
            g_pendingSelectChatId = g_admin.openChatId;
        }
        g_admin.openChatId = 0;
    }
}

void drawBatch4Overlays(cui_ctx *ui) {
    namespace ss = telim::ui::storystrip;
    runBatch4Debug(ui);
    // Archive sheet opened from the strip / View all: load it once.
    if (g_storyStrip.archiveOpen && g_storyStrip.archive.empty() &&
        !g_storyStrip.archiveLoading && g_storyStrip.archiveError.empty()) {
        if (g_mock) {
            ss::seedMockArchive(g_storyStrip);
        } else {
            g_storyStrip.archiveLoading = true;
            g_storyStrip.archiveExtra = g_api.client().send(
                ss::archivedStoriesRequest(g_storyStrip.archiveChatId, 0, 50));
        }
    }
    ss::Action a = ss::drawSheets(ui, g_session, g_storyStrip, selfStoryChatId(),
                                  g_session.isPremium(), g_fluid.dark);
    runStoryAction(ui, a);
    // Inspector dialogs (members, add, media View all, block).
    std::vector<telim::inspector::MediaCell> cells;
    bool mediaLoading = false;
    if (g_inspector.mediaOpen && g_inspector.chatId != 0) {
        buildInspectorSharedMedia(ui, g_inspector.chatId, g_fluid.inspectorTab);
        for (const auto &e : g_sharedEntries)
            cells.push_back({e.messageId, e.kind, e.title, e.duration, e.thumb});
        mediaLoading = !g_mock && !g_session.sharedMediaLoaded(
                                       g_inspector.chatId, g_fluid.inspectorTab);
    }
    int64_t clicked = telim::inspector::drawDialogs(
        ui, g_inspector, g_session, g_api, g_mock, g_fluid.inspectorTab, cells,
        mediaLoading);
    if (clicked != 0)
        openSharedMediaMessage(g_inspector.chatId, g_fluid.inspectorTab, clicked);
    if (!g_inspector.toast.empty()) {
        cui_toast_ex(ui, g_inspector.toast.c_str(), nullptr);
        g_inspector.toast.clear();
    }
}

void drawOverlayBoxes(cui_ctx *ui) {
    if (!g_pendingToastText.empty()) {
        cui_toast_ex(ui, g_pendingToastText.c_str(), nullptr);
        g_pendingToastText.clear();
    }
    // Share box (forward with multi-select + comment). Live: one
    // forwardMessages per target, then the comment as a message to
    // each target when non-empty. Mock: copy the message locally into
    // each target chat, then the comment as a local message.
    if (g_shareBox.open) {
        bool send = telim::completion::drawShareBox(ui, g_session, g_shareBox);
        if (send && (g_shareBox.messageId != 0 ||
                     !g_shareBox.messageIds.empty()) &&
            !g_shareBox.peers.selectedIds.empty()) {
            int64_t fromChat = g_shareBox.fromChatId;
            std::vector<int64_t> msgIds = g_shareBox.messageIds;
            if (msgIds.empty()) msgIds.push_back(g_shareBox.messageId);
            std::string comment = g_shareBox.comment;
            bool sendCopy = g_shareBox.sendCopy;
            bool removeCaption = g_shareBox.removeCaption;
            for (int64_t target : g_shareBox.peers.selectedIds) {
                if (!g_mock) {
                    telim::SendOptions opts;
                    g_api.forwardMessages(target, fromChat, msgIds, opts,
                                          sendCopy, removeCaption);
                    if (!comment.empty())
                        g_api.sendText(target, comment, telim::SendOptions());
                } else {
                    for (int64_t msgId : msgIds) {
                    const telim::data::Message *m = nullptr;
                    if (const telim::data::Chat *c = g_session.chat(fromChat))
                        m = telim::history::findMessageInWindow(*c, msgId);
                    if (m) {
                        telim::data::Message copy = *m;
                        copy.id = nextMockMsgId();
                        copy.mine = true;
                        copy.date = (int64_t)std::time(nullptr);
                        copy.status = telim::data::Message::Status::Sent;
                        copy.replyToId = 0;
                        if (const telim::data::Chat *sc =
                                g_session.chat(fromChat))
                            copy.forwardedFrom = sc->title;
                        g_session.addMessage(target, copy);
                    }
                    }
                    if (!comment.empty())
                        sendTextOrMock(target, comment, 0);
                }
            }
            cui_toast_ex(ui, "Shared", nullptr);
        }
    }
    // Reaction picker: execute the pick. Toggling uses
    // add/removeMessageReaction (the single-reaction calls); the local
    // state updates optimistically and the server's
    // updateMessageInteractionInfo reconciles it (ApiWrap branch).
    if (g_reactPicker.open) {
        std::string emoji =
            telim::completion::drawReactionPicker(ui, g_reactPicker);
        if (!emoji.empty()) {
            int64_t chatId = g_reactPicker.chatId;
            int64_t msgId = g_reactPicker.messageId;
            bool mineNow =
                std::find(g_reactPicker.mineEmoji.begin(),
                          g_reactPicker.mineEmoji.end(),
                          emoji) != g_reactPicker.mineEmoji.end();
            telim::Json reaction =
                telim::completion::reactionTypeJson(emoji);
            if (!g_mock) {
                if (mineNow)
                    g_api.reactions().removeMessageReaction(chatId, msgId,
                                                            reaction);
                else
                    g_api.reactions().addMessageReaction(chatId, msgId,
                                                         reaction, false,
                                                         true);
            }
            g_session.applyLocalReaction(chatId, msgId, emoji, !mineNow);
        }
    }
    // Schedule picker: the draft snapshot is sent with the picked date.
    if (g_schedulePicker.open) {
        int64_t date =
            telim::completion::drawSchedulePicker(ui, g_schedulePicker);
        if (date != 0 && !g_schedulePicker.text.empty()) {
            int64_t chatId = g_schedulePicker.chatId;
            std::string text = g_schedulePicker.text;
            int64_t replyTo = g_schedulePicker.replyToId;
            telim::SendOptions opts;
            opts.scheduleDate = (int32_t)date;
            sendTextOrMock(chatId, text, replyTo, opts);
            cui_toast_ex(ui, "Message scheduled", nullptr);
            // The draft was consumed by the schedule: clear it.
            telim::history::clearDraftForChat(g_session, chatId,
                                              g_historyState);
        }
    }
    // Mute picker: apply the picked duration (setChatNotificationSettings
    // live, the Session in mock mode — chat_actions::planMute).
    if (g_mutePicker.open) {
        int64_t seconds =
            telim::completion::drawMutePicker(ui, g_mutePicker);
        if (seconds >= -1) {
            int64_t chatId = g_mutePicker.chatId;
            executeChatPlan(telim::chat_actions::planMute(chatId, seconds));
            std::string label =
                seconds == 0 ? std::string("Chat unmuted")
                             : "Chat muted for " +
                                   telim::completion::muteDurationLabel(seconds);
            cui_toast_ex(ui, label.c_str(), nullptr);
        }
    }
    // Chat-list batch 1: destructive chat action confirmation.
    if (g_chatConfirm.open) {
        const telim::data::Chat *chat = g_session.chat(g_chatConfirm.chatId);
        int res = telim::chat_actions::drawConfirm(ui, g_chatConfirm, chat);
        if (res == 1 && chat) {
            telim::chat_actions::Plan plan =
                telim::chat_actions::planConfirmed(*chat, g_chatConfirm);
            using telim::chat_actions::ConfirmKind;
            using telim::menu::MenuAction;
            MenuAction act = MenuAction::kNone;
            switch (g_chatConfirm.kind) {
                case ConfirmKind::ClearHistory: act = MenuAction::kClearHistory; break;
                case ConfirmKind::DeleteChat: act = MenuAction::kDeleteChat; break;
                case ConfirmKind::Leave: act = MenuAction::kLeaveChat; break;
                case ConfirmKind::DeleteForEveryone:
                    act = MenuAction::kDeleteForEveryone;
                    break;
                case ConfirmKind::None: break;
            }
            std::string toast = telim::chat_actions::toastFor(act, *chat);
            g_chatConfirm = telim::chat_actions::ConfirmState{};
            executeChatPlan(plan);
            if (!toast.empty()) cui_toast_ex(ui, toast.c_str(), nullptr);
        }
    }
    // A tracked chat-list request failed on the server: say so (the
    // Session was not changed for the list moves, so nothing to undo).
    if (!g_mock && !g_api.lastChatActionError.empty()) {
        std::string msg = "Telegram refused: " + g_api.lastChatActionError;
        cui_toast_ex(ui, msg.c_str(), nullptr);
        g_api.lastChatActionError.clear();
    }
    // Send-files box (attach button in the composer).
    if (g_sendFiles.open) {
        bool send = telim::completion::drawSendFilesBox(ui, g_sendFiles);
        if (send && !g_sendFiles.files.empty()) {
            int64_t chatId = g_sendFiles.chatId;
            telim::SendOptions opts;
            opts.replyToMessageId = g_sendFiles.replyToId;
            if (!g_mock) {
                if (g_sendFiles.grouped && g_sendFiles.files.size() > 1) {
                    g_api.sendAlbum(
                        chatId,
                        telim::completion::sendFilesAlbumItems(g_sendFiles),
                        opts);
                } else {
                    for (const telim::completion::SendFileItem &f :
                         g_sendFiles.files)
                        g_api.sendFile(chatId, f.path,
                                       g_sendFiles.caption, f.isPhoto, opts);
                }
            } else {
                // Mock: one local message per file (photo or document
                // text — the media itself cannot be produced offline).
                for (const telim::completion::SendFileItem &f :
                     g_sendFiles.files) {
                    telim::data::Message m;
                    m.id = nextMockMsgId();
                    m.text = (f.isPhoto ? "Photo: " : "File: ") + f.name;
                    if (g_sendFiles.caption[0] != '\0') {
                        m.text += "\n";
                        m.text += g_sendFiles.caption;
                    }
                    m.mine = true;
                    m.date = (int64_t)std::time(nullptr);
                    m.status = telim::data::Message::Status::Sent;
                    m.replyToId = g_sendFiles.replyToId;
                    g_session.addMessage(chatId, m);
                }
            }
            cui_toast_ex(ui, "Sent", nullptr);
        }
    }
    // Pin-message confirm box. Optimistic: flip the message's pinned
    // flag locally and show the pinned bar at once (the server echo
    // via updateMessageIsPinned confirms it); mock mode is local-only.
    if (g_pinBox.open) {
        int res = telim::completion::drawPinMessageBox(ui, g_pinBox);
        if (res == 1) {
            if (!g_mock)
                g_api.pinChatMessage(g_pinBox.chatId, g_pinBox.messageId,
                                     g_pinBox.disableNotification, false);
            g_session.applyMessageIsPinned(g_pinBox.chatId,
                                           g_pinBox.messageId, true);
            if (g_pinBox.chatId == g_selectedChatId) {
                // Batch 5: the new pin becomes the newest in the bar.
                if (!g_historyState.pinnedIds.empty()) {
                    std::vector<int64_t> ids = g_historyState.pinnedIds;
                    std::vector<std::string> texts = g_historyState.pinnedTexts;
                    std::string t;
                    if (const telim::data::Chat *c = g_session.chat(g_pinBox.chatId))
                        if (const auto *m = telim::history::findMessageInWindow(
                                *c, g_pinBox.messageId))
                            t = m->text;
                    ids.insert(ids.begin(), g_pinBox.messageId);
                    texts.insert(texts.begin(), t);
                    g_historyState.pinnedMessageId = g_pinBox.messageId;
                    telim::history::setPinnedList(g_historyState, ids, texts);
                }
                g_historyState.pinnedMessageId = g_pinBox.messageId;
                if (const telim::data::Chat *c =
                        g_session.chat(g_pinBox.chatId)) {
                    if (const auto *m =
                            telim::history::findMessageInWindow(
                                *c, g_pinBox.messageId))
                        g_historyState.pinnedText = m->text;
                }
                g_historyState.pinnedBarDismissed = false;
            }
            cui_toast_ex(ui, "Message pinned", nullptr);
        }
    }
    // Unpin-message confirm box (boxes-A). Optimistic local flip +
    // pinned-bar clear, same as pin; the server echo confirms it.
    if (g_unpinBox.open) {
        int res = telim::completion::drawUnpinMessageBox(ui, g_unpinBox);
        if (res == 1) {
            if (!g_mock)
                g_api.unpinChatMessage(g_unpinBox.chatId,
                                       g_unpinBox.messageId);
            g_session.applyMessageIsPinned(g_unpinBox.chatId,
                                           g_unpinBox.messageId, false);
            telim::history::pinnedRemove(g_historyState, g_unpinBox.messageId);
            if (g_unpinBox.messageId == g_historyState.pinnedMessageId &&
                g_historyState.pinnedIds.empty()) {
                g_historyState.pinnedMessageId = 0;
                g_historyState.pinnedText.clear();
            }
            cui_toast_ex(ui, "Message unpinned", nullptr);
        }
    }
    // Report box (boxes-A). Live: the first request goes out on open
    // and each submit re-issues reportChat for the next step. Mock:
    // canned steps (see openReportBox / mockAdvanceReport) — no
    // TDLib call is ever made offline.
    if (g_reportBox.open) {
        if (!g_reportBox.requestSent && !g_mock)
            telim::completion::requestReport(g_api, g_reportBox);
        telim::completion::ReportBoxAction ra =
            telim::completion::drawReportBox(ui, g_reportBox);
        if (ra.submit) {
            if (g_mock)
                mockAdvanceReport();
            else
                telim::completion::requestReport(g_api, g_reportBox);
        }
        if (ra.close) g_reportBox.open = false;
    }
    // Report-photo box (boxes tail-A). WaitingPhoto: poll PeerFull
    // for the full-photo file id requested on open.
    if (g_reportPhotoBox.open) {
        if (g_reportPhotoBox.fileId == 0) {
            if (const telim::data::PeerFull *full =
                    g_session.peerFull(g_reportPhotoBox.chatId)) {
                if (full->photoFileId != 0) {
                    g_reportPhotoBox.fileId = full->photoFileId;
                    g_reportPhotoBox.step =
                        telim::completion::ReportPhotoStep::Reason;
                }
            }
        }
        telim::completion::ReportPhotoAction pa =
            telim::completion::drawReportPhotoBox(ui, g_reportPhotoBox);
        if (pa.submit) {
            if (g_mock)
                g_reportPhotoBox.step =
                    telim::completion::ReportPhotoStep::Done;
            else
                telim::completion::requestReportPhoto(g_api,
                                                      g_reportPhotoBox);
        }
        if (pa.close) g_reportPhotoBox.open = false;
    }
    // Unpin-all confirm (boxes tail-A). Live: send unpinAllChatMessages
    // and clear pinned state only on its Ok (applyUpdates); mock:
    // clear locally at once, labelled.
    if (g_unpinAllBox.open) {
        int res = telim::completion::drawUnpinAllBox(ui, g_unpinAllBox);
        if (res == 1) {
            if (g_mock) {
                g_session.clearAllPinned(g_unpinAllBox.chatId);
                if (g_unpinAllBox.chatId == g_selectedChatId) {
                    g_historyState.pinnedMessageId = 0;
                    g_historyState.pinnedText.clear();
                    g_historyState.pinnedIds.clear();
                    g_historyState.pinnedTexts.clear();
                }
                cui_toast_ex(ui, "All messages unpinned (MOCK)", nullptr);
            } else if (g_unpinAllPendingExtra == 0) {
                g_unpinAllPendingChatId = g_unpinAllBox.chatId;
                g_unpinAllPendingExtra =
                    g_api.unpinAllChatMessages(g_unpinAllBox.chatId);
            }
        }
    }
    if (g_newChatBoxOpen) {
        telim::boxes::PeerListBoxOpts opts;
        opts.title = "New message";
        opts.confirmLabel = "Open chat";
        opts.mode = telim::boxes::PeerListMode::Single;
        telim::boxes::PeerListBoxResult r = telim::boxes::drawPeerListBox(
            ui, g_session, g_newChatBoxState, opts);
        if (r.confirmed && !r.selectedIds.empty()) {
            int64_t target = r.selectedIds[0];
            int idx = findChatIndex(target);
            if (idx >= 0) {
                selectChat(idx);
                g_fluid.singleShowChat = true;
            } else if (!g_mock) {
                // No chat row yet: ask TDLib for the chat; it arrives
                // via updateNewChat and applyUpdates selects it.
                g_api.requestChat(target);
                g_pendingSelectChatId = target;
            } else {
                cui_toast_ex(ui, "No chat with that peer yet", nullptr);
            }
            g_newChatBoxOpen = false;
        } else if (r.cancelled) {
            g_newChatBoxOpen = false;
        }
    }
    // Delete-message box (revoke choice). Live: deleteMessages with
    // the chosen revoke flag. Mock: drop the message locally.
    if (g_deleteBox.open) {
        int res = telim::completion::drawDeleteMessageBox(ui, g_deleteBox);
        if (res == 1 && (g_deleteBox.messageId != 0 ||
                         !g_deleteBox.messageIds.empty())) {
            int64_t chatId = g_deleteBox.chatId;
            std::vector<int64_t> ids = g_deleteBox.messageIds;
            if (ids.empty()) ids.push_back(g_deleteBox.messageId);
            bool revoke = g_deleteBox.revokeOffered && g_deleteBox.revoke;
            if (!g_mock) {
                g_api.deleteMessages(chatId, ids, revoke);
            } else if (g_session.chat(chatId)) {
                g_session.applyDeleteMessages(chatId, ids);
                auto ait = g_mockArchive.find(chatId);
                if (ait != g_mockArchive.end())
                    ait->second.erase(
                        std::remove_if(ait->second.begin(), ait->second.end(),
                                       [&](const telim::data::Message &m) {
                                           return std::find(ids.begin(), ids.end(),
                                                            m.id) != ids.end();
                                       }),
                        ait->second.end());
            }
        }
    }
    // Boxes B tranche — ringtones, self-destruction TTL, username,
    // translate, URL auth. Live requests go through ApiWrap; mock
    // mode seeds labelled mock rows and never sends anything.
    if (g_ringtonesBox.open) {
        if (!g_ringtonesBox.loaded && !g_mock)
            (void)telim::boxesb::requestRingtones(g_api, g_ringtonesBox);
        int res = telim::boxesb::drawRingtonesBox(ui, g_ringtonesBox,
                                                  g_mock);
        // Ringtone preview: download the sound file if needed, then
        // play it through the audio engine at the slider volume.
        // Mock/Default/No-sound have no file and play nothing.
        if (g_ringtonesBox.previewStopRequested) {
            g_ringtonesBox.previewStopRequested = false;
            g_audio.stop(telim::media::AudioSlot::Voice);
        }
        if (!g_ringtonesBox.previewReadyPath.empty()) {
            std::string path = g_ringtonesBox.previewReadyPath;
            g_ringtonesBox.previewReadyPath.clear();
            g_audio.setVolume(g_ringtonesBox.volume / 100.0f);
            telim::media::TrackInfo info;
            info.title = "Ringtone preview";
            if (g_audio.playFile(telim::media::AudioSlot::Voice, path,
                                 info))
                g_ringtonesBox.status =
                    g_audio.outputAvailable()
                        ? "Playing preview."
                        : "Preview clock running; no audio output "
                          "device is available, so nothing is heard.";
            else
                g_ringtonesBox.status =
                    "Preview failed: could not decode the sound file.";
        }
        if (g_ringtonesBox.previewRequested) {
            g_ringtonesBox.previewRequested = false;
            telim::boxesb::RingtonePreview preview =
                telim::boxesb::ringtonePreviewFor(g_ringtonesBox);
            using Action = telim::boxesb::RingtonePreviewAction;
            if (g_mock || preview.action == Action::NoFile) {
                g_ringtonesBox.status =
                    g_mock ? "Mock preview: no sound played."
                           : "Nothing to preview for Default / "
                             "No sound.";
            } else if (preview.action == Action::PlayLocal) {
                g_ringtonesBox.previewReadyPath = preview.localPath;
            } else if (preview.action == Action::Download) {
                g_ringtonesBox.previewFileId = preview.fileId;
                g_ringtonesBox.previewExtra = g_api.files().downloadFile(
                    preview.fileId, 16, 0, 0, false);
                g_ringtonesBox.status = "Downloading preview…";
            } else {
                g_ringtonesBox.status =
                    "Preview unavailable: the server response carried "
                    "no sound file for this ringtone.";
            }
        }
        if (g_ringtonesBox.uploadPending && !g_mock) {
            g_ringtonesBox.uploadPending = false;
            telim::Json file = telim::Json::makeObj();
            file.set("@type", telim::Json::makeStr("inputFileLocal"));
            file.set("path",
                     telim::Json::makeStr(g_ringtonesBox.uploadPath));
            g_ringtonesBox.uploadExtra =
                g_api.ringtones().addSavedNotificationSound(file);
        }
        if (g_ringtonesBox.deletePendingId != 0) {
            int64_t id = g_ringtonesBox.deletePendingId;
            g_ringtonesBox.deletePendingId = 0;
            if (!g_mock)
                (void)g_api.ringtones().removeSavedNotificationSound(id);
            for (size_t i = 0; i < g_ringtonesBox.sounds.size(); i++) {
                if (g_ringtonesBox.sounds[i].id == id) {
                    g_ringtonesBox.sounds.erase(
                        g_ringtonesBox.sounds.begin() +
                        (std::ptrdiff_t)i);
                    break;
                }
            }
            g_ringtonesBox.selected = 0;
            cui_toast_ex(ui, "Ringtone deleted", nullptr);
        }
        if (res == 1) {
            int64_t soundId =
                telim::boxesb::ringtonesSelectedSoundId(g_ringtonesBox);
            if (!g_mock) {
                if (g_ringtonesBox.chatId != 0) {
                    (void)g_api.setChatNotificationSound(
                        g_ringtonesBox.chatId, soundId);
                } else {
                    telim::Json scope = telim::Json::makeObj();
                    scope.set("@type", telim::Json::makeStr(
                                           g_ringtonesBox.scopeType));
                    (void)g_api.settings().setScopeNotificationSettings(
                        scope,
                        telim::api::buildScopeSoundSettings(soundId));
                }
            }
            cui_toast_ex(ui, "Notification sound saved", nullptr);
        }
    }
    if (g_selfDestructBox.open) {
        // Live: the current value arrives in LiveInfo (accountTtl /
        // sessions); sync it into the box and clear the loading
        // state. Mock mode seeds the value at open time instead.
        if (g_selfDestructBox.loading && !g_mock) {
            if (g_selfDestructBox.kind ==
                telim::boxesb::SelfDestructKind::Account) {
                const telim::Json &at = g_api.liveInfo().accountTtl;
                if (at.isObject()) {
                    const telim::Json *days = at.find("days");
                    if (days) {
                        g_selfDestructBox.currentDays = (int)days->asInt();
                        g_selfDestructBox.selected =
                            telim::boxesb::selfDestructNearestOption(
                                g_selfDestructBox.kind,
                                g_selfDestructBox.currentDays);
                        g_selfDestructBox.loading = false;
                    }
                }
            } else {
                const telim::Json &s = g_api.liveInfo().sessions;
                if (s.isObject()) {
                    const telim::Json *ttl =
                        s.find("inactive_session_ttl_days");
                    if (ttl) {
                        g_selfDestructBox.currentDays = (int)ttl->asInt();
                        g_selfDestructBox.selected =
                            telim::boxesb::selfDestructNearestOption(
                                g_selfDestructBox.kind,
                                g_selfDestructBox.currentDays);
                        g_selfDestructBox.loading = false;
                    }
                }
            }
        }
        int res = telim::boxesb::drawSelfDestructBox(ui, g_selfDestructBox,
                                                     g_mock);
        if (res == 1) {
            std::vector<int> opts = telim::boxesb::selfDestructOptions(
                g_selfDestructBox.kind);
            int days = opts[(size_t)g_selfDestructBox.selected];
            if (!g_mock) {
                if (g_selfDestructBox.kind ==
                    telim::boxesb::SelfDestructKind::Account) {
                    telim::Json ttl = telim::Json::makeObj();
                    ttl.set("@type", telim::Json::makeStr("accountTtl"));
                    ttl.set("days", telim::Json::makeInt(days));
                    (void)g_api.settings().setAccountTtl(ttl);
                } else {
                    (void)g_api.settings().setInactiveSessionTtl(days);
                }
            }
            g_selfDestructBox.currentDays = days;
            cui_toast_ex(ui, "Saved", nullptr);
        } else if (res == 2) {
            // "Delete my account now" confirmed (live only — mock
            // mode never reaches here; the box refuses first).
            if (!g_mock) {
                (void)g_api.settings().deleteAccount(
                    "Manual", g_selfDestructBox.deletePassword);
                cui_toast_ex(ui, "Account deletion requested", nullptr);
            }
        }
    }
    if (g_usernameBox.open) {
        if (g_usernameBox.checkRequested) {
            g_usernameBox.checkRequested = false;
            if (!g_mock)
                (void)telim::boxesb::requestUsernameCheck(g_api,
                                                          g_usernameBox);
        }
        int res = telim::boxesb::drawUsernameBox(ui, g_usernameBox, g_mock);
        if (g_usernameBox.togglePending) {
            g_usernameBox.togglePending = false;
            if (!g_mock) {
                if (g_usernameBox.isSupergroup)
                    (void)g_api.usernames()
                        .toggleSupergroupUsernameIsActive(
                            g_usernameBox.supergroupId,
                            g_usernameBox.toggleName,
                            g_usernameBox.toggleActive);
                else
                    (void)g_api.usernames().toggleUsernameIsActive(
                        g_usernameBox.toggleName,
                        g_usernameBox.toggleActive);
            }
        }
        if (g_usernameBox.reorderPending) {
            g_usernameBox.reorderPending = false;
            if (!g_mock) {
                std::vector<std::string> active =
                    telim::boxesb::usernamesActiveNames(g_usernameBox);
                if (g_usernameBox.isSupergroup)
                    (void)g_api.usernames()
                        .reorderSupergroupActiveUsernames(
                            g_usernameBox.supergroupId, active);
                else
                    (void)g_api.usernames().reorderActiveUsernames(
                        active);
            }
        }
        if (res == 1) {
            std::string name = g_usernameBox.field;
            if (!g_mock) {
                if (g_usernameBox.isSupergroup)
                    (void)g_api.usernames().setSupergroupUsername(
                        g_usernameBox.supergroupId, name);
                else
                    (void)g_api.usernames().setUsername(name);
            }
            g_usernameBox.currentUsername = name;
            cui_toast_ex(ui, "Username saved", nullptr);
        }
    }
    if (g_translateBox.open) {
        if (g_translateBox.retranslateRequested) {
            g_translateBox.retranslateRequested = false;
            if (!g_mock)
                (void)telim::boxesb::requestTranslate(g_api,
                                                      g_translateBox);
        }
        (void)telim::boxesb::drawTranslateBox(ui, g_translateBox, g_mock);
        // Batch 10: the box's don't-translate list is the setting.
        if (g_translateBox.skipLanguages != g_msgx.settings.doNotTranslate) {
            g_msgx.settings.doNotTranslate = g_translateBox.skipLanguages;
            g_settingsStore.set("translate_skip", telim::msgx::encodeLanguageList(
                                                      g_translateBox.skipLanguages));
            g_settingsStore.save();
        }
    }
    if (g_urlAuthBox.open) {
        if (g_urlAuthBox.variant ==
                telim::boxesb::UrlAuthVariant::LoginConfirm &&
            !g_urlAuthBox.infoLoaded && !g_mock)
            (void)telim::boxesb::requestUrlAuthInfo(g_api, g_urlAuthBox);
        int res = telim::boxesb::drawUrlAuthBox(ui, g_urlAuthBox, g_mock);
        if (res == 2 && !g_mock) {
            // Log in pressed: getLoginUrl (the response lands via
            // applyUrlAuthResponse, step=Done, resultUrl shown).
            g_urlAuthBox.pendingExtra = g_api.urlAuth().getLoginUrl(
                g_urlAuthBox.chatId, g_urlAuthBox.messageId,
                g_urlAuthBox.buttonId, g_urlAuthBox.allowWriteAccess);
            g_urlAuthBox.step = telim::boxesb::UrlAuthStep::Loading;
        } else if (res == 3 && !g_mock) {
            (void)g_api.urlAuth().sharePhoneNumber(
                g_urlAuthBox.phoneUserId);
            g_urlAuthBox.step = telim::boxesb::UrlAuthStep::Done;
            cui_toast_ex(ui, "Phone number shared", nullptr);
        } else if (res == 4) {
            cui_toast_ex(ui, "Link copied to clipboard", nullptr);
        }
    }
    // Completion B — "New secret chat": pick a contact, then
    // createNewSecretChat (td_api.tl:15041). The picked row id is the
    // peer id: for a private chat the chat id IS the user id in
    // TDLib, so it is passed straight through. The created chat is
    // selected by applyUpdates once the response lands. Mock mode has
    // no TDLib, so it seeds a local Pending secret chat instead —
    // clearly labelled mock, never claimed as encrypted.
    if (g_secretBoxOpen) {
        telim::boxes::PeerListBoxOpts opts;
        opts.title = "New secret chat";
        opts.confirmLabel = "Start secret chat";
        opts.mode = telim::boxes::PeerListMode::Single;
        telim::boxes::PeerListBoxResult r = telim::boxes::drawPeerListBox(
            ui, g_session, g_secretBoxState, opts);
        if (r.confirmed && !r.selectedIds.empty()) {
            int64_t userId = r.selectedIds[0];
            // Secret chats are 1:1 with a person: createNewSecretChat
            // takes a user id. Groups, channels, bots and Saved
            // Messages cannot have one — TDLib would reject the call,
            // so refuse here with a toast and keep the picker open.
            const telim::data::Chat *picked = g_session.chat(userId);
            if (!picked || picked->kind != "Chat") {
                cui_toast_ex(ui,
                             "Secret chats can only be started with a "
                             "person, not a group or channel",
                             nullptr);
                // Picker stays open (g_secretBoxOpen untouched).
            } else if (!g_mock) {
                g_secretCreateExtra = g_td.createNewSecretChat(userId);
                g_secretBoxOpen = false;
            } else {
                telim::data::Chat c;
                c.id = -1000 - (int64_t)g_session.chats().size();
                const telim::data::Chat *src = g_session.chat(userId);
                c.title = src ? src->title : "Secret chat";
                c.kind = "Secret";
                c.secretChatId = (int32_t)(1000 + g_session.chats().size());
                c.historyLoaded = true;
                g_session.addChat(c);
                telim::data::SecretChat sc;
                sc.id = c.secretChatId;
                sc.userId = userId;
                sc.state = telim::data::SecretChatState::Pending;
                sc.outbound = true;
                g_session.setSecretChat(sc);
                // Live mode selects the new chat via applyUpdates'
                // pending-select (the create response carries our
                // @extra). Mock mode has no updates, so select it
                // directly — otherwise the picker closes but the old
                // chat stays selected.
                int sidx = findChatIndex(c.id);
                if (sidx >= 0) {
                    selectChat(sidx);
                    g_fluid.singleShowChat = true;
                }
                cui_toast_ex(ui,
                             "Mock secret chat (Pending — not encrypted)",
                             nullptr);
                g_secretBoxOpen = false;
            }
        } else if (r.cancelled) {
            g_secretBoxOpen = false;
        }
    }
    // Completion B — close secret chat (confirm first).
    if (g_closeSecretConfirmOpen) {
        int res = telim::kit::confirmBox(
            ui, "Close secret chat?",
            "Closing ends the secret chat. Its messages are gone on "
            "this device.",
            "Close secret chat", "Cancel", true, false,
            &g_closeSecretConfirmOpen);
        if (res == 1 && g_closeSecretChatId != 0) {
            const telim::data::Chat *chat =
                g_session.chat(g_closeSecretChatId);
            if (chat && chat->isSecret()) {
                if (!g_mock) {
                    (void)g_td.closeSecretChat(chat->secretChatId);
                }
                g_session.closeSecretChatLocal(chat->secretChatId);
            }
            g_closeSecretChatId = 0;
            g_closeSecretConfirmOpen = false;
        } else if (res == -1) {
            g_closeSecretChatId = 0;
            g_closeSecretConfirmOpen = false;
        }
    }
    // P2 media overlays: the media viewer (photo/video/audio/document)
    // and the stories viewer. The viewer gets the live ApiWrap (null in
    // mock mode — local files only). The photo editor is NOT drawn here:
    // it is a full-screen layer handled by frame() (see handleEditorOverlay
    // above) — drawing it at the end of the flow only gave it the leftover
    // strip below the body.
    if (g_storiesDirty) {
        g_storiesDirty = false;
        refreshStoriesItems();
    }
    if (g_viewer.open) {
        telim::ui::mediaviewer::drawMediaViewer(
            ui, g_viewer, g_audio, g_mock ? nullptr : &g_api);
    }
    // OCR packaging dev override (TELIM_DEBUG_OCR=1): run recognition
    // once the viewer has loaded its item. loadItem() resets the OCR
    // state per item, so running it at startup — before the first
    // frame — would be wiped before it could ever draw.
    if (g_ocrAutoRun && g_viewer.open && g_viewer.loaded &&
        !g_viewer.item.path.empty()) {
        g_ocrAutoRun = false;
        telim::media::startOcr(g_viewer.ocr, g_viewer.item.path);
        g_viewer.ocr.panelOpen = true;
    }
    if (g_stories.open) {
        telim::ui::stories::drawStoriesViewer(
            ui, g_stories, g_mock ? nullptr : &g_api);
    }
    handleStoriesViewerBatch4(ui);
    drawBatch4Overlays(ui);
    drawBatch5Overlays(ui);
    drawBatch6Overlays(ui);
}

// ------------------------------------------------------------- Fluid titlebar
void draw_titlebar(cui_ctx *ui) {
    cui_box top{};
    top.dir = CUI_ROW;
    top.gap = 10;
    top.pad_x = 16;
    top.height = CUI_PX(44);
    top.width = CUI_FILL;
    top.align = CUI_ALIGN_CENTER;
    top.bg = CUI_COLOR_SURFACE;
    cui_row_begin(ui, &top);
    cui_heading(ui, "Telim", 3);
    cui_spacer(ui);
    if (g_mock) {
        text(ui, "MOCK MODE (dev only, --mock)", CUI_FONT_BODY, 12,
             CUI_COLOR_TEXT_SECONDARY, true, CUI_FIT);
    } else if (g_td.available() && g_td.authState() == AuthState::Ready) {
        text(ui, "LIVE — Telegram", CUI_FONT_BODY, 12, CUI_COLOR_TEXT_SECONDARY, true, CUI_FIT);
        cui_button_opts bo{};
        if (cui_button_ex(ui, "Log out", &bo)) {
            g_td.logout();
            clearLiveState();
        }
    } else if (g_td.available()) {
        text(ui, "Log in to Telegram", CUI_FONT_BODY, 12, CUI_COLOR_TEXT_SECONDARY, true, CUI_FIT);
    } else {
        text(ui, "TDLib not linked — mock mode only", CUI_FONT_BODY, 12,
             CUI_COLOR_TEXT_SECONDARY, true, CUI_FIT);
    }
    cui_box_end(ui);
    cui_separator(ui);
}

// ---------------------------------------------------------------- Fluid rail
void draw_rail(cui_ctx *ui, const FluidShell &shell) {
    const fluid::FluidPalette &pal = fluid::fluid_palette(g_fluid.dark);
    cui_box rail{};
    rail.width = CUI_PX(shell.railW);
    rail.height = CUI_FILL;
    rail.bg = fluid::fluid_rgb(pal.rail);
    rail.pad_y = 8;
    rail.gap = 2;
    cui_column_begin(ui, &rail);

    // Profile avatar (display only — account switching arrives in P3).
    cui_box av{};
    av.width = CUI_FILL;
    av.align = CUI_ALIGN_CENTER;
    cui_column_begin(ui, &av);
    cui_avatar_opts ao{};
    ao.size = 44;
    ao.status = "online";
    cui_avatar_ex(ui, "Me", &ao);
    cui_box_end(ui);
    cui_tooltip(ui, "Your account — switching arrives in P3");
    cui_gap(ui, 6);

    using fluid::ChatFilter;
    struct NavItem {
        const char *pack;  // Fluid pack icon id (raster)
        const char *icon;  // CUI glyph fallback
        const char *label;
        ChatFilter filter;
    };
    // The pack has real channels/bot icons, so the old CUI substitutions
    // (Radio for Channels, At-sign for Bots) are now only fallbacks.
    const NavItem items[] = {
        // Batch 11: labels are string-table keys.
        { "chats", CUI_ICON_MESSAGE_SQUARE, "telim_rail_chats", ChatFilter::All },
        { "personal", CUI_ICON_USER, "telim_rail_personal", ChatFilter::Personal },
        { "groups", CUI_ICON_USERS, "telim_tab_groups", ChatFilter::Groups },
        { "channels", CUI_ICON_RADIO, "telim_tab_channels", ChatFilter::Channels },
        { "bot", CUI_ICON_AT_SIGN, "telim_rail_bots", ChatFilter::Bots },
        { "saved", CUI_ICON_BOOKMARK, "telim_rail_saved", ChatFilter::Saved },
        { "archive", CUI_ICON_ARCHIVE, "telim_rail_archive", ChatFilter::Archive },
    };
    for (const NavItem &item : items) {
        bool active = false;
        if (item.filter == ChatFilter::All) {
            active = g_fluid.filter == ChatFilter::All ||
                     g_fluid.filter == ChatFilter::Unread ||
                     g_fluid.filter == ChatFilter::Groups ||
                     g_fluid.filter == ChatFilter::Channels;
        } else {
            active = g_fluid.filter == item.filter;
        }
        int badge = unreadForFilter(item.filter);
        if (fluid::fluid_rail_item(ui, item.pack, item.icon, telim::i18n::trc(item.label),
                                   badge, active, shell.railW)) {
            g_fluid.filter = item.filter;
            g_fluid.save();
        }
    }

    cui_spacer(ui);
    cui_box bottom{};
    bottom.width = CUI_FILL;
    bottom.align = CUI_ALIGN_CENTER;
    bottom.gap = 4;
    cui_column_begin(ui, &bottom);
    // Main menu (mainwindow/mainwidget notes): hamburger at the rail
    // bottom, above the theme toggle. Rows without a backend are shown
    // disabled with a toast explaining why; "Lock Telim" enables once a
    // passcode exists.
    {
        cui_menu_opts mmo{};
        mmo.icon = CUI_ICON_MENU;
        mmo.icon_only = true;
        mmo.width = 280;
        if (cui_menu_begin(ui, "Menu", &mmo)) {
            for (const telim::shell::MenuRow &row : telim::shell::mainMenuRows()) {
                bool enabled = row.enabled ||
                               (std::string(row.id) == "lock" && g_shell.hasPasscode());
                cui_menu_item_opts io{};
                io.disabled = !enabled;
                if (cui_menu_item_ex(ui, row.label, &io)) {
                    if (enabled) activateMenuRow(ui, row.id);
                    else if (row.disabledNote) cui_toast_ex(ui, row.disabledNote, nullptr);
                }
            }
            cui_menu_end(ui);
        }
    }
    // Theme / Settings with their labels (fluid-light.png rail bottom).
    if (fluid::fluid_rail_button(ui, g_fluid.dark ? "sun" : "moon",
                                 g_fluid.dark ? CUI_ICON_SUN : CUI_ICON_MOON,
                                 telim::i18n::trc("telim_rail_theme"), shell.railW)) {
        g_fluid.dark = !g_fluid.dark;
        g_fluid.save();
    }
    if (fluid::fluid_rail_button(ui, "settings", CUI_ICON_SETTINGS,
                                 telim::i18n::trc("lng_menu_settings"),
                                 shell.railW))
        g_fluid.settingsOpen = true;
    cui_box_end(ui);  // bottom
    cui_box_end(ui);  // rail
}

// ------------------------------------------------------------- Fluid chat list
void draw_chat_list(cui_ctx *ui, const FluidShell &shell) {
    cui_box col{};
    col.width = CUI_FILL;
    col.height = CUI_FILL;
    col.gap = 8;
    col.pad = 12;
    col.bg = CUI_COLOR_SURFACE;
    cui_column_begin(ui, &col);

    // List header: title + new-message button (PeerListBox flow).
    cui_box hr{};
    hr.dir = CUI_ROW;
    hr.width = CUI_FILL;
    hr.align = CUI_ALIGN_CENTER;
    hr.gap = 8;
    cui_row_begin(ui, &hr);
    const char *heading = g_fluid.filter == fluid::ChatFilter::All
                              ? telim::i18n::trc("telim_rail_chats")
                              : fluid::fluid_filter_name(g_fluid.filter);
    // Fluid heading 20-23 (DESIGN_SYSTEM.md type scale).
    text(ui, heading, CUI_FONT_MEDIUM, 22, CUI_COLOR_FOREGROUND, true, CUI_FILL);
    cui_spacer(ui);
    cui_button_opts nbo{};
    nbo.variant = CUI_BUTTON_PRIMARY;
    nbo.tooltip = "New message";
    // Filled button: fluid_assets::icon_button draws the pencil in the
    // accent-foreground ink (it used to vanish into the blue square).
    if (telim::fluid_assets::icon_button(ui, "new-chat", CUI_ICON_PENCIL,
                                         telim::fluid_assets::dark_theme(ui),
                                         &nbo, 20)) {
        // Fluid COMPONENT_ACTIONS "Chat list": New message opens
        // contacts / new group / channel actions.
        cui_popover_toggle(ui, "compose-menu");
    }
    {
        cui_popover_opts po{};
        po.placement = CUI_PLACE_BOTTOM_END;
        po.width = 220;
        po.pad = 6;
        if (cui_popover_begin(ui, "compose-menu", &po)) {
            auto item = [&](const char *icon, const char *label) {
                cui_list_item_opts lo{};
                lo.icon = icon;
                return cui_list_item_ex(ui, label, &lo);
            };
            int pick = 0;
            if (item(CUI_ICON_PENCIL, "New message")) pick = 1;
            if (item(CUI_ICON_USERS, "New group")) pick = 2;
            if (item(CUI_ICON_RADIO, "New channel")) pick = 3;
            if (item(CUI_ICON_LINK, "Join by link")) pick = 4;
            cui_popover_end(ui);
            if (pick) cui_popover_close(ui, "compose-menu");
            if (pick == 1) {
                g_newChatBoxState = telim::boxes::PeerListBoxState{};
                g_newChatBoxOpen = true;
            } else if (pick == 2) {
                telim::admin::openCreate(g_admin, telim::admin::ChatKind::BasicGroup);
            } else if (pick == 3) {
                telim::admin::openCreate(g_admin, telim::admin::ChatKind::Channel);
            } else if (pick == 4) {
                telim::admin::openJoin(g_admin, "", g_session, g_api, g_mock);
            }
        }
    }
    cui_box_end(ui);

    // Sync the rail filter into the dialogs state when it changes; tab
    // clicks inside the module persist until the rail moves again.
    syncDialogsFilter();

    if (g_focusSearch) {
        g_dialogsState.focusSearch = true;
        g_focusSearch = false;
    }

    if (g_globalSearchActive) {
        // Global-search results replace the list until the user goes back.
        cui_box brow{};
        brow.dir = CUI_ROW;
        brow.width = CUI_FILL;
        brow.gap = 8;
        brow.align = CUI_ALIGN_CENTER;
        cui_row_begin(ui, &brow);
        cui_button_opts bbo{};
        bbo.variant = CUI_BUTTON_GHOST;
        bbo.size = CUI_SIZE_SM;
        bbo.icon = CUI_ICON_CHEVRON_LEFT;
        if (cui_button_ex(ui, "Back to chats", &bbo))
            g_globalSearchActive = false;
        cui_box_end(ui);
        int64_t pickedMessageId = 0;
        int64_t picked = telim::dialogs::drawGlobalSearchResults(
            ui, telim::dialogs::globalSearchResults(), g_selectedChatId,
            &pickedMessageId);
        if (picked != 0) {
            int idx = findChatIndex(picked);
            if (idx >= 0) {
                selectChat(idx);
                if (shell.singlePane) g_fluid.singleShowChat = true;
            }
            // A message row jumps straight to the message in the chat
            // (completion tranche: same jump as in-chat search).
            if (pickedMessageId != 0)
                telim::completion::requestJump(
                    g_historyState.jumpToMessageId,
                    g_historyState.highlightMessageId, pickedMessageId);
            g_globalSearchActive = false;
        }
        cui_box_end(ui);  // col
        return;
    }

    // The list itself is the dialogs/ module: search, scrolling tab row,
    // archive band, PINNED / RECENT sections, flat 68px rows.
    if (g_debugOpenRowMenuChat != 0) {
        std::string id = "dialog-row-pop-" + std::to_string(g_debugOpenRowMenuChat);
        cui_popover_open(ui, id.c_str());
        g_debugOpenRowMenuChat = 0;
    }
    telim::dialogs::DialogsAction action = telim::dialogs::drawDialogs(
        ui, g_session, g_dialogsState, g_selectedChatId,
        g_fluid.compactDensity);
    if (action.selectedChatId != 0) {
        int idx = findChatIndex(action.selectedChatId);
        if (idx >= 0) {
            selectChat(idx);
            if (shell.singlePane) g_fluid.singleShowChat = true;
        }
    }
    if (action.chatMenuAction != 0 && action.contextMenuChatId != 0)
        executeChatMenuAction(ui, action.chatMenuAction,
                              action.contextMenuChatId);
    if (action.requestMoreChats && !g_mock) g_api.requestMoreChats(100);

    // Global search: the module's list search is local-only; "Search
    // everywhere" sends searchMessages + searchChats (live only — in
    // mock mode there is no server to answer, so it toasts instead).
    if (!g_dialogsState.query.empty()) {
        cui_button_opts sbo{};
        sbo.variant = CUI_BUTTON_GHOST;
        sbo.size = CUI_SIZE_SM;
        if (cui_button_ex(ui, "Search everywhere", &sbo)) {
            if (g_mock) {
                cui_toast_ex(ui, "Global search needs a live connection",
                             nullptr);
            } else {
                telim::dialogs::requestGlobalSearch(g_api,
                                                     g_dialogsState.query);
                g_globalSearchActive = true;
            }
        }
    }
    // Footer status (Fluid: "● Connected" under the list). Live: the
    // TDLib connection state; mock: says plainly that nothing is
    // connected.
    {
        const char *label = "Connected";
        bool ok = true;
        if (g_mock) {
            label = telim::i18n::trc("telim_offline_mock");
            ok = false;
        } else {
            switch (g_td.connectionState()) {
                case telim::ConnectionState::Ready: break;
                case telim::ConnectionState::WaitingForNetwork:
                    label = "Waiting for network…";
                    ok = false;
                    break;
                case telim::ConnectionState::ConnectingToProxy:
                    label = "Connecting to proxy…";
                    ok = false;
                    break;
                case telim::ConnectionState::Updating:
                    label = "Updating…";
                    ok = false;
                    break;
                default:
                    label = "Connecting…";
                    ok = false;
                    break;
            }
        }
        cui_separator(ui);
        fluid::fluid_status_footer(ui, label, ok,
                                   g_mock ? telim::i18n::trc("telim_mock_mode") : "");
    }
    cui_box_end(ui);  // col
}

// ------------------------------------------------------------- Fluid chat view
// Batch 9: texture for the Appearance chat background ("solid:…",
// "gradient:…", "cloud:<id>:<fill>"), rebuilt when the value changes.
cui_texture chatBackgroundTexture(cui_ctx *ui) {
    static std::string key;
    static cui_texture tex = 0;
    std::string v = g_settingsStore.chatBackground();
    telim::settingsx::ChatBg bg = telim::settingsx::parseChatBg(v);
    if (bg.kind == telim::settingsx::ChatBg::Kind::None) return 0;
    if (v != key || tex == 0) {
        if (tex) cui_image_destroy(ui, tex);
        const int w = 4, h = 256;
        std::vector<uint8_t> px =
            telim::settingsx::gradientPixels(bg.top, bg.bottom, w, h);
        tex = cui_image_create(ui, w, h, px.data());
        key = v;
    }
    return tex;
}

// ---------------------------------------------------------------- batch 10
// Translation settings live in the local settings store.
void syncTranslateSettings() {
    g_msgx.settings.target = g_settingsStore.get("translate_to", "en");
    g_msgx.settings.showBar = g_settingsStore.get("translate_bar", "1") != "0";
    g_msgx.settings.doNotTranslate =
        telim::msgx::decodeLanguageList(g_settingsStore.get("translate_skip", ""));
}

int64_t steadyMs() {
    return (int64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

// Before drawHistory: the translate bar, sponsored / bot data, and the
// history hooks (extras, inline panel, menu / Start / info card).
void batch10BeforeHistory(cui_ctx *ui, const telim::data::Chat &chat) {
    const bool dark = telim::fluid_assets::dark_theme(ui);
    const int64_t chatId = chat.id;
    syncTranslateSettings();
    auto send = batch10Sender();
    // Translate bar.
    if (telim::msgx::barVisible(g_msgx, chat)) {
        telim::msgx::BarAction ba = telim::msgx::drawTranslateBar(ui, g_msgx, chat, dark);
        if (ba.toggle)
            telim::msgx::setChatTranslated(g_msgx, chat, !g_msgx.chats[chatId].enabled, send,
                                           g_mock);
        if (!ba.pickLanguage.empty())
            telim::msgx::setChatTarget(g_msgx, chat, ba.pickLanguage, send, g_mock);
        if (!ba.doNotTranslate.empty()) {
            telim::msgx::addDoNotTranslate(g_msgx, ba.doNotTranslate);
            g_settingsStore.set("translate_skip",
                                telim::msgx::encodeLanguageList(g_msgx.settings.doNotTranslate));
            g_settingsStore.save();
            g_msgx.chats[chatId].enabled = false;
            cui_toast_ex(ui, ("Won't offer to translate " +
                              telim::msgx::languageName(ba.doNotTranslate))
                                 .c_str(),
                         nullptr);
        }
        if (ba.hide) {
            g_msgx.chats[chatId].translatable = false;
            g_msgx.chats[chatId].enabled = false;
            if (!g_mock) send(telim::msgx::buildToggleChatIsTranslatable(chatId, false));
        }
    }
    // New messages in a translated chat get translated too.
    if (g_msgx.chats.count(chatId) && g_msgx.chats[chatId].enabled)
        telim::msgx::requestVisibleTranslations(g_msgx, chat, send, g_mock);
    // Sponsored messages (channels).
    if (telim::msgx::wantsSponsored(g_msgx, chat)) {
        if (g_mock) {
            g_msgx.sponsored[chatId].requested = true;
            if (chatId == kMockNoticias) telim::msgx::seedMockSponsored(g_msgx, chatId);
        } else {
            telim::msgx::requestSponsored(g_msgx, chat, send);
        }
    }
    // Bots.
    telim::bots::ensureInfo(g_bots, chat, send);
    const telim::bots::BotInfo *info =
        telim::bots::infoFor(g_bots, telim::bots::botUserIdOf(chat));
    g_historyState.botCommands = info ? info->commands
                                      : std::vector<telim::chathelpers::BotCommand>{};
    g_historyState.keyboardsEnabled = g_mock && telim::bots::isBotChat(chat);
    g_historyState.messageExtras = [chatId](const telim::data::Message &m) {
        return telim::msgx::extrasFor(g_msgx, chatId, m);
    };
    g_historyState.listOverride = [chatId](cui_ctx *pui) {
        const telim::data::Chat *c = g_session.chat(chatId);
        return c && telim::bots::drawInfoCard(pui, g_bots, *c,
                                              telim::fluid_assets::dark_theme(pui));
    };
    g_historyState.composerOverride = [chatId](cui_ctx *pui) {
        const telim::data::Chat *c = g_session.chat(chatId);
        if (!c || !telim::bots::showStartButton(g_bots, *c)) return false;
        if (telim::bots::drawStartBar(pui, telim::fluid_assets::dark_theme(pui), false))
            telim::bots::pressStart(g_bots, g_session, *c, batch10Sender(), g_mock);
        return true;
    };
    g_historyState.composerLeading = [chatId](cui_ctx *pui) {
        const telim::data::Chat *c = g_session.chat(chatId);
        if (!c) return;
        const telim::bots::BotInfo *bi =
            telim::bots::infoFor(g_bots, telim::bots::botUserIdOf(*c));
        if (!bi) return;
        int r = telim::bots::drawMenuButton(pui, *bi, telim::fluid_assets::dark_theme(pui));
        if (r == 1) {
            std::snprintf(g_historyState.draftBuf, sizeof g_historyState.draftBuf, "/");
            g_historyState.focusComposer = true;
        } else if (r == 2) {
            g_bots.confirm.open = true;
            g_bots.confirm.url = bi->menuUrl;
            g_bots.confirm.webApp = true;
        }
    };
    g_historyState.aboveComposer = [chatId](cui_ctx *pui) {
        const bool dk = telim::fluid_assets::dark_theme(pui);
        // Sponsored message after the newest post (channels).
        telim::msgx::SponsoredAction sa = telim::msgx::drawSponsoredCard(pui, g_msgx, chatId, dk);
        if (sa.messageId != 0)
            telim::msgx::markSponsoredViewed(g_msgx, chatId, batch10Sender(), g_mock);
        if (sa.click) {
            if (!g_mock)
                g_api.client().send(
                    telim::msgx::buildClickChatSponsoredMessage(chatId, sa.messageId, false));
            if (!sa.url.empty()) {
                g_bots.confirm.open = true;
                g_bots.confirm.url = sa.url;
                g_bots.confirm.webApp = false;
            }
        }
        if (sa.hide) {
            g_msgx.sponsored[chatId].hidden = true;
            cui_toast_ex(pui, "Ad hidden for this session", nullptr);
        }
        if (sa.about) {
            if (const telim::msgx::SponsoredMessage *m = telim::msgx::sponsoredFor(g_msgx, chatId)) {
                g_bots.alert.open = true;
                g_bots.alert.text = "Advertiser: " +
                                    (m->sponsorInfo.empty() ? m->title : m->sponsorInfo) +
                                    (m->additionalInfo.empty() ? "" : "\n\n" + m->additionalInfo);
            }
        }
        if (sa.report) {
            g_msgx.report = telim::msgx::SponsoredReport{};
            g_msgx.report.open = true;
            g_msgx.report.chatId = chatId;
            g_msgx.report.messageId = sa.messageId;
            if (g_mock) {
                g_msgx.report.title = "Report ad";
                g_msgx.report.options = {{"bXk=", "I don't like it"},
                                         {"bWlz", "Misleading"},
                                         {"aWxs", "Illegal content"}};
            } else {
                g_msgx.report.loading = true;
                g_msgx.reportExtra = g_api.client().send(
                    telim::msgx::buildReportChatSponsoredMessage(chatId, sa.messageId, ""));
            }
        }
        // Inline bot results for "@bot query".
        telim::bots::InlinePick ip = telim::bots::drawInlinePanel(pui, g_bots, dk);
        if (ip.close) g_bots.inl.dismissedFor = g_historyState.draftBuf;
        if (ip.loadMore) telim::bots::requestNextPage(g_bots, chatId, batch10Sender(), g_mock);
        if (ip.switchPm) cui_toast_ex(pui, "Open the bot's chat and press Start", nullptr);
        if (ip.chosen) {
            if (!g_mock) {
                g_api.client().send(telim::inline_bots::buildSendInlineQueryResultMessage(
                    chatId, ip.queryId, ip.resultId, false));
            } else {
                telim::data::Message m;
                m.id = nextMockMsgId();
                m.text = ip.title;
                m.mine = true;
                m.date = (int64_t)std::time(nullptr);
                m.status = telim::data::Message::Status::Sent;
                g_session.addMessage(chatId, m);
            }
            telim::history::clearDraftForChat(g_session, chatId, g_historyState);
            g_bots.inl.open = false;
        }
    };
    // Drive the inline panel from the draft.
    telim::bots::pumpInline(g_bots, g_historyState.draftBuf, chatId, send, steadyMs(), g_mock);
    if (g_bots.inl.open && g_bots.inl.q.loading) cui_request_redraw(ui);
}

void batch10AfterHistory(cui_ctx *ui, const telim::data::Chat &chat,
                         const telim::history::HistoryAction &action) {
    auto send = batch10Sender();
    auto findMsg = [&](int64_t id) -> const telim::data::Message * {
        if (const telim::data::Chat *c = g_session.chat(chat.id))
            return telim::history::findMessageInWindow(*c, id);
        return nullptr;
    };
    if (action.transcribeMessageId != 0)
        if (const telim::data::Message *m = findMsg(action.transcribeMessageId))
            telim::msgx::requestTranscription(g_msgx, chat.id, *m, send, g_mock);
    if (action.transcriptToggleMessageId != 0)
        telim::msgx::toggleTranscript(g_msgx, chat.id, action.transcriptToggleMessageId);
    std::string url = telim::bots::drawUrlConfirm(ui, g_bots);
    if (!url.empty()) openExternalUrl(ui, url);
    telim::bots::drawAlert(ui, g_bots);
    std::string opt = telim::msgx::drawSponsoredReport(ui, g_msgx);
    if (!opt.empty()) {
        if (g_mock) {
            g_msgx.report.result = "Thanks — the ad was reported and is hidden.";
            g_msgx.sponsored[g_msgx.report.chatId].hidden = true;
        } else {
            g_msgx.report.loading = true;
            g_msgx.reportExtra = g_api.client().send(telim::msgx::buildReportChatSponsoredMessage(
                g_msgx.report.chatId, g_msgx.report.messageId, opt));
        }
    }
    if (!g_bots.toast.empty()) {
        cui_toast_ex(ui, g_bots.toast.c_str(), nullptr);
        g_bots.toast.clear();
    }
    if (!g_msgx.toast.empty()) {
        cui_toast_ex(ui, g_msgx.toast.c_str(), nullptr);
        g_msgx.toast.clear();
    }
    if (g_bots.openChatRequest != 0) {
        int idx = findChatIndex(g_bots.openChatRequest);
        if (idx >= 0) {
            selectChat(idx);
            g_selectedChatId = g_bots.openChatRequest;
            g_bots.openChatRequest = 0;
        }
    }
}

void draw_chat_view(cui_ctx *ui, const FluidShell &shell) {
    const fluid::FluidPalette &pal = fluid::fluid_palette(g_fluid.dark);
    // Wallpaper (Fluid pack v2): the chat column sits in a STACK whose
    // first child is the wallpaper image; the column itself goes
    // transparent so the image shows through the message area. Without
    // a wallpaper the column keeps its palette background, as before.
    // Batch 9: a colour / gradient / server-background fill (Appearance)
    // draws like a wallpaper image from a generated texture.
    cui_texture bgTex = chatBackgroundTexture(ui);
    const bool hasWallpaper = !g_fluid.wallpaper.empty() || bgTex != 0;
    cui_box stack{};
    stack.dir = CUI_STACK;
    stack.width = CUI_FILL;
    stack.height = CUI_FILL;
    cui_box_begin(ui, &stack);
    if (bgTex) {
        cui_image_opts bio{};
        bio.width = CUI_FILL;
        bio.height = CUI_FILL;
        cui_image_ex(ui, bgTex, &bio);
    } else if (hasWallpaper) {
        telim::fluid_assets::wallpaper_image(
            ui, g_fluid.wallpaper.c_str(),
            telim::fluid_assets::dark_theme(ui));
    }
    if (g_session.chats().empty()) {
        cui_box col{};
        col.width = CUI_FILL;
        col.height = CUI_FILL;
        col.bg = hasWallpaper ? CUI_RGBA(0x00000000)
                              : fluid::fluid_rgb(pal.chat);
        cui_column_begin(ui, &col);
        telim::fluid_assets::empty_state(
            ui, "no-chat", telim::fluid_assets::dark_theme(ui),
            telim::i18n::rtl(),
            CUI_ICON_MESSAGE_SQUARE, telim::i18n::trc("telim_no_chats_yet"),
            telim::i18n::trc("telim_no_chats_desc"));
        cui_box_end(ui);  // col
        cui_box_end(ui);  // stack
        return;
    }
    const telim::data::Chat &chat = g_session.chats()[g_selected];
    cui_box col{};
    col.width = CUI_FILL;
    col.height = CUI_FILL;
    col.bg = hasWallpaper ? CUI_RGBA(0x00000000)
                          : fluid::fluid_rgb(pal.chat);
    cui_column_begin(ui, &col);

    // Batch 5: the open reply thread / comments replace the chat view
    // (its own header with Back); switching chats closes it.
    if (g_sections.thread.open && g_sections.thread.sourceChatId != chat.id)
        telim::sections::closeThread(g_sections);
    if (g_sections.thread.open) {
        telim::forum::syncThread(g_forum, g_sections);
        telim::sections::Result tr = telim::sections::drawThread(
            ui, g_sections, g_session, g_api, g_mock, g_fluid.dark);
        int64_t tchat = g_sections.thread.chatId != 0 ? g_sections.thread.chatId : chat.id;
        telim::history::HistoryAction &ta = tr.threadAction;
        ta.openThreadMessageId = 0;
        ta.openPinnedList = false;
        ta.unpinBarMessageId = 0;
        executeBatch5Actions(ui, tchat, ta);
        if (ta.menuAction != 0 && ta.contextMenuMessageId != 0) {
            using telim::menu::MenuAction;
            auto act = static_cast<MenuAction>(ta.menuAction);
            if (act == MenuAction::kCopy) {
                for (const auto &m : g_sections.thread.messages)
                    if (m.id == ta.contextMenuMessageId && !m.text.empty()) {
                        cui_set_clipboard_text(ui, m.text.c_str());
                        cui_toast_ex(ui, "Copied", nullptr);
                    }
            } else if (act == MenuAction::kRetractVote) {
                pollVote(ui, tchat, ta.contextMenuMessageId, {});
            } else if (act == MenuAction::kPollResults) {
                telim::polls::openVoters(g_pollVoters, tchat, ta.contextMenuMessageId);
            } else if (act != MenuAction::kReply && act != MenuAction::kSelect) {
                cui_toast_ex(ui, "Open the message in its chat for this action", nullptr);
            }
        }
        if (ta.openMediaMessageId != 0 || ta.downloadMediaMessageId != 0)
            cui_toast_ex(ui, "Open the post in the chat to view its media", nullptr);
        if (!ta.openUrl.empty()) openExternalUrl(ui, ta.openUrl);
        cui_box_end(ui);  // col
        cui_box_end(ui);  // stack
        return;
    }

    // Batch 7: a forum shows its topic list, Saved Messages its
    // sub-chats (unless View as messages); a row opens the thread view.
    g_forum.singlePane = shell.singlePane;
    if (telim::forum::showsTopics(chat) ||
        telim::forum::showsSavedTopics(g_forum, chat, g_session)) {
        const bool topics = telim::forum::showsTopics(chat);
        telim::forum::Action fa =
            topics ? telim::forum::drawTopics(ui, g_forum, chat, g_session, g_api, g_mock,
                                              g_fluid.dark, telim::admin::canManage(chat))
                   : telim::forum::drawSaved(ui, g_forum, chat, g_session, g_api, g_mock,
                                             g_fluid.dark);
        if (fa.back) g_fluid.singleShowChat = false;
        if (fa.manage) telim::admin::openManage(g_admin, chat, g_session, g_api, g_mock);
        if (fa.openTopic != 0)
            telim::forum::openTopic(g_sections, g_forum, chat, fa.openTopic, g_session, g_api,
                                    g_mock);
        if (fa.openSaved != 0 || fa.openTag >= 0)
            telim::forum::openSaved(g_sections, g_forum, chat, fa.openSaved, fa.openTag,
                                    g_session, g_api, g_mock);
        cui_box_end(ui);  // col
        cui_box_end(ui);  // stack
        return;
    }

    // Header (66px): back (single pane), avatar, name/status, actions.
    cui_box hdr{};
    hdr.dir = CUI_ROW;
    hdr.gap = 10;
    hdr.pad_x = 16;
    hdr.height = CUI_PX(66);
    hdr.width = CUI_FILL;
    hdr.align = CUI_ALIGN_CENTER;
    hdr.bg = CUI_COLOR_SURFACE;
    cui_row_begin(ui, &hdr);
    if (shell.singlePane) {
        cui_button_opts bbo{};
        bbo.tooltip = "Back to chats";
        if (telim::fluid_assets::icon_button(
                ui, "chevron-left", CUI_ICON_CHEVRON_LEFT,
                telim::fluid_assets::dark_theme(ui), &bbo))
            g_fluid.singleShowChat = false;
    }
    cui_avatar_opts ao{};
    ao.size = 40;
    ao.status = chat.status == "online" ? "online" : nullptr;
    cui_avatar_ex(ui, chat.title.c_str(), &ao);
    cui_box c2{};
    c2.width = CUI_FILL;
    c2.gap = 0;
    cui_column_begin(ui, &c2);
    text(ui, chat.title.c_str(), CUI_FONT_MEDIUM, 15, CUI_COLOR_FOREGROUND, true, CUI_FILL);
    {
        // Batch 11: the common presence words follow the UI language.
        std::string st = chat.status;
        if (st == "online") st = telim::i18n::tr("lng_status_online");
        else if (st == "last seen recently") st = telim::i18n::tr("lng_status_recently");
        else if (st == "bot") st = telim::i18n::tr("lng_status_bot");
        text(ui, st.c_str(), CUI_FONT_BODY, 12, CUI_COLOR_TEXT_SECONDARY, true, CUI_FILL);
    }
    cui_box_end(ui);
    cui_button_opts bo{};
    // Batch 7: Saved Messages viewed as messages: back to the sub-chats.
    if (telim::forum::isSavedChat(chat, g_session) && g_forum.viewAsMessages) {
        bo.tooltip = "View as chats";
        if (cui_icon_button_ex(ui, CUI_ICON_FOLDER, &bo)) g_forum.viewAsMessages = false;
    }
    // Batch 5: scheduled messages entry, shown only when the chat has
    // scheduled messages (chat.has_scheduled_messages / the loaded list).
    if (chat.hasScheduledMessages || !g_session.scheduledMessages(chat.id).empty()) {
        bo.tooltip = "Scheduled messages";
        if (telim::fluid_assets::icon_button(ui, "clock", CUI_ICON_CLOCK,
                                             telim::fluid_assets::dark_theme(ui), &bo))
            telim::sections::openScheduled(g_sections, chat.id, g_session, g_api, g_mock);
    }
    bo.tooltip = "Search in this chat";
    bo.selected = g_historyState.search.active;
    if (telim::fluid_assets::icon_button(ui, "search", CUI_ICON_SEARCH,
                                         telim::fluid_assets::dark_theme(ui),
                                         &bo)) {
        // Toggle the in-chat search bar (completion tranche). Closing
        // clears the results + highlight; opening keeps the last query.
        g_historyState.search.active = !g_historyState.search.active;
        if (!g_historyState.search.active) {
            g_historyState.search = telim::completion::ChatSearchState{};
            g_historyState.highlightMessageId = 0;
            g_historyState.jumpToMessageId = 0;
        }
    }
    bo.selected = false;  // only the search button shows the open state
    bo.tooltip = "Voice call";
    if (telim::fluid_assets::icon_button(ui, "phone", CUI_ICON_PHONE,
                                         telim::fluid_assets::dark_theme(ui),
                                         &bo))
        startCallFromChat(ui, chat.id, false);
    bo.tooltip = "Video call";
    if (telim::fluid_assets::icon_button(ui, "video", CUI_ICON_VIDEO,
                                         telim::fluid_assets::dark_theme(ui),
                                         &bo))
        startCallFromChat(ui, chat.id, true);
    // P2 media: open the chat's active stories. Live mode asks TDLib
    // for the active list first (the response lands in the Session);
    // mock mode opens the seeded stories directly.
    bo.tooltip = "Stories";
    if (telim::fluid_assets::icon_button(ui, "image", CUI_ICON_IMAGE,
                                         telim::fluid_assets::dark_theme(ui),
                                         &bo)) {
        if (!g_mock) g_api.stories().getChatActiveStories(chat.id);
        openStoriesForChat(chat.id);
    }
    bo.tooltip = "Toggle info panel";
    bo.selected = g_fluid.inspectorOpen;
    if (telim::fluid_assets::icon_button(ui, "panel-left", CUI_ICON_PANEL_LEFT,
                                         telim::fluid_assets::dark_theme(ui),
                                         &bo)) {
        toggleInspector();
        if (shell.inspector == InspectorMode::Overlay) {
            if (g_fluid.inspectorOpen)
                cui_popover_open(ui, "inspector-popover");
            else
                cui_popover_close(ui, "inspector-popover");
        }
    }
    // Overlay inspector (below 1180px): a popover anchored to the panel
    // button, 306px wide, on top of the chat area.
    if (shell.inspector == InspectorMode::Overlay) {
        if (!cui_popover_is_open(ui, "inspector-popover") && g_fluid.inspectorOpen) {
            // The popover was dismissed (Esc / outside click): sync state.
            g_fluid.inspectorOpen = false;
            g_fluid.save();
        } else if (g_fluid.inspectorOpen) {
            cui_popover_opts po{};
            po.placement = CUI_PLACE_LEFT_START;
            po.width = 306;
            po.pad = 0;
            po.gap = 0;
            if (cui_popover_begin(ui, "inspector-popover", &po)) {
                fluid::FluidInspectorData d = buildInspectorData(ui, chat);
                // A popover sizes to its content: give the panel's own
                // scroll area an explicit height (batch 4).
                d.scrollHeight = std::max(240.0f, cui_viewport_size(ui).y - 190.0f);
                if (fluid::fluid_draw_inspector(ui, d, g_fluid.inspectorTab)) {
                    g_fluid.inspectorOpen = false;
                    g_fluid.save();
                    cui_popover_close(ui, "inspector-popover");
                }
                handleInspectorClicks(ui, d, chat);
                cui_popover_end(ui);
            }
        }
    }
    // Overflow menu: only actions that are real. Mute now has a
    // backend (ApiWrap::setChatMute, added this tranche).
    cui_menu_opts mo{};
    mo.icon_only = true;
    mo.width = 220;
    if (cui_menu_begin(ui, "More actions", &mo)) {
        cui_menu_item_opts io{};
        if (cui_menu_item_ex(ui, g_fluid.inspectorOpen ? "Close info panel" : "Open info panel", &io))
            toggleInspector();
        // Batch 5: polls, scheduled and pinned sections.
        if (telim::composer::availability(telim::history::rightsFor(chat),
                                          (double)std::time(nullptr)).canType() &&
            chat.kind != "Saved" && cui_menu_item_ex(ui, "Create poll", &io))
            telim::polls::openCreate(g_pollCreate, chat.id, 0);
        if (cui_menu_item_ex(ui, "Scheduled messages", &io))
            telim::sections::openScheduled(g_sections, chat.id, g_session, g_api, g_mock);
        if ((g_historyState.pinnedMessageId != 0 || !g_historyState.pinnedIds.empty()) &&
            cui_menu_item_ex(ui, "Pinned messages", &io)) {
            telim::history::HistoryAction pa;
            pa.openPinnedList = true;
            executeBatch5Actions(ui, chat.id, pa);
        }
        cui_menu_separator(ui);
        if (cui_menu_item_ex(ui, "Mark as read", &io)) {
            if (!g_mock && chat.id != 0 && !chat.messages.empty())
                g_api.viewMessages(chat.id, {chat.messages.back().id}, true);
            if (telim::data::Chat *sel = g_session.chat(chat.id)) sel->unread = 0;
        }
        cui_menu_separator(ui);
        bool muted = chat.mute == telim::data::Chat::Mute::Muted;
        if (cui_menu_item_ex(ui, muted ? "Unmute notifications"
                                       : "Mute notifications",
                             &io)) {
            if (g_mock) {
                cui_toast_ex(ui, "Muting needs a live connection", nullptr);
            } else {
                g_api.setChatMute(chat.id, muted ? 0 : -1);
                if (telim::data::Chat *sel = g_session.chat(chat.id))
                    sel->mute = muted ? telim::data::Chat::Mute::Unmuted
                                      : telim::data::Chat::Mute::Muted;
            }
        }
        cui_menu_end(ui);
    }
    cui_box_end(ui);  // hdr
    cui_separator(ui);

    // Secret-chat banner (Completion B): the encryption state comes
    // from the TDLib secretChat record only — "end-to-end encrypted"
    // is shown ONLY when the state is Ready. Pending shows the wait,
    // Closed shows closed, and a missing record shows unknown. Never
    // faked.
    if (chat.isSecret()) {
        const telim::data::SecretChat *sc =
            g_session.secretChat(chat.secretChatId);
        std::string label =
            sc ? telim::data::secretChatEncryptionLabel(*sc)
               : "Secret chat — encryption state unknown";
        if (sc && sc->state == telim::data::SecretChatState::Ready) {
            std::string fp = telim::data::secretChatKeyFingerprint(*sc);
            if (!fp.empty()) label += "  ·  key " + fp + "…";
        }
        cui_box strip{};
        strip.width = CUI_FILL;
        strip.height = CUI_PX(28);
        strip.bg = CUI_COLOR_SURFACE;
        strip.pad_x = 16;
        strip.align = CUI_ALIGN_CENTER;
        cui_row_begin(ui, &strip);
        text(ui, label.c_str(), CUI_FONT_BODY, 12,
             CUI_COLOR_TEXT_SECONDARY, false, CUI_FILL);
        cui_box_end(ui);
    }

    // Batch 6: join requests bar for admins (Requests screen on click).
    if (telim::admin::drawRequestsBar(ui, g_admin, chat, g_session))
        telim::admin::openManage(g_admin, chat, g_session, g_api, g_mock,
                                 telim::admin::Screen::Requests);

    // Messages + composer (history/ module). The header above stays
    // here; the list, pinned bar, bubbles, keyboards and composer are
    // drawn by drawHistory, which returns the actions for main.cpp.
    // Mock dev override (TELIM_DEBUG_PINNED=1): pin the first message
    // so the pinned bar renders in mock mode — the live path fills it
    // from getChatPinnedMessage instead.
    if (g_mock && std::getenv("TELIM_DEBUG_PINNED") &&
        std::string(std::getenv("TELIM_DEBUG_PINNED")) == "1" &&
        g_historyState.pinnedRequestedForChat != chat.id &&
        !chat.messages.empty()) {
        g_historyState.pinnedRequestedForChat = chat.id;
        g_historyState.pinnedMessageId = chat.messages.front().id;
        g_historyState.pinnedText = chat.messages.front().text;
        // Boxes-A: the mock pin also flips the message's own pinned
        // flag (as the live updateMessageIsPinned path does), so the
        // message menu offers "Unpin message" for it.
        g_session.applyMessageIsPinned(chat.id, chat.messages.front().id,
                                       true);
    }
    // Batch 2 mock: the Weekend Club pin is an old message outside the
    // loaded window, so the strip exercises the load-around jump.
    if (g_mock && chat.id == kMockWeekendClub &&
        g_historyState.pinnedRequestedForChat != chat.id) {
        g_historyState.pinnedRequestedForChat = chat.id;
        g_historyState.pinnedMessageId = kMockPinnedId;
        g_historyState.pinnedText = "Barcelona weekend · itinerary & tickets";
        g_historyState.pinnedBarDismissed = false;
        // Batch 5: two pins (the checklist and the itinerary); the bar
        // starts on the itinerary and cycles.
        telim::history::setPinnedList(
            g_historyState, {598, kMockPinnedId},
            {"[Checklist] Packing list", "Barcelona weekend · itinerary & tickets"});
    }
    g_historyState.connected =
        !g_mock && g_td.authState() == AuthState::Ready;
    g_historyState.gifTab = &g_gifTab;
    // Batch 8: the picker popover anchors to the composer's emoji button.
    if (!g_historyState.pickerPopover)
        g_historyState.pickerPopover = [](cui_ctx *pui, bool toggled) {
            if (g_historyState.pickerOpen) {  // older triggers open the popover
                g_historyState.pickerOpen = false;
                g_stickers.openRequest = true;
                using PT = telim::chathelpers::PickerTab;
                PT t = g_historyState.picker.tab;
                g_stickers.tab = t == PT::Gifs ? telim::stickers::Tab::Gifs
                                 : t == PT::Emoji ? telim::stickers::Tab::Emoji
                                                  : telim::stickers::Tab::Stickers;
            }
            telim::stickers::drawPopover(pui, g_stickers, g_session, g_api, g_selectedChatId,
                                         g_mock, toggled);
            g_historyState.pickerPopoverOpen = g_stickers.open;
        };
    telim::stickers::beginFrame(g_stickers);
    if (g_mock) telim::stickers::ensureLoaded(g_stickers, g_session, g_api, true);
    if (!g_historyState.customEmojiTexture)
        g_historyState.customEmojiTexture = [](cui_ctx *cui, int64_t id) {
            return telim::stickers::customEmojiTexture(cui, g_stickers, g_api, id, g_mock);
        };
    // TELIM_DEBUG_HISTORY_CORE: drive the view a few frames in, once
    // the list has a size.
    // CUI only redraws on input, so the driver asks for its own frames.
    if (!g_debugHistoryCore.empty() && g_debugHistoryFrames < 5)
        cui_request_redraw(ui);
    if (!g_debugHistoryCore.empty() && ++g_debugHistoryFrames == 5) {
        namespace hl = telim::history_list;
        if (g_debugHistoryCore == "select") {
            std::vector<int64_t> order;
            for (const auto &m : chat.messages) order.push_back(m.id);
            size_t n = order.size();
            if (n >= 5) {
                hl::selectionClick(g_historyState.selection, order, order[n - 5], false);
                hl::selectionClick(g_historyState.selection, order, order[n - 3], true);
            }
        } else if (g_debugHistoryCore == "jump") {
            hl::requestJump(g_historyState.jump, g_historyState.pinnedMessageId,
                            cui_time(ui));
        } else if (g_debugHistoryCore == "top") {
            g_historyState.view.anchor = hl::ScrollAnchor{};
            g_historyState.view.anchor.stickToBottom = false;
            if (!g_historyState.view.list.keys().empty())
                g_historyState.view.anchor.key = g_historyState.view.list.keys().front();
        }
    }
    if (g_mock) applyComposerDebug(ui, chat);
    pumpVoiceRecorder(ui);
    batch10BeforeHistory(ui, chat);
    telim::history::HistoryAction action = telim::history::drawHistory(
        ui, g_session, chat.id, g_historyState, g_api);
    batch10AfterHistory(ui, chat, action);
    executeHistoryCoreActions(ui, chat.id, action);
    executeComposerActions(ui, chat, action);
    // Batch 8: picker choices. Emoji go into the draft; stickers / GIFs
    // are sent (with the reply, if any).
    {
        bool sent = false;
        for (const telim::stickers::Choice &c : g_stickers.choices) {
            if (c.kind == telim::stickers::Choice::Kind::Emoji) {
                size_t len = std::strlen(g_historyState.draftBuf);
                if (len + c.emoji.size() < sizeof g_historyState.draftBuf) {
                    std::strcat(g_historyState.draftBuf, c.emoji.c_str());
                    if (g_historyState.editingMessageId == 0)
                        telim::history::saveDraftFromState(g_session, chat.id, g_historyState);
                }
            } else {
                sent = true;
            }
        }
        telim::stickers::sendChoices(ui, g_stickers, g_session, g_api, chat.id,
                                     g_historyState.replyToId, g_mock);
        if (sent) g_historyState.replyToId = 0;
        // Custom emoji in the visible chat: batch-request what's missing.
        if (!g_mock) {
            std::vector<int64_t> ids;
            const auto &msgs = chat.messages;
            size_t from = msgs.size() > 80 ? msgs.size() - 80 : 0;
            for (size_t i = from; i < msgs.size(); i++)
                for (const telim::data::TextEntity &e : msgs[i].entities)
                    if (e.customEmojiId) ids.push_back(e.customEmojiId);
            if (!ids.empty()) telim::stickers::requestCustomEmoji(g_stickers, ids, g_api, false);
        }
        if (g_stickers.anyAnimated) cui_request_redraw(ui);
    }
    executeBatch5Actions(ui, chat.id, action);
    // GIF tab live drive (completion tranche): resolve the GIF search
    // bot once (option -> searchPublicChat), then issue debounced
    // inline queries for the picker search text. Mock mode seeds rows
    // directly and never issues a request. Boxes-A: the saved GIFs
    // (getSavedAnimations) are requested once per picker open in live
    // mode; mock mode reads the seeded Session list.
    if (g_historyState.pickerOpen &&
        g_historyState.picker.tab == telim::chathelpers::PickerTab::Gifs) {
        if (g_mock) {
            telim::completion::seedMockGifResults(g_gifTab);
        } else {
            if (!g_gifTab.savedRequested) {
                g_gifTab.savedRequested = true;
                g_gifTab.savedPendingExtra = g_api.requestSavedAnimations();
            }
            if (g_gifTab.botUsername.empty())
                g_gifTab.botUsername = g_session.optionString(
                    "animation_search_bot_username");
            if (g_gifTab.botUserId == 0 && !g_gifTab.botUsername.empty() &&
                g_gifBotRequestExtra == 0) {
                telim::Json req = telim::Json::makeObj();
                req.set("@type", telim::Json::makeStr("searchPublicChat"));
                req.set("username",
                        telim::Json::makeStr(g_gifTab.botUsername));
                g_gifBotRequestExtra = g_api.client().send(req);
            }
            std::string q = g_historyState.picker.search;
            int64_t nowMs = (int64_t)std::chrono::duration_cast<
                                std::chrono::milliseconds>(
                                std::chrono::system_clock::now()
                                    .time_since_epoch())
                                .count();
            if (telim::completion::gifSearchNeedsRequest(g_gifTab, q,
                                                         nowMs)) {
                telim::Json req =
                    telim::completion::buildGifSearchRequest(g_gifTab, q, "");
                if (!req.isObject() || req.tdType().empty()) {
                    // Unresolved bot: no request (gifSearchNeedsRequest
                    // already guards this; defensive only).
                } else {
                    g_gifTab.query.query = q;
                    g_gifTab.query.chatId = chat.id;
                    g_gifTab.query.loading = true;
                    g_gifTab.pendingExtra = g_api.client().send(req);
                }
            }
        }
    }
    // Composer send-options menu (completion tranche): silent send,
    // schedule (opens the date picker with the draft), send-when-online.
    if (action.sendMenuAction != 0) {
        using telim::menu::MenuAction;
        auto sendAct = static_cast<MenuAction>(action.sendMenuAction);
        if (sendAct == MenuAction::kSendSilent) {
            if (g_historyState.draftBuf[0] != '\0') {
                telim::SendOptions opts;
                opts.disableNotification = true;
                sendTextOrMock(chat.id, g_historyState.draftBuf,
                               g_historyState.replyToId, opts);
                telim::history::clearDraftForChat(g_session, chat.id,
                                                  g_historyState);
                g_historyState.replyToId = 0;
            }
        } else if (sendAct == MenuAction::kSendWhenOnline) {
            if (g_historyState.draftBuf[0] != '\0') {
                telim::SendOptions opts;
                opts.sendWhenOnline = true;
                sendTextOrMock(chat.id, g_historyState.draftBuf,
                               g_historyState.replyToId, opts);
                telim::history::clearDraftForChat(g_session, chat.id,
                                                  g_historyState);
                g_historyState.replyToId = 0;
            }
        } else if (sendAct == MenuAction::kSchedule) {
            if (g_historyState.draftBuf[0] != '\0') {
                g_schedulePicker =
                    telim::completion::SchedulePickerState{};
                g_schedulePicker.open = true;
                g_schedulePicker.chatId = chat.id;
                g_schedulePicker.text = g_historyState.draftBuf;
                g_schedulePicker.replyToId = g_historyState.replyToId;
            } else {
                cui_toast_ex(ui, "Type a message to schedule", nullptr);
            }
        }
    }
    // Attach button: open the send-files box for this chat.
    if (action.attachRequested) {
        g_sendFiles = telim::completion::SendFilesState{};
        g_sendFiles.open = true;
        g_sendFiles.chatId = chat.id;
        g_sendFiles.replyToId = g_historyState.replyToId;
    }
    // GIF-tab pick: send the inline result (live) or a local echo
    // (mock — the GIF itself cannot be produced offline).
    if (action.gifChosen) {
        if (!g_mock) {
            telim::Json req =
                telim::inline_bots::buildSendInlineQueryResultMessage(
                    chat.id, action.gifQueryId, action.gifResultId, false);
            (void)g_api.client().send(req);
        } else {
            telim::data::Message m;
            m.id = nextMockMsgId();
            m.text = "GIF";
            m.mine = true;
            m.date = (int64_t)std::time(nullptr);
            m.status = telim::data::Message::Status::Sent;
            g_session.addMessage(chat.id, m);
        }
    }
    // Boxes-A: per-sticker cell pick / saved-GIF pick. Live: send by
    // file id via ApiWrap. Mock: a local echo row (the sticker/GIF
    // itself cannot be produced offline).
    if (action.stickerChosen) {
        if (!g_mock) {
            g_api.sendSticker(chat.id, (int32_t)action.stickerFileId,
                              action.stickerEmoji);
        } else {
            telim::data::Message m;
            m.id = nextMockMsgId();
            m.text = action.stickerEmoji.empty()
                         ? "[Sticker]"
                         : action.stickerEmoji;
            m.mine = true;
            m.date = (int64_t)std::time(nullptr);
            m.status = telim::data::Message::Status::Sent;
            g_session.addMessage(chat.id, m);
            cui_toast_ex(ui, "Sticker sent (mock)", nullptr);
        }
    }
    if (action.savedGifChosen) {
        if (!g_mock) {
            g_api.sendAnimation(chat.id, action.savedGifFileId);
        } else {
            telim::data::Message m;
            m.id = nextMockMsgId();
            m.text = "GIF";
            m.mine = true;
            m.date = (int64_t)std::time(nullptr);
            m.status = telim::data::Message::Status::Sent;
            g_session.addMessage(chat.id, m);
            cui_toast_ex(ui, "GIF sent (mock)", nullptr);
        }
    }
    if (!action.sendText.empty()) {
        if (action.sendIsEdit) {
            if (!g_mock) {
                // Batch 2: media messages edit their caption.
                if (action.sendIsCaptionEdit)
                    g_api.editMessageCaption(chat.id, action.sendEditMessageId,
                                             action.sendText);
                else
                    g_api.editMessageText(chat.id, action.sendEditMessageId,
                                          action.sendText);
            } else if (telim::data::Chat *c = g_session.chat(chat.id)) {
                for (telim::data::Message &m : c->messages)
                    if (m.id == action.sendEditMessageId) {
                        if (action.sendIsCaptionEdit) {
                            m.media.caption = action.sendText;
                        } else {
                            m.text = action.sendText;
                        }
                        m.edited = true;
                    }
            }
        } else {
            sendTextOrMock(chat.id, action.sendText, action.sendReplyToId);
        }
    }
    if (action.retryMessageId != 0) {
        // No resend API exists: retry sends the failed text again as a
        // new message (the failed echo stays, marked Failed).
        const telim::data::Message *m = nullptr;
        if (const telim::data::Chat *c = g_session.chat(chat.id))
            m = telim::history::findMessageInWindow(*c,
                                                    action.retryMessageId);
        if (m) sendTextOrMock(chat.id, m->text, 0);
    }
    // P2 media actions: open the viewer, play a voice/audio message,
    // or start a download for a not-yet-downloaded file.
    auto findActionMessage = [&](int64_t id) -> const telim::data::Message * {
        if (const telim::data::Chat *c = g_session.chat(chat.id))
            return telim::history::findMessageInWindow(*c, id);
        return nullptr;
    };
    if (action.openMediaMessageId != 0) {
        if (const telim::data::Message *m =
                findActionMessage(action.openMediaMessageId))
            openViewerForMessage(*m);
    }
    if (action.playVoiceMessageId != 0) {
        if (const telim::data::Message *m =
                findActionMessage(action.playVoiceMessageId))
            playVoiceMessage(*m);
    }
    if (action.downloadMediaMessageId != 0) {
        if (const telim::data::Message *m =
                findActionMessage(action.downloadMediaMessageId))
            downloadMessageMedia(*m);
    }
    if (action.menuAction != 0 && action.contextMenuMessageId != 0)
        executeMessageMenuAction(ui, action.menuAction, chat.id,
                                 action.contextMenuMessageId);
    if (action.keyboardAction.pressed)
        executeKeyboardAction(ui, action.keyboardAction, chat.id,
                              action.keyboardMessageId);
    // P2 media: player bar above the composer, and the PiP panel
    // (in-window, keeps playing while browsing) above it.
    telim::ui::mediaviewer::drawPipPanel(ui, g_viewer, g_audio);
    telim::ui::playerbar::drawPlayerBar(ui, g_playerBar, g_audio);
    cui_box_end(ui);  // col
    cui_box_end(ui);  // stack (wallpaper)
}

// ------------------------------------------------------- inspector (docked)
void draw_inspector_column(cui_ctx *ui) {
    cui_box col{};
    col.width = CUI_FILL;
    col.height = CUI_FILL;
    col.bg = CUI_COLOR_SURFACE;
    cui_column_begin(ui, &col);
    if (g_session.chats().empty()) {
        fluid::FluidInspectorData d;
        if (fluid::fluid_draw_inspector(ui, d, g_fluid.inspectorTab))
            toggleInspector();
    } else {
        const telim::data::Chat &chat = g_session.chats()[g_selected];
        fluid::FluidInspectorData d = buildInspectorData(ui, chat);
        if (fluid::fluid_draw_inspector(ui, d, g_fluid.inspectorTab))
            toggleInspector();
        handleInspectorClicks(ui, d, chat);
    }
    cui_box_end(ui);
}

// ------------------------------------------------------------- Fluid shell
void syncSplitRatios(float viewportW, const FluidShell &shell) {
    if (std::fabs(viewportW - g_lastViewportW) < 1.0f) return;
    g_lastViewportW = viewportW;
    float avail = viewportW - shell.railW;
    if (avail <= 0) return;
    // Re-derive ratios from the token widths on resize (design:
    // "clamp widths first" on resize); user drags persist otherwise.
    float listW = fluid::fluid_list_width(viewportW);
    g_fluid.listRatio = clampf(listW / avail, 260 / avail, 420 / avail);
    float rest = avail - listW;
    if (shell.inspector == InspectorMode::Docked && rest > 0)
        g_fluid.chatRatio = clampf((rest - 306) / rest, 420 / rest, (rest - 260) / rest);
}

void draw_chat_layout(cui_ctx *ui, const FluidShell &shell) {
    cui_box body{};
    body.dir = CUI_ROW;
    body.width = CUI_FILL;
    body.height = CUI_FILL;
    cui_row_begin(ui, &body);
    if (shell.railW > 0) draw_rail(ui, shell);
    if (shell.singlePane) {
        if (g_fluid.singleShowChat && !g_session.chats().empty())
            draw_chat_view(ui, shell);
        else
            draw_chat_list(ui, shell);
    } else {
        cui_split_opts sp{};
        sp.min_first = 260;
        sp.min_second = 420;
        cui_split_begin(ui, "fluid-list", &g_fluid.listRatio, &sp);
        draw_chat_list(ui, shell);
        cui_split_next(ui);
        if (shell.inspector == InspectorMode::Docked) {
            cui_split_opts sp2{};
            sp2.min_first = 420;
            sp2.min_second = 260;
            cui_split_begin(ui, "fluid-chat", &g_fluid.chatRatio, &sp2);
            draw_chat_view(ui, shell);
            cui_split_next(ui);
            draw_inspector_column(ui);
            cui_split_end(ui);
        } else {
            draw_chat_view(ui, shell);
        }
        cui_split_end(ui);
    }
    cui_box_end(ui);  // body

    // Persist split ratios when the user drags them.
    if (std::fabs(g_fluid.listRatio - g_savedListRatio) > 0.005f ||
        std::fabs(g_fluid.chatRatio - g_savedChatRatio) > 0.005f) {
        g_savedListRatio = g_fluid.listRatio;
        g_savedChatRatio = g_fluid.chatRatio;
        g_fluid.save();
    }

    // Modal overlays (PeerListBox flows, delete confirm) render last,
    // on top of the layout, in both panes.
    drawOverlayBoxes(ui);
}

// ------------------------------------------------------- login / setup screens
void draw_centered_card(cui_ctx *ui, const char *heading, const char *sub) {
    cui_box row{};
    row.dir = CUI_ROW;
    row.width = CUI_FILL;
    row.height = CUI_FILL;
    cui_row_begin(ui, &row);
    cui_spacer(ui);
    cui_box card{};
    card.width = CUI_PX(440);
    card.gap = 12;
    card.pad = 24;
    cui_column_begin(ui, &card);
    cui_heading(ui, heading, 2);
    if (sub) text(ui, sub, CUI_FONT_BODY, 13, CUI_COLOR_TEXT_SECONDARY, false, CUI_FILL);
    // The caller adds fields/buttons, then ends the column and row.
}

void draw_card_end(cui_ctx *ui) {
    cui_box_end(ui);  // card column
    cui_spacer(ui);
    cui_box_end(ui);  // row
}

void draw_error(cui_ctx *ui) {
    std::string err = g_td.lastError();
    if (!err.empty())
        text(ui, err.c_str(), CUI_FONT_BODY, 13, CUI_COLOR_DANGER, false, CUI_FILL);
}

bool draw_button(cui_ctx *ui, const char *label, bool primary) {
    cui_button_opts bo{};
    bo.full_width = true;
    if (primary) bo.variant = CUI_BUTTON_PRIMARY;
    return cui_button_ex(ui, label, &bo);
}

void draw_setup(cui_ctx *ui) {
    draw_centered_card(ui, "Set up Telegram login",
                       "Telim needs your own Telegram api_id and api_hash to log in. "
                       "Get them free at my.telegram.org (takes a minute), then either "
                       "set TELIM_API_ID and TELIM_API_HASH in the environment, or write "
                       "them to ~/.config/telim/api.env as TELIM_API_ID=... and "
                       "TELIM_API_HASH=... — never share them with anyone.");
    if (draw_button(ui, "Retry", true)) g_startAttempted = false;
    if (draw_button(ui, "Continue with mock data", false)) g_mock = true;
    draw_card_end(ui);
}

// QR-first login screens (intro/ note). The welcome screen goes to the QR
// screen; phone is the fallback. The code screen has four variants driven
// by CodeInfo.typeShort: TelegramMessage (resend link), Sms (call
// countdown), Fragment (Next opens the URL), Email (masked pattern).
// There is no per-step loading spinner in tdesktop — only the connection
// state and the QR "preparing" text — so none is invented here.

void draw_welcome(cui_ctx *ui) {
    draw_centered_card(ui, "Telim",
                       "Log in to Telegram to access your chats.");
    if (draw_button(ui, "Start Messaging", true)) {
        g_welcomeDone = true;
        if (!g_qrRequested) {
            g_qrRequested = true;
            g_td.requestQrCode();
        }
    }
    if (draw_button(ui, "Log in by phone number", false)) {
        g_welcomeDone = true;
        g_phoneChosen = true;
    }
    draw_card_end(ui);
}

void draw_qr_screen(cui_ctx *ui, const std::string &link) {
    draw_centered_card(ui, "Scan From Mobile Telegram",
                       "Open Telegram on your phone, go to Settings → Devices → "
                       "Link Desktop Device, and point your phone at the code.");
    if (link.empty()) {
        text(ui, "Preparing your QR code…", CUI_FONT_BODY, 13,
             CUI_COLOR_TEXT_SECONDARY, false, CUI_FILL);
    } else {
        if (link != g_qrMatrixLink) {
            g_qrMatrixLink = link;
            if (!telim::qr::encode(link, telim::qr::Level::M, g_qrMatrix)) {
                g_qrMatrix = telim::qr::Matrix{};
                text(ui, "Could not build the QR code for this link.",
                     CUI_FONT_BODY, 13, CUI_COLOR_DANGER, false, CUI_FILL);
            }
        }
        if (g_qrMatrix.size > 0) {
            cui_box row{};
            row.dir = CUI_ROW;
            row.width = CUI_FILL;
            row.align = CUI_ALIGN_CENTER;
            cui_row_begin(ui, &row);
            cui_spacer(ui);
            telim::kit::qrImage(ui, g_qrMatrix, link, 180, g_qrCache);
            cui_spacer(ui);
            cui_box_end(ui);
        }
        text(ui, "1. Open Telegram on your phone", CUI_FONT_BODY, 13,
             CUI_COLOR_FOREGROUND, false, CUI_FILL);
        text(ui, "2. Go to Settings → Devices → Link Desktop Device",
             CUI_FONT_BODY, 13, CUI_COLOR_FOREGROUND, false, CUI_FILL);
        text(ui, "3. Point your phone at the code", CUI_FONT_BODY, 13,
             CUI_COLOR_FOREGROUND, false, CUI_FILL);
        text(ui, "Waiting for your phone to confirm…", CUI_FONT_BODY, 13,
             CUI_COLOR_TEXT_SECONDARY, false, CUI_FILL);
    }
    // No passkey link: the platform WebAuthn ceremony does not exist yet
    // (P3), so the link stays hidden exactly as tdesktop hides it when
    // unsupported (intro_qr.cpp:375).
    if (draw_button(ui, "Log in by phone number", false)) {
        g_phoneChosen = true;
        if (g_td.authState() == AuthState::WaitOtherDevice) {
            // TDLib 1.8.71 cannot go QR -> phone in-session: reset the
            // (still unauthorized) auth state and start over at the
            // phone screen. See TdClient::resetAuth().
            g_qrRequested = false;
            g_qrMatrixLink.clear();
            g_td.resetAuth(g_creds);
        }
    }
    draw_card_end(ui);
}

void draw_phone_screen(cui_ctx *ui) {
    draw_centered_card(ui, "Your Phone Number",
                       "Enter your phone number with its country code.");
    // Country picker (static public dial-code data, see kCountries).
    cui_menu_opts mo{};
    mo.width = 300;
    if (cui_menu_begin(ui, g_countryName, &mo)) {
        for (const Country &c : kCountries) {
            cui_menu_item_opts io{};
            if (cui_menu_item_ex(ui, (std::string(c.name) + "  " + c.code).c_str(), &io)) {
                std::snprintf(g_countryName, sizeof g_countryName, "%s", c.name);
                std::snprintf(g_countryCode, sizeof g_countryCode, "%s", c.code);
            }
        }
        cui_menu_end(ui);
    }
    cui_box row{};
    row.dir = CUI_ROW;
    row.gap = 8;
    row.width = CUI_FILL;
    cui_row_begin(ui, &row);
    telim::kit::FieldOpts co{};
    co.placeholder = "+1";
    co.autofocus = false;
    telim::kit::field(ui, "country-code", g_countryCode, sizeof g_countryCode, co);
    telim::kit::FieldOpts po{};
    po.placeholder = "555 123 4567";
    po.autofocus = true;
    int ev = telim::kit::field(ui, "phone", g_phone, sizeof g_phone, po);
    cui_box_end(ui);
    std::string err = g_td.lastError();
    bool clicked = draw_button(ui, "Continue", true);
    bool go = (ev & CUI_SUBMITTED) || clicked;
    if (go) {
        std::string digits;
        for (char c : std::string(g_phone))
            if (c >= '0' && c <= '9') digits += c;
        if (digits.size() <= 1) {
            err = "Enter a valid phone number.";
        } else {
            std::string full = std::string(g_countryCode) + digits;
            if (g_td.authState() == AuthState::WaitOtherDevice) {
                // Same QR -> phone reset as the QR screen's link.
                g_qrRequested = false;
                g_qrMatrixLink.clear();
                std::snprintf(g_pendingPhone, sizeof g_pendingPhone, "%s", full.c_str());
                g_phonePending = true;
                g_td.resetAuth(g_creds);
            } else {
                g_td.sendPhoneNumber(full);
            }
        }
    }
    if (draw_button(ui, "Log in with QR code", false)) {
        g_phoneChosen = false;
        if (!g_qrRequested) {
            g_qrRequested = true;
            g_td.requestQrCode();
        }
    }
    if (!err.empty()) draw_error(ui);
    draw_card_end(ui);
}

void draw_code_screen(cui_ctx *ui, const telim::CodeInfo &info, bool emailCode) {
    int length = info.length > 0 ? info.length : 5;
    if (length != g_codeLength) {
        g_codeLength = length;
        g_code[0] = '\0';
        g_codeDeadline = 0;
        g_callTriggered = false;
        g_codeSubmitted = false;
        g_codeError[0] = '\0';
    }
    bool fragment = info.typeShort == "Fragment";
    std::string title = fragment ? "Fragment"
                        : info.phoneNumber.empty() ? "Enter the code" : info.phoneNumber;
    std::string desc;
    if (emailCode) {
        desc = "We sent the code to " +
               (info.emailPattern.empty() ? "your email address" : info.emailPattern) + ".";
    } else if (info.typeShort == "TelegramMessage") {
        desc = "We sent the code to your Telegram account.";
    } else if (info.typeShort == "Sms") {
        desc = "We sent the code by SMS to " +
               (info.phoneNumber.empty() ? "your phone" : info.phoneNumber) + ".";
    } else if (info.typeShort == "Call") {
        desc = "Telegram is calling you now.";
    } else if (fragment) {
        desc = "Open the Fragment link to confirm this login, then enter the code below.";
    } else {
        desc = "Telegram sent a login code to your account.";
    }
    draw_centered_card(ui, title.c_str(), desc.c_str());
    int ev = telim::kit::codeInput(ui, "login-code", g_code, sizeof g_code,
                                   length, true, g_codeError);
    bool complete = (ev & telim::kit::KitCodeComplete) != 0;
    bool submitted = (ev & telim::kit::KitCodeSubmitted) != 0;
    if ((complete || submitted) && !g_codeSubmitted && g_code[0] != '\0') {
        g_codeSubmitted = true;
        if (emailCode)
            g_td.checkEmailCode(g_code);
        else
            g_td.checkCode(g_code);
    }
    // SMS + call countdown: "Telegram will call you in M:SS", then
    // "Calling…" and a resend triggers the voice call (intro_code.cpp:301).
    if (info.typeShort == "Sms" && info.nextType == "Call" && info.timeout > 0) {
        int64_t now = (int64_t)std::time(nullptr);
        if (g_codeDeadline == 0) g_codeDeadline = now + info.timeout;
        int64_t left = g_codeDeadline - now;
        if (left > 0) {
            char buf[64];
            std::snprintf(buf, sizeof buf, "Telegram will call you in %lld:%02lld",
                          (long long)(left / 60), (long long)(left % 60));
            text(ui, buf, CUI_FONT_BODY, 13, CUI_COLOR_TEXT_SECONDARY, false, CUI_FILL);
        } else if (!g_callTriggered) {
            g_callTriggered = true;
            g_td.resendCode();
            text(ui, "Calling…", CUI_FONT_BODY, 13, CUI_COLOR_TEXT_SECONDARY, false,
                 CUI_FILL);
        } else {
            text(ui, "Calling…", CUI_FONT_BODY, 13, CUI_COLOR_TEXT_SECONDARY, false,
                 CUI_FILL);
        }
    }
    if (fragment && !info.fragmentUrl.empty()) {
        if (draw_button(ui, "Open Fragment", true))
            cui_app_open_url(info.fragmentUrl.c_str());
    }
    if (info.typeShort == "TelegramMessage") {
        if (draw_button(ui, "Didn't get the code?", false)) {
            g_td.resendCode();
            cui_toast_ex(ui, "Code re-sent", nullptr);
        }
    }
    // Back: TDLib has no cancelAuthenticationCode (verified absent from
    // td_api.tl), so leaving just navigates locally — the code stays
    // valid server-side.
    if (draw_button(ui, "Back to phone number", false)) {
        g_phoneChosen = true;
        g_code[0] = '\0';
        g_codeSubmitted = false;
        g_codeError[0] = '\0';
    }
    draw_card_end(ui);
}

void draw_email_screen(cui_ctx *ui) {
    draw_centered_card(ui, "Log in by email",
                       "Enter the email address for this account.");
    telim::kit::FieldOpts eo{};
    eo.placeholder = "you@example.com";
    eo.autofocus = true;
    int ev = telim::kit::field(ui, "email", g_email, sizeof g_email, eo);
    bool clicked = draw_button(ui, "Continue", true);
    if (((ev & CUI_SUBMITTED) || clicked) && g_email[0] != '\0')
        g_td.setEmailAddress(g_email);
    std::string err = g_td.lastError();
    if (!err.empty()) draw_error(ui);
    draw_card_end(ui);
}

void draw_password_screen(cui_ctx *ui) {
    draw_centered_card(ui, "Two-step verification",
                       "This account has two-step verification enabled.");
    if (!g_passwordRecoveryMode) {
        text(ui, "Enter your Telegram password.", CUI_FONT_BODY, 13,
             CUI_COLOR_TEXT_SECONDARY, false, CUI_FILL);
        // Password hint (Completion B): authorizationStateWaitPassword
        // carries password_hint (td_api.tl:267). Shown when TDLib sent
        // one; the earlier claim in this file that the auth state has
        // no hint was wrong.
        std::string hint = g_td.passwordHint();
        if (!hint.empty())
            text(ui, ("Hint: " + hint).c_str(), CUI_FONT_BODY, 13,
                 CUI_COLOR_TEXT_SECONDARY, false, CUI_FILL);
        telim::kit::FieldOpts po{};
        po.placeholder = "Password";
        po.password = true;
        po.autofocus = true;
        int ev = telim::kit::field(ui, "password", g_password, sizeof g_password, po);
        bool clicked = draw_button(ui, "Continue", true);
        if (((ev & CUI_SUBMITTED) || clicked) && g_password[0] != '\0') {
            g_td.checkPassword(g_password);
            g_password[0] = '\0';
        }
        if (draw_button(ui, "Forgot password?", false)) {
            g_passwordRecoveryMode = true;
            g_td.requestPasswordRecovery();
        }
    } else {
        text(ui, "We sent a recovery code to your email. Enter it below.",
             CUI_FONT_BODY, 13, CUI_COLOR_TEXT_SECONDARY, false, CUI_FILL);
        telim::kit::FieldOpts ro{};
        ro.placeholder = "Recovery code";
        ro.autofocus = true;
        int ev = telim::kit::field(ui, "recovery-code", g_recoveryCode,
                                   sizeof g_recoveryCode, ro);
        bool clicked = draw_button(ui, "Submit", true);
        if (((ev & CUI_SUBMITTED) || clicked) && g_recoveryCode[0] != '\0') {
            g_td.checkPasswordRecoveryCode(g_recoveryCode);
            g_recoveryCode[0] = '\0';
        }
        if (draw_button(ui, "Try password instead", false))
            g_passwordRecoveryMode = false;
    }
    std::string err = g_td.lastError();
    if (!err.empty()) draw_error(ui);
    // Reset account: confirm box, then deleteAccount("Forgot password").
    // TDLib deletes the account after a week (td_api.tl note).
    if (draw_button(ui, "Reset account", false)) g_resetConfirmOpen = true;
    if (g_resetConfirmOpen) {
        int r = telim::kit::confirmBox(
            ui, "Reset account",
            "This deletes your Telegram account. The deletion takes effect "
            "after a week, and cannot be undone. Are you sure?",
            "Reset account", "Cancel", true, false, &g_resetConfirmOpen);
        if (r == 1) {
            g_td.deleteAccount("Forgot password", "");
            cui_toast_ex(ui, "Account reset requested", nullptr);
        }
    }
    draw_card_end(ui);
}

void draw_registration_screen(cui_ctx *ui, const telim::TermsInfo &terms) {
    draw_centered_card(ui, "Create your account",
                       "This phone number is not registered yet. "
                       "Enter your name to create the account.");
    // Terms gate: the terms box is shown on entry and submission waits
    // for agreement (intro_signup.cpp:201).
    if (!terms.text.empty() && !g_termsAgreed && !g_termsOpen) g_termsOpen = true;
    telim::kit::FieldOpts fo{};
    fo.placeholder = "First name";
    fo.autofocus = true;
    telim::kit::field(ui, "first-name", g_firstName, sizeof g_firstName, fo);
    telim::kit::FieldOpts lo{};
    lo.placeholder = "Last name (optional)";
    telim::kit::field(ui, "last-name", g_lastName, sizeof g_lastName, lo);
    // Profile photo (Completion B): setProfilePhoto needs an
    // authorized client, so the photo is chosen right after the
    // account is created — Settings → My Account → Set profile photo.
    // A toast at the first Ready reminds the user (see frame()).
    text(ui, "You can set a profile photo right after creating your "
             "account (Settings → My Account).",
         CUI_FONT_BODY, 12, CUI_COLOR_TEXT_SECONDARY, false, CUI_FILL);
    if (draw_button(ui, "Create account", true) && g_firstName[0] != '\0') {
        if (!terms.text.empty() && !g_termsAgreed) {
            g_termsOpen = true;
        } else {
            g_justRegistered = true;
            g_td.registerUser(g_firstName, g_lastName);
        }
    }
    std::string err = g_td.lastError();
    if (!err.empty()) draw_error(ui);
    draw_card_end(ui);
    if (g_termsOpen && !terms.text.empty()) {
        int r = telim::kit::confirmBox(ui, "Terms of Service", terms.text.c_str(),
                                       "Agree", "Decline", false, true,
                                       &g_termsOpen);
        if (r == 1) g_termsAgreed = true;
        // Decline just closes the box; creating the account re-opens it.
    }
}

void draw_login(cui_ctx *ui, AuthState auth) {
    switch (auth) {
        case AuthState::WaitPhoneNumber:
            if (!g_welcomeDone) {
                draw_welcome(ui);
            } else if (g_phoneChosen) {
                draw_phone_screen(ui);
            } else {
                // QR-first: request the code once, then show the QR screen
                // ("Preparing…" until the link arrives).
                if (!g_qrRequested) {
                    g_qrRequested = true;
                    g_td.requestQrCode();
                }
                draw_qr_screen(ui, g_td.qrLink());
            }
            break;
        case AuthState::WaitOtherDevice:
            draw_qr_screen(ui, g_td.qrLink());
            break;
        case AuthState::WaitCode:
            draw_code_screen(ui, g_td.codeInfo(), false);
            break;
        case AuthState::WaitEmailAddress:
            draw_email_screen(ui);
            break;
        case AuthState::WaitEmailCode:
            draw_code_screen(ui, g_td.codeInfo(), true);
            break;
        case AuthState::WaitPassword:
            draw_password_screen(ui);
            break;
        case AuthState::WaitRegistration:
            draw_registration_screen(ui, g_td.registrationTerms());
            break;
        case AuthState::Error: {
            draw_centered_card(ui, "Something went wrong", nullptr);
            draw_error(ui);
            if (draw_button(ui, "Retry", true)) restartClient();
            draw_card_end(ui);
            break;
        }
        default:  // WaitTdlibParameters / WaitEncryptionKey / LoggingOut
            draw_centered_card(ui, "Connecting to Telegram…", nullptr);
            draw_card_end(ui);
            break;
    }
}

// Mock-mode dev override (TELIM_LOGIN_SCREEN): renders one login screen
// with fake data so the screens can be screenshotted without a network.
void draw_login_mock(cui_ctx *ui) {
    if (g_mockLoginScreen == "qr") {
        draw_qr_screen(ui, "tg://login?token=MOCKQR1234567890abcdefghij");
    } else if (g_mockLoginScreen == "phone") {
        g_welcomeDone = true;
        g_phoneChosen = true;
        draw_phone_screen(ui);
    } else if (g_mockLoginScreen == "code") {
        telim::CodeInfo info;
        info.phoneNumber = "+1 555 123 4567";
        info.type = "authenticationCodeTypeTelegramMessage";
        info.typeShort = "TelegramMessage";
        info.length = 5;
        draw_code_screen(ui, info, false);
    } else if (g_mockLoginScreen == "code-sms") {
        telim::CodeInfo info;
        info.phoneNumber = "+1 555 123 4567";
        info.type = "authenticationCodeTypeSms";
        info.typeShort = "Sms";
        info.length = 5;
        info.timeout = 60;
        info.nextType = "Call";
        draw_code_screen(ui, info, false);
    } else if (g_mockLoginScreen == "email") {
        telim::CodeInfo info;
        info.type = "authenticationCodeTypeEmail";
        info.typeShort = "Email";
        info.length = 6;
        info.emailPattern = "j***@example.com";
        draw_code_screen(ui, info, true);
    } else if (g_mockLoginScreen == "password") {
        draw_password_screen(ui);
    } else if (g_mockLoginScreen == "registration") {
        telim::TermsInfo terms;
        terms.text = "Mock terms of service for the registration screen.";
        draw_registration_screen(ui, terms);
    } else {
        draw_welcome(ui);
    }
}

void clearLiveState() {
    g_session.clear();
    g_selected = 0;
    g_selectedChatId = 0;
    g_chatsRequested = false;
    g_api.resetChatLoading();
    g_wasReady = false;
}

// ------------------------------------------------------------- settings dialog
// Real, working appearance settings only. Everything else the design
// system lists for Settings (language, notifications, storage, account)
// has no backend in P1/P2 and is therefore not shown as a control.
// Profiles + settings tranche: the settings dialog is now the full
// settings/ host (settings.md §1–2) — search-indexed, deep-linkable,
// all screens. The old appearance-only dialog (theme + passcode +
// auto-lock + work mode) is folded into it: theme/compact density live
// on Main and Chat, passcode + auto-lock on the Passcode screen, work
// mode on Advanced. The Fluid theme state stays the live source of
// truth for the current session; the store persists the choice.
void draw_settings(cui_ctx *ui) {
    if (!g_fluid.settingsOpen) return;
    bool open = g_fluid.settingsOpen;
    std::string accountName = g_mock ? "Demo User" : "";
    telim::settingsui::drawSettings(ui, g_settingsUi, open, g_session,
                                    g_api, g_settingsStore, g_shell,
                                    g_mock, accountName);
    if (!open) {
        g_fluid.settingsOpen = false;
        g_settingsStore.save();
    }
    // Sync store -> Fluid (the theme toggles write the store).
    if (g_settingsStore.dark() != g_fluid.dark) {
        g_fluid.dark = g_settingsStore.dark();
        g_fluid.save();
    }
    if (g_settingsStore.compactDensity() != g_fluid.compactDensity) {
        g_fluid.compactDensity = g_settingsStore.compactDensity();
        g_fluid.save();
    }
    // Wallpaper (Fluid pack v2): the settings row writes the store;
    // sync it into FluidState like dark/compactDensity above. Only the
    // four pack ids persist (anything else means none).
    {
        std::string w = g_settingsStore.get("wallpaper", "");
        if (w != "flow" && w != "orbit" && w != "doodle" && w != "mesh")
            w.clear();
        if (w != g_fluid.wallpaper) {
            g_fluid.wallpaper = w;
            g_fluid.save();
        }
    }
}

// Info panes (info.md): the full-pane dialogs opened from the
// inspector tab strip. Drawn whenever a pane is open, independent of
// the settings dialog.
void draw_info_panes(cui_ctx *ui) {
    telim::info::drawInfoDialogs(ui, g_infoState, g_session, g_api,
                                 g_mock);
}

// Features tranche surfaces (calls, inline bots, tgw, Passport,
// payments, IV, export, statistics pages, WebAuthn). Each module's
// draw function is a no-op while its surface is closed, except the
// IV reader, export panel, inline results panel and passkeys page,
// which are gated here on the TELIM_DEBUG_* open flags. Drawn on
// every frame branch, like draw_settings/draw_info_panes.
void draw_accounts_panel(cui_ctx *ui);  // defined below (before frame())

void draw_features(cui_ctx *ui) {
    // Batch 12: advance the call (engine events, timer, mock peer).
    if (g_callCtl && g_callsState.activeCall.state != telim::calls::CallState::Idle) {
        int64_t ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                         std::chrono::steady_clock::now().time_since_epoch())
                         .count();
        g_callCtl->tick(g_callsState.activeCall, ms);
        cui_request_redraw(ui);  // timer, levels and video keep moving
        // Incoming call: repeat the generated ring while it rings.
        static int64_t s_lastRing = 0;
        if (g_callsState.activeCall.state == telim::calls::CallState::Ringing &&
            !g_callsState.activeCall.isOutgoing) {
            if (ms - s_lastRing >= telim::media::kRingIntervalMs) {
                s_lastRing = ms;
                (void)telim::media::playRingTone(g_notify.prefs.volume);
            }
        } else {
            s_lastRing = 0;
        }
    }
    // Calls: panels guard on their own state (Idle / show* flags).
    telim::calls::drawGroupCallTopBar(ui, g_callsState, g_session, g_td,
                                      g_mock);
    telim::calls::drawCallPanel(ui, g_callsState, g_session, g_td, g_mock);
    telim::calls::drawGroupCallPanel(ui, g_callsState, g_session, g_td,
                                     g_mock);
    telim::calls::drawCallsHistoryDialog(ui, g_callsState, g_session, g_td,
                                         g_mock);
    telim::calls::drawGroupCallSettingsDialog(ui, g_callsState, g_session,
                                              g_td, g_mock);
    telim::calls::drawGroupCallInviteDialog(ui, g_callsState, g_session,
                                            g_td, g_mock);
    telim::calls::drawRecordingDialog(ui, g_callsState, g_session, g_td,
                                      g_mock);
    telim::calls::drawRtmpDialog(ui, g_callsState, g_session, g_td, g_mock);
    telim::calls::drawChooseJoinAsDialog(ui, g_callsState, g_session, g_td,
                                         g_mock);
    telim::calls::drawScreenShareDialog(ui, g_callsState, g_session, g_td,
                                        g_mock);
    telim::calls::drawConferenceJoinDialog(ui, g_callsState, g_session,
                                           g_td, g_mock);
    telim::calls::drawCallDebugDialog(ui, g_callsState, g_session, g_td,
                                      g_mock);
    telim::calls::drawRatingCard(ui, g_callsState, g_session, g_td, g_mock);
    // Inline bots + tgw.
    telim::inline_bots::drawInlineResultsPanel(ui, g_inlineBotsState,
                                               g_session, g_td, g_mock);
    if (g_inlineBotsState.attachMenuOpen)
        telim::inline_bots::drawAttachMenuBots(ui, g_inlineBotsState,
                                               "Group", false, false);
    telim::inline_bots::drawMiniAppConfirmDialog(ui, g_inlineBotsState);
    telim::inline_bots::drawPreparedPreviewDialog(ui, g_inlineBotsState);
    telim::inline_bots::drawDownloadFileDialog(ui, g_inlineBotsState);
    if (g_inlineBotsState.downloadsPanelOpen)
        telim::inline_bots::drawInlineDownloadsPanel(ui, g_inlineBotsState);
    if (g_inlineBotsState.webAppPanelOpen)
        telim::inline_bots::drawMiniAppPanel(ui, g_inlineBotsState, g_td,
                                             g_mock);
    telim::tgw::drawWidgetBubble(ui, g_tgwState, g_session, g_td, g_mock);
    telim::tgw::drawBotWidgetPage(ui, g_tgwState, g_session, g_td, g_mock);
    telim::tgw::drawWidgetLogDialog(ui, g_tgwState);
    // Passport + payments (guard on state.open themselves).
    telim::passport::drawPassportDialog(ui, g_passportState, g_session,
                                        g_api, g_mock);
    telim::payments::drawPaymentsDialog(ui, g_paymentState, g_session,
                                        g_api, g_mock);
    drawPremiumHost(ui);
    // Boxes group C: story drafts/privacy, reactions settings, star
    // gift, sticker creator, future owner (each guards on its own
    // state.open).
    if (g_boxesCState.storyDraft.open) {
        auto &draftBox = g_boxesCState.storyDraft;
        if (draftBox.draftsPath.empty())
            draftBox.draftsPath = telim::boxes_c::defaultStoryDraftsPath(
                g_mock ? "mock" : g_accounts.activeId());
        if (!draftBox.loadedFromDisk && !g_mock) {
            draftBox.loadedFromDisk = true;
            std::vector<telim::boxes_c::StoryDraft> loaded;
            std::string loadErr;
            if (telim::boxes_c::loadStoryDrafts(draftBox.draftsPath,
                                                loaded, loadErr)) {
                if (!loaded.empty()) {
                    draftBox.drafts = loaded;
                    draftBox.selected = 0;
                    draftBox.editing = loaded.front();
                    draftBox.notice = "Drafts loaded from disk.";
                }
            } else {
                draftBox.notice = loadErr;
            }
        }
    }
    telim::boxes_c::drawBoxesC(ui, g_boxesCState, &g_api, g_mock);
    // Instant View + export (gated on the state open flags).
    if (g_ivState.open)
        telim::iv::drawInstantView(ui, g_ivState, g_td, g_mock);
    if (g_exportState.open)
        telim::exporter::drawExportPanel(ui, g_exportState, g_session, g_td,
                                         g_mock);
    // Statistics full pages (extend the info/ statistics pane).
    if (g_statsOpen == 1)
        telim::info::drawStatisticsPage(ui, g_statsPageState, g_session,
                                        g_api, g_selectedChatId, g_mock);
    else if (g_statsOpen == 2)
        telim::info::drawMessageStatisticsPage(ui, g_statsPageState,
                                               g_session, g_api,
                                               g_selectedChatId,
                                               g_statsMessageId, g_mock);
    else if (g_statsOpen == 3)
        telim::info::drawRevenueStatisticsPage(ui, g_statsPageState, g_td,
                                               g_statsRevenueChatId, g_mock);
    if (!g_statsPageState.open) g_statsOpen = 0;
    // WebAuthn passkeys page (gated on the state open flag; the
    // settings deep link tg://settings/passkeys is a follow-up).
    if (g_passkeyState.pageOpen)
        telim::webauthn::drawPasskeysPage(ui, g_passkeyState, g_session,
                                          g_td, g_mock);
    telim::webauthn::drawCableBox(ui, g_passkeyState, g_session, g_td,
                                  g_mock);
    telim::webauthn::drawTouchBox(ui, g_passkeyState, g_session, g_td,
                                  g_mock);
    telim::webauthn::drawPinBox(ui, g_passkeyState, g_session, g_td, g_mock);
    telim::webauthn::drawDeletePasskeyDialog(ui, g_passkeyState, g_session,
                                             g_td, g_mock);
    telim::webauthn::drawPasskeysIntroBox(ui, g_passkeyState, g_session,
                                          g_td, g_mock);
    // Wallet + News tracks (P3). Wallet dialogs guard on their own
    // state; News dialogs guard on the controller's *Open flags.
    telim::walletui::drawWalletDialogs(ui, g_walletState, g_mock);
    telim::newsui::drawNewsSection(ui, g_news, g_newsUi, g_mock);
    telim::newsui::drawNewsSettings(ui, g_news, g_newsUi, g_mock);
    telim::newsui::drawNewsInterests(ui, g_news, g_newsUi, g_mock);
    telim::newsui::drawNewsSources(ui, g_news, g_newsUi, g_mock);
    telim::newsui::drawNewsHiddenChannels(ui, g_news, g_newsUi, g_mock);
    // Completion C: live-stream viewer panel (mock/local playback
    // through the StreamPlayer; segment-fed live playback through the
    // feeder — pumpLiveStream drives the fetch loop once per frame).
    pumpLiveStream();
    if (g_liveStream.open)
        telim::ui::livestream::drawLiveStreamPanel(ui, g_liveStream,
                                                   g_livePlayer, &g_audio);
    // News runtime pump (debounced saves, read-mark send/retry,
    // batched events, metrics flush) — once a second is enough; all
    // deadlines are second-granular. No transport exists yet, so live
    // mode passes nullptr (stub refusal -> silent retries).
    {
        static int64_t lastNewsTick = 0;
        int64_t now = (int64_t)std::time(nullptr);
        if (now != lastNewsTick) {
            lastNewsTick = now;
            telim::newsui::tickNews(g_news, g_newsUi, nullptr, now,
                                    g_mock);
        }
    }
    // Accounts panel (Completion B): drawn here so it renders on every
    // frame path (mock, locked, live), like the other feature dialogs.
    if (g_accountsOpen) draw_accounts_panel(ui);
}

// ---------------------------------------------------------------- frame
// ------------------------------------------------------- shell helpers
std::string g_lastSeenError;  // last TDLib error already surfaced
std::string g_lastTitle;      // last window title set (avoid re-setting)

void activateMenuRow(cui_ctx *ui, const std::string &id) {
    g_shell.noteActivity();
    if (id == "saved") {
        const auto &chats = g_session.chats();
        for (int i = 0; i < (int)chats.size(); i++) {
            if (chats[i].kind == "Saved") {
                selectChat(i);
                return;
            }
        }
        cui_toast_ex(ui, "Saved Messages is empty", nullptr);
    } else if (id == "settings") {
        g_fluid.settingsOpen = true;
    } else if (id == "accounts") {
        g_accountsOpen = true;
    } else if (id == "new-secret") {
        g_secretBoxState = telim::boxes::PeerListBoxState{};
        g_secretBoxOpen = true;
    } else if (id == "wallet") {
        telim::walletui::openWalletPanel(g_walletState, g_mock);
    } else if (id == "news") {
        if (telim::news::newsAvailable(
                g_mock ? telim::news::NewsMode::Mock
                       : telim::news::NewsMode::Live,
                /*transportReady=*/false)) {
            telim::newsui::openNewsSection(g_news, g_newsUi, g_mock,
                                           /*transportReady=*/false);
        } else {
            cui_toast_ex(ui, "News needs the custom MTProto transport (P3)",
                         nullptr);
        }
    } else if (id == "live-stream") {
        // Stream tranche: live-stream viewer. Mock mode plays the demo
        // video as a labelled MOCK stream; live mode opens the panel
        // and starts the segment feeder for the call — with no call id
        // from the menu the feeder honestly reports that no live
        // stream is selected (a real call id comes from the call's
        // own UI, which does not exist yet — see the report).
        if (g_mock && !g_fixturesDir.empty()) {
            g_liveStream.openMock("Demo live stream", "Telegram News",
                                  g_fixturesDir + "/video.mp4", 3.0);
            g_liveStream.addChatMessage(
                {"Alice", "Hello from the mock chat!", 0, false});
        } else if (g_mock) {
            cui_toast_ex(ui, "No demo media available for the live stream",
                         nullptr);
        } else {
            g_liveStream.openLive(0, "Live stream", "");
        }
    } else if (id == "night-mode") {
        g_fluid.dark = !g_fluid.dark;
        g_fluid.save();
    } else if (id == "lock") {
        if (g_shell.hasPasscode()) g_shell.lock();
    } else if (id == "logout") {
        g_logoutConfirmOpen = true;
    }
}

void handleTrayAction(cui_ctx *ui, const telim::tray::Action &a) {
    using telim::tray::ActionKind;
    switch (a.kind) {
        case ActionKind::ToggleShowHide:
            if (g_windowVisible) {
                cui_app_minimize(nullptr);
                g_windowVisible = false;
            } else {
                cui_app_restore(nullptr);
                g_windowVisible = true;
            }
            break;
        case ActionKind::Quit:
            g_td.stop();
            std::exit(0);
        case ActionKind::ToggleNotifications:
            g_shell.toggleNotifications();
            break;
        case ActionKind::ActivateAccount:
            // Tray per-account entry (main-session.md §5.1): switch the
            // active account — the client restarts on that account's
            // data dir and the chat list reloads. Also re-shows the
            // window (a tray click means the user wants to see it).
            if (!a.accountId.empty()) switchAccount(a.accountId);
            cui_app_restore(nullptr);
            g_windowVisible = true;
            break;
        case ActionKind::OpenAccountNewWindow:
            cui_toast_ex(ui, "Multiple windows arrive in P3", nullptr);
            break;
    }
}

void updateWindowTitle() {
    std::string active;
    int chatUnread = 0;
    if (g_selected >= 0 && g_selected < (int)g_session.chats().size()) {
        const telim::data::Chat &c = g_session.chats()[g_selected];
        active = c.title;
        chatUnread = c.unread;
    }
    // Multi-account (Completion B): the active account's label (the
    // logged-in user's name, synced in frame()) and whether more than
    // one account is registered.
    std::string accountName;
    if (const telim::accounts::Account *acc = g_accounts.active())
        accountName = acc->label;
    bool multiAccount = g_accounts.accounts().size() > 1;
    std::string title = telim::shell::windowTitle(
        active, chatUnread, accountName, multiAccount,
        unreadForFilter(fluid::ChatFilter::All), g_shell.locked());
    if (title != g_lastTitle) {
        g_lastTitle = title;
        cui_app_set_title(nullptr, title.c_str());
    }
}

void draw_lock_screen(cui_ctx *ui) {
    draw_centered_card(ui, "Telim is locked",
                       "Enter your passcode to unlock Telim.");
    telim::kit::FieldOpts po{};
    po.placeholder = "Passcode";
    po.password = true;
    po.autofocus = true;
    int ev = telim::kit::field(ui, "unlock-passcode", g_passcodeTry,
                               sizeof g_passcodeTry, po);
    bool clicked = draw_button(ui, "Unlock", true);
    if (((ev & CUI_SUBMITTED) || clicked) && g_passcodeTry[0] != '\0') {
        std::string err;
        if (g_shell.verifyPasscode(g_passcodeTry, err)) {
            g_shell.unlock();
            g_passcodeTry[0] = '\0';
            g_passcodeError[0] = '\0';
        } else {
            std::snprintf(g_passcodeError, sizeof g_passcodeError, "%s", err.c_str());
            g_passcodeTry[0] = '\0';
        }
    }
    if (g_passcodeError[0] != '\0')
        text(ui, g_passcodeError, CUI_FONT_BODY, 13, CUI_COLOR_DANGER, false,
             CUI_FILL);
    draw_card_end(ui);
}

void draw_setup_email_screen(cui_ctx *ui) {
    using telim::shell::Shell;
    Shell::EmailLock st = g_shell.emailLock();
    if (st == Shell::EmailLock::WantEmail) {
        draw_centered_card(ui, "Set up a login email",
                           "Add an email address so you can recover this "
                           "account if you forget your password.");
        telim::kit::FieldOpts eo{};
        eo.placeholder = "you@example.com";
        eo.autofocus = true;
        int ev = telim::kit::field(ui, "setup-email", g_setupEmail,
                                   sizeof g_setupEmail, eo);
        bool clicked = draw_button(ui, "Send code", true);
        if (((ev & CUI_SUBMITTED) || clicked) && g_setupEmail[0] != '\0') {
            g_shell.startEmailCodeRequest(g_td, g_setupEmail);
            g_setupEmailError[0] = '\0';
        }
        if (g_setupEmailError[0] != '\0')
            text(ui, g_setupEmailError, CUI_FONT_BODY, 13, CUI_COLOR_DANGER,
                 false, CUI_FILL);
        if (draw_button(ui, "Not now", false)) g_shell.setEmailLock(Shell::EmailLock::Done);
        draw_card_end(ui);
    } else if (st == Shell::EmailLock::WantCode) {
        std::string confirmDesc = "We sent a code to " + g_shell.emailPattern() + ".";
        draw_centered_card(ui, "Confirm your email", confirmDesc.c_str());
        telim::kit::FieldOpts co{};
        co.placeholder = "Code";
        co.autofocus = true;
        int ev = telim::kit::field(ui, "setup-email-code", g_setupEmailCode,
                                   sizeof g_setupEmailCode, co);
        bool clicked = draw_button(ui, "Confirm", true);
        if (((ev & CUI_SUBMITTED) || clicked) && g_setupEmailCode[0] != '\0') {
            g_shell.submitEmailCode(g_td, g_setupEmailCode);
            g_setupEmailCode[0] = '\0';
        }
        if (g_setupEmailError[0] != '\0')
            text(ui, g_setupEmailError, CUI_FONT_BODY, 13, CUI_COLOR_DANGER,
                 false, CUI_FILL);
        if (draw_button(ui, "Back", false)) g_shell.setEmailLock(Shell::EmailLock::WantEmail);
        draw_card_end(ui);
    }
}

// Connecting bubble (display-only: TDLib has no "Try now" action).
// Drawn as a bottom status strip inside the root column, under the chat
// layout, whenever the connection is not Ready.
void draw_connecting_strip(cui_ctx *ui) {
    const char *msg = nullptr;
    switch (g_td.connectionState()) {
        case telim::ConnectionState::WaitingForNetwork:
            msg = "Waiting for network…";
            break;
        case telim::ConnectionState::ConnectingToProxy:
            msg = "Connecting to proxy…";
            break;
        case telim::ConnectionState::Connecting:
            msg = "Connecting to Telegram…";
            break;
        case telim::ConnectionState::Updating:
            msg = "Updating…";
            break;
        default:
            return;
    }
    cui_box strip{};
    strip.width = CUI_FILL;
    strip.height = CUI_PX(28);
    strip.bg = CUI_COLOR_SURFACE;
    strip.pad_x = 12;
    strip.align = CUI_ALIGN_CENTER;
    cui_row_begin(ui, &strip);
    text(ui, msg, CUI_FONT_BODY, 12, CUI_COLOR_TEXT_SECONDARY, false, CUI_FILL);
    cui_box_end(ui);
}

// Terms lock (server-pushed updateTermsOfService): a persistent modal
// that cannot be closed by Escape or outside click. Agree accepts the
// terms; Decline goes through a second box and a delete confirm.
void draw_terms_lock(cui_ctx *ui) {
    telim::TermsInfo terms = g_td.pendingTerms();
    if (terms.id.empty()) return;
    if (g_termsDeleteOpen) {
        int r = telim::kit::confirmBox(
            ui, "Decline terms and delete account",
            "Declining the new terms deletes your Telegram account. "
            "Are you sure?",
            "Delete account", "Back", true, false, &g_termsDeleteOpen);
        if (r == 1) {
            g_td.deleteAccount("Decline ToS update", "");
            g_termsDeclineOpen = false;
        } else if (r == -1) {  // "Back" (cancel button)
            g_termsDeleteOpen = false;
            g_termsDeclineOpen = true;
        }
        return;
    }
    if (g_termsDeclineOpen) {
        int r = telim::kit::confirmBox(
            ui, "New terms of service",
            "Sorry, but you cannot continue using Telegram without "
            "accepting the new terms.",
            "Decline and delete account", "Back", true, false,
            &g_termsDeclineOpen);
        if (r == 1) {
            g_termsDeleteOpen = true;
            g_termsDeclineOpen = false;
        } else if (r == -1) {  // "Back" (cancel button)
            g_termsDeclineOpen = false;
        }
        return;
    }
    int r = telim::kit::confirmBox(ui, "New terms of service", terms.text.c_str(),
                                   "Agree", "Decline", false, true, &g_termsOpen);
    if (r == 1) g_td.acceptTerms(terms.id);
    else if (r == -1) g_termsDeclineOpen = true;  // "Decline" (cancel button)
}

// ------------------------------------------------- accounts panel (Completion B)
// Lists the registered accounts, switches the active one (the client
// restarts on that account's data dir), adds a new one (login flow for
// a fresh dir) and removes one. Removing deletes the LOCAL data dir
// only — the server-side session is ended via Settings → Active
// sessions → Terminate, or expires on its own; the toast says so.
//
// The panel is a cui_dialog_begin overlay (like kit::confirmBox). It
// must NOT use draw_centered_card: that helper is a flow child with
// CUI_FILL height, so drawn at the end of the frame it only gets the
// leftover strip below the body and appears as a cut-off bottom band
// (the same trap the photo editor hit — see handleEditorOverlay).
void draw_accounts_panel(cui_ctx *ui) {
    if (!g_accountsOpen) return;
    cui_dialog_opts do_{};
    do_.width = 440;
    if (!cui_dialog_begin(ui, "Accounts", &g_accountsOpen, &do_)) {
        g_accountsOpen = false;
        return;
    }
    text(ui,
         "Each account has its own Telegram session (its own TDLib "
         "data directory). Switching reloads the chat list for that "
         "account. Limit: 3 accounts (6 with Premium).",
         CUI_FONT_BODY, 13, CUI_COLOR_TEXT_SECONDARY, false, CUI_FILL);
    for (const telim::accounts::Account &acc : g_accounts.accounts()) {
        bool active = acc.id == g_accounts.activeId();
        std::string label = acc.label.empty() ? acc.id : acc.label;
        if (active) {
            text(ui, ("Active: " + label).c_str(), CUI_FONT_BODY, 13,
                 CUI_COLOR_TEXT_SECONDARY, false, CUI_FILL);
        } else {
            if (draw_button(ui, ("Switch to " + label).c_str(), false)) {
                switchAccount(acc.id);
                g_accountsOpen = false;
            }
            // Remove is destructive: first tap arms it, second confirms.
            if (g_pendingRemoveAccountId == acc.id) {
                if (draw_button(ui,
                                ("Confirm remove " + label + "?").c_str(),
                                false)) {
                    std::string dir;
                    if (g_accounts.remove(acc.id, &dir)) {
                        std::error_code ec;
                        std::filesystem::remove_all(dir, ec);
                        cui_toast_ex(
                            ui,
                            "Account removed (local data deleted). The "
                            "server-side session can be ended in "
                            "Settings → Active sessions.",
                            nullptr);
                    }
                    g_pendingRemoveAccountId.clear();
                }
            } else if (draw_button(ui, ("Remove " + label).c_str(),
                                   false)) {
                g_pendingRemoveAccountId = acc.id;
            }
        }
    }
    if (g_accounts.canAdd(g_session.isPremium())) {
        if (draw_button(ui, "Add account", true)) {
            const telim::accounts::Account *acc =
                g_accounts.add("", g_session.isPremium());
            if (acc) {
                g_accountsOpen = false;
                if (g_mock) {
                    // Mock mode: reseed under the new account.
                    clearLiveState();
                    g_selected = 0;
                    g_selectedChatId = 0;
                    seedMockData();
                } else if (g_creds.present) {
                    startClientForAccount(*acc);
                }
                // Without credentials yet, the new account's dir is
                // used when login starts.
            }
        }
    } else {
        text(ui, "Account limit reached (3, or 6 with Premium).",
             CUI_FONT_BODY, 12, CUI_COLOR_TEXT_SECONDARY, false, CUI_FILL);
    }
    if (draw_button(ui, "Close", false)) g_accountsOpen = false;
    cui_dialog_end(ui);
}

// Batch 4: italic entities need an oblique face. CUI ships Inter
// Regular/Medium only, so use the first oblique sans installed on the
// system (fonts-dejavu-core, Noto, Liberation); none -> upright muted.
void loadItalicFont(cui_ctx *ui) {
    static const char *const kPaths[] = {
        "/usr/share/fonts/truetype/inter/Inter-Italic.ttf",
        "/usr/share/fonts/opentype/inter/Inter-Italic.otf",
        "/usr/share/fonts/truetype/noto/NotoSans-Italic.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Oblique.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Italic.ttf",
        "/usr/share/fonts/TTF/DejaVuSans-Oblique.ttf",
    };
    for (const char *p : kPaths) {
        if (!std::filesystem::exists(p)) continue;
        cui_font f = cui_font_load_file(ui, p);
        if (f >= 0) {
            telim::history::setItalicFont(f);
            return;
        }
    }
}

// Batch 11: Persian / Arabic / Hebrew glyphs. CUI's embedded Inter and
// Geist have no Arabic-script glyphs, so a system font is added as a
// fallback to every text role (Vazirmatn from fonts-vazirmatn first,
// then Noto Sans Arabic, then DejaVu Sans, which also covers Hebrew).
// CUI_TEXT_SHAPING shapes the Arabic-script runs with the font's
// OpenType tables. None installed: those glyphs draw as boxes.
void loadScriptFonts(cui_ctx *ui) {
    static const char *const kArabic[] = {
        "/usr/share/fonts/truetype/vazirmatn/Vazirmatn-Regular.ttf",
        "/usr/share/fonts/truetype/noto/NotoSansArabic-Regular.ttf",
        "/usr/share/fonts/truetype/noto/NotoNaskhArabic-Regular.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    };
    static const char *const kArabicMedium[] = {
        "/usr/share/fonts/truetype/vazirmatn/Vazirmatn-Medium.ttf",
        "/usr/share/fonts/truetype/noto/NotoSansArabic-Medium.ttf",
    };
    static const char *const kHebrew[] = {
        "/usr/share/fonts/truetype/noto/NotoSansHebrew-Regular.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/freefont/FreeSans.ttf",
    };
    auto loadFirst = [&](const char *const *paths, size_t n) -> cui_font {
        for (size_t i = 0; i < n; i++) {
            if (!std::filesystem::exists(paths[i])) continue;
            cui_font f = cui_font_load_file(ui, paths[i]);
            if (f >= 0) return f;
        }
        return -1;
    };
    cui_font regular = loadFirst(kArabic, 4);
    cui_font medium = loadFirst(kArabicMedium, 2);
    if (medium < 0) medium = regular;
    cui_font hebrew = loadFirst(kHebrew, 3);
    const cui_font roles[] = {CUI_FONT_BODY, CUI_FONT_MEDIUM, CUI_FONT_DISPLAY};
    for (cui_font role : roles) {
        cui_font ar = role == CUI_FONT_BODY ? regular : medium;
        if (ar >= 0) cui_font_add_fallback(ui, role, ar);
        if (hebrew >= 0 && hebrew != ar) cui_font_add_fallback(ui, role, hebrew);
    }
    if (regular < 0)
        std::fprintf(stderr, "telim: no Arabic-script font found (install fonts-vazirmatn); "
                             "Persian/Arabic text will not render\n");
}

// Batch 11: CUI component strings (date pickers, calendars) follow the
// interface language; rebuilt when the pack changes.
void applyCuiStrings(cui_ctx *ui) {
    static uint64_t rev = 0;
    static std::vector<std::string> store;
    static cui_strings table{};
    if (rev == telim::i18n::revision()) return;
    rev = telim::i18n::revision();
    const std::string &id = telim::i18n::current().id;
    if (id.empty() || id == "en") {
        cui_set_strings(ui, nullptr);
        return;
    }
    store.clear();
    store.reserve(12 * 2 + 7 * 3 + 1);
    for (int m = 1; m <= 12; m++) store.push_back(telim::i18n::monthName(m));
    for (int m = 1; m <= 12; m++) store.push_back(telim::i18n::monthShort(m));
    for (int d = 0; d < 7; d++) store.push_back(telim::i18n::weekdayName(d));
    for (int d = 0; d < 7; d++) store.push_back(telim::i18n::weekdayShort(d));
    store.push_back(telim::i18n::tr("lng_today"));
    table = cui_strings{};
    for (int m = 0; m < 12; m++) {
        table.month[m] = store[(size_t)m].c_str();
        table.month_short[m] = store[(size_t)(12 + m)].c_str();
    }
    for (int d = 0; d < 7; d++) {
        table.weekday[d] = store[(size_t)(24 + d)].c_str();
        table.weekday_short[d] = store[(size_t)(31 + d)].c_str();
        table.weekday_min[d] = store[(size_t)(31 + d)].c_str();
    }
    table.today = store.back().c_str();
    cui_set_strings(ui, &table);
}

// Batch 4: open a link entity (scheme already checked by
// richtext::isOpenableUrl) with the desktop opener; no shell involved.
void openExternalUrl(cui_ctx *ui, const std::string &url) {
    // Batch 10: t.me/<bot>?start=<p> and tg://resolve?domain=..&start=..
    // open the bot chat with a Start button that sends the parameter.
    {
        telim::bots::StartLink sl = telim::bots::parseStartLink(url);
        if (sl.valid && sl.isStart &&
            telim::bots::openStartLink(g_bots, sl, g_session, batch10Sender()))
            return;
        if (sl.valid && sl.isStart && g_mock) {
            cui_toast_ex(ui, "Bot links need a live connection", nullptr);
            return;
        }
    }
    // Batch 13: t.me/giftcode/<code> opens the gift code box in-app.
    if (std::string code = telim::premium::parseGiftCodeLink(url); !code.empty()) {
        if (g_mock && !g_premium.mock) telim::premium::seedMock(g_premium);
        telim::premium::openGiftCode(g_premium, code, g_mock, batch10Sender());
        return;
    }
    if (!telim::richtext::isOpenableUrl(url)) return;
    const char *argv[] = {"xdg-open", url.c_str(), nullptr};
    pid_t pid = 0;
    int rc = posix_spawnp(&pid, "xdg-open", nullptr, nullptr,
                          const_cast<char *const *>(argv), environ);
    if (rc != 0) {
        cui_toast_ex(ui, "Couldn't open the link (xdg-open missing)", nullptr);
        return;
    }
    std::string t = "Opening " + url;
    cui_toast_ex(ui, t.c_str(), nullptr);
}

void frame(cui_ctx *ui, void *) {
    // Batch 9: theme mode "System" follows the desktop's colour scheme
    // (freedesktop portal, else GTK_THEME); Light/Dark are explicit.
    if (g_settingsStore.themeMode() == 0) {
        bool dark = telim::settingsx::systemPrefersDark(
            g_systemColorScheme, std::getenv("GTK_THEME"));
        g_settingsUi.extra.systemThemeDark = dark;
        if (dark != g_fluid.dark) {
            g_settingsStore.setDark(dark);
            g_fluid.dark = dark;
        }
    }
    fluid::fluid_apply_theme(ui, g_fluid.dark);
    // Batch 9: text size (Appearance) and reduced motion.
    cui_theme_get(ui)->font_scale =
        (float)g_settingsStore.fontScalePercent() / 100.0f;
    cui_set_reduced_motion(ui, g_fluid.reducedMotion ||
                                   g_settingsStore.experimental("reduced-motion"));

    // UI-loop wake fix (the event-block this tranche fixes): the CUI loop
    // only redraws on X events, so auth/network updates never appeared
    // under Xvfb without synthetic input. Request a timed wake every
    // frame while login is in flight (0.25 s) and while Ready (0.5 s,
    // for presence/typing refresh). Mock mode polls nothing, so it
    // needs no wake.
    if (!g_mock) {
        AuthState a0 = g_td.authState();
        cui_request_wakeup(ui, a0 == AuthState::Ready ? 0.5f : 0.25f);
    }

    // First frame: apply the shell's first-show work mode.
    if (g_firstFrame) {
        g_firstFrame = false;
        loadItalicFont(ui);
        loadScriptFonts(ui);
        telim::shell::Shell::Geometry geo = g_shell.geometry();
        if (geo.maximized) cui_app_maximize(nullptr);
        else if (g_shell.startMinimized()) cui_app_minimize(nullptr);
        if (g_shell.workMode() == telim::shell::WorkMode::TrayOnly) {
            // The window starts hidden (desc.hidden in main()); the tray
            // icon re-shows it.
            g_windowVisible = false;
        }
        // Start the tray (unless the work mode is window-only). The
        // native window only exists once the app is running, so this
        // happens on the first frame, not in main().
        if (g_shell.workMode() != telim::shell::WorkMode::WindowOnly &&
            !g_trayStarted) {
            void *win = cui_app_native_window(nullptr);
            if (win) {
                g_tray.start((uintptr_t)win);
                g_trayStarted = true;
            }
        }
#ifdef __linux__
        // Window icon from the embedded Fluid brand mark (first frame:
        // the native window only exists once the app is running).
        if (!g_windowIconSet) {
            void *win = cui_app_native_window(nullptr);
            if (win) {
                telim::setWindowIconFromBrand(win);
                g_windowIconSet = true;
            }
        }
#endif
        // MPRIS service (Completion B): start once. When the session
        // bus is missing it fails gracefully (disabled, one stderr
        // line) and the app carries on — see mpris.h.
        if (!g_mprisStarted) {
            g_mprisStarted = true;
            if (!g_mpris.start(g_audio))
                std::fprintf(stderr, "telim: MPRIS disabled: %s\n",
                             g_mpris.lastError().c_str());
        }
        // Batch 9: desktop notifications client (same session bus,
        // its own connection). No bus: notifications are a no-op.
        if (!g_notifyStarted) {
            g_notifyStarted = true;
            if (g_debugNotify) g_notifyBus.setLogSink(&g_notifyLog);
            if (!g_notifyBus.start())
                std::fprintf(stderr, "telim: desktop notifications disabled: %s\n",
                             g_notifyBus.lastError().c_str());
            else
                g_notifyBus.requestColorScheme();
            g_colorSchemeAskedAt = (int64_t)std::time(nullptr);
            g_settingsUi.center = &g_notify;
        }
    }

    // Tray actions (show/hide/quit/menu rows) arrive on the tray thread.
    for (const telim::tray::Action &a : g_tray.pollActions())
        handleTrayAction(ui, a);

    // Settings → My Account → "Add account" raises this flag during
    // drawSettings; consume it here (one frame later) and open the
    // accounts panel.
    if (g_settingsUi.accountsRequested) {
        g_settingsUi.accountsRequested = false;
        g_accountsOpen = true;
    }
    // Boxes B tranche: settings screens raise these flags during
    // drawSettings; consume them here and open the box.
    if (g_settingsUi.ringtonesRequested) {
        g_settingsUi.ringtonesRequested = false;
        g_ringtonesBox = telim::boxesb::RingtonesState{};
        g_ringtonesBox.open = true;
        g_ringtonesBox.chatId = 0;
        g_ringtonesBox.scopeType =
            g_settingsUi.notifType == 1
                ? "notificationSettingsScopeGroupChats"
                : g_settingsUi.notifType == 2
                      ? "notificationSettingsScopeChannelChats"
                      : "notificationSettingsScopePrivateChats";
        if (g_mock) telim::boxesb::seedMockRingtones(g_ringtonesBox);
    }
    if (g_settingsUi.selfDestructRequested != 0) {
        int kind = g_settingsUi.selfDestructRequested;
        g_settingsUi.selfDestructRequested = 0;
        g_selfDestructBox = telim::boxesb::SelfDestructState{};
        g_selfDestructBox.open = true;
        g_selfDestructBox.kind =
            kind == 2 ? telim::boxesb::SelfDestructKind::Sessions
                      : telim::boxesb::SelfDestructKind::Account;
        if (g_mock)
            telim::boxesb::seedMockSelfDestruct(g_selfDestructBox);
        else
            g_selfDestructBox.loading = true;  // filled from LiveInfo
                                               // in drawOverlayBoxes
    }
    if (g_settingsUi.usernameRequested) {
        g_settingsUi.usernameRequested = false;
        g_usernameBox = telim::boxesb::UsernameState{};
        g_usernameBox.open = true;
        g_usernameBox.chatId = g_session.myUserId();
        if (g_mock) {
            telim::boxesb::seedMockUsername(g_usernameBox);
        } else if (const telim::data::PeerFull *full =
                       g_session.peerFull(g_session.myUserId())) {
            if (!full->usernames.empty()) {
                g_usernameBox.currentUsername = full->usernames.front();
                g_usernameBox.otherUsernames.assign(
                    full->usernames.begin() + 1, full->usernames.end());
                std::snprintf(g_usernameBox.field,
                              sizeof g_usernameBox.field, "%s",
                              g_usernameBox.currentUsername.c_str());
                g_usernameBox.fieldPrev = g_usernameBox.field;
            }
        }
    }
    // MPRIS (Completion B): dispatch pending bus messages + emit
    // property changes. Quit/Raise from a media client act like the
    // tray actions. pump() is a no-op while the service is disabled.
    // Batch 9: notification bus events (actions, inline replies,
    // closes, the portal colour scheme), the focused-chat close, the
    // settings screen's test buttons and the TELIM_DEBUG_NOTIFY sample.
    if (g_notifyStarted) {
        for (const telim::platform::BusEvent &e : g_notifyBus.pump()) {
            using K = telim::platform::BusEvent::Kind;
            if (e.kind == K::ColorScheme) {
                g_systemColorScheme = (int)e.value;
                g_settingsUi.extra.systemThemeKnown = true;
                continue;
            }
            telim::notify::Action a = g_notify.onBusEvent(e);
            using A = telim::notify::Action::Kind;
            if (a.kind == A::OpenChat) {
                int idx = findChatIndex(a.chatId);
                if (idx >= 0) {
                    selectChat(idx);
                    g_fluid.singleShowChat = true;
                }
                cui_app_restore(nullptr);
                g_windowVisible = true;
            } else if (a.kind == A::MarkRead || a.kind == A::Reply) {
                if (a.kind == A::Reply && !a.text.empty()) {
                    telim::SendOptions o;
                    if (!a.messageIds.empty()) o.replyToMessageId = a.messageIds.back();
                    g_api.sendText(a.chatId, a.text, o);
                }
                if (g_mock) {
                    int64_t last = a.messageIds.empty() ? 0 : a.messageIds.back();
                    g_session.applyChatReadInbox(a.chatId, last, 0);
                } else if (!a.messageIds.empty()) {
                    g_api.client().send(
                        telim::notify::markReadRequest(a.chatId, a.messageIds));
                }
                g_notifyBus.close(e.cookie);
            }
        }
        int64_t now = (int64_t)std::time(nullptr);
        if (g_notifyBus.available() && now - g_colorSchemeAskedAt > 60) {
            g_colorSchemeAskedAt = now;
            g_notifyBus.requestColorScheme();
        }
        int64_t focused = notifyFocusedChat();
        auto fit = g_notify.active.find(focused);
        if (focused != 0 && fit != g_notify.active.end()) {
            g_notifyBus.close(fit->second.cookie);
            g_notify.active.erase(fit);
        }
        if (!g_mock && !g_notify.scopesRequested &&
            g_td.authState() == AuthState::Ready)
            g_notify.requestScopes(g_api);
        bool fireSample = g_settingsUi.extra.testNotifyRequested ||
                          (g_debugNotify && !g_debugNotifyFired && g_mock);
        if (fireSample) {
            g_settingsUi.extra.testNotifyRequested = false;
            g_debugNotifyFired = true;
            // A sample message from a chat that is not open (mock: the
            // first other private chat; live: the newest other chat).
            int64_t chatId = 0;
            for (const telim::data::Chat &c : g_session.chats())
                if (c.id != g_selectedChatId && c.kind != "Saved" &&
                    c.kind != "Channel" &&
                    c.mute != telim::data::Chat::Mute::Muted) {
                    chatId = c.id;
                    break;
                }
            if (chatId != 0) {
                telim::notify::Incoming in;
                in.chatId = chatId;
                in.messageId = (int64_t)now * 10;  // above any read mark
                in.text = "This is how Telim notifications look.";
                in.date = now;
                notifyShow(in);
                g_settingsUi.extra.notifyStatus =
                    g_notifyBus.available()
                        ? "Test notification sent."
                        : "No notification server on this desktop session.";
            }
        }
        if (g_settingsUi.extra.testSoundRequested) {
            g_settingsUi.extra.testSoundRequested = false;
            if (!telim::media::playNotificationTone(g_settingsStore.masterVolume()))
                g_settingsUi.extra.notifyStatus = "No sound output available.";
        }
    }
    if (g_mprisStarted) {
        g_mpris.pump();
        if (g_mpris.takeQuitRequested()) {
            g_td.stop();
            std::exit(0);
        }
        if (g_mpris.takeRaiseRequested()) {
            cui_app_restore(nullptr);
            g_windowVisible = true;
        }
    }

    // Chat-list batch 1: a timed mute that ran out unmutes (TDLib sends
    // updateChatNotificationSettings for this live; mock has no server),
    // and a selected chat that left every list (deleted / left — live
    // via updateChatPosition order 0) hands the selection on.
    if (g_mock) {
        static int64_t lastMuteCheck = 0;
        int64_t nowS = (int64_t)std::time(nullptr);
        if (nowS != lastMuteCheck) {
            lastMuteCheck = nowS;
            telim::chat_actions::expireMutes(g_session, nowS);
        }
    }
    if (const telim::data::Chat *sel = g_session.chat(g_selectedChatId))
        if (sel->removedFromLists) resyncSelectionAfterListChange();

    cui_vec2 vp = cui_viewport_size(ui);
    // Persist the window geometry when the viewport changes (resizes and
    // moves); there is no close hook in CUI 1.5.0 to save it on exit.
    {
        static int lastVpW = 0, lastVpH = 0;
        if ((int)vp.x != lastVpW || (int)vp.y != lastVpH) {
            lastVpW = (int)vp.x;
            lastVpH = (int)vp.y;
            cui_window_placement pl{};
            if (cui_app_placement(nullptr, &pl)) {
                telim::shell::Shell::Geometry g;
                g.x = pl.x;
                g.y = pl.y;
                g.width = pl.width;
                g.height = pl.height;
                g.maximized = pl.state == CUI_WINDOW_MAXIMIZED;
                g.hasPosition = pl.has_position;
                g_shell.setGeometry(g);
            }
        }
    }
    FluidShell shell = fluid::fluid_shell(vp.x, g_fluid.inspectorOpen);
    syncSplitRatios(vp.x, shell);
    // Ctrl+K in the focused composer is the link shortcut (batch 3).
    if (cui_shortcut(ui, CUI_MOD_PRIMARY, CUI_KEY_K) &&
        !g_historyState.composerFocused)
        g_focusSearch = true;

    applyCuiStrings(ui);
    cui_box root{};
    root.width = CUI_FILL;
    root.height = CUI_FILL;
    root.bg = CUI_COLOR_BACKGROUND;
    // Batch 11: a right-to-left interface language mirrors the whole
    // layout (CUI mirrors rows, columns, splits, lists, menus and
    // dialogs; the history canvas mirrors itself).
    root.direction = telim::i18n::rtl() ? CUI_DIRECTION_RTL : CUI_DIRECTION_INHERIT;
    cui_column_begin(ui, &root);

    // P2 media: the photo editor is a full-screen layer, drawn instead
    // of the chat layout (not after it — as a flow child at the end of
    // the frame its CUI_FILL column only got the leftover strip below
    // the body, so the editor appeared as a bottom band). TDLib updates
    // pause while it is open and resume when it closes.
    if (g_editor) {
        handleEditorOverlay(ui);
        cui_box_end(ui);  // root
        return;
    }

    draw_titlebar(ui);

    // Backstop (runs in mock and live mode alike): the initial
    // selection (g_selected) is established without a selectChat()
    // call, so g_selectedChatId starts at 0 — sync it from the index
    // so dialogs/history/forward all see the selected chat.
    // (Forwarding from the initial chat was silently a no-op before
    // this: chat(0) is null, so the source lookup missed. It cannot
    // live in applyUpdates — that only runs when TDLib updates
    // arrive — or after the mock early-return below.)
    if (g_selectedChatId == 0 && !g_session.chats().empty() &&
        g_selected >= 0 && g_selected < (int)g_session.chats().size())
        g_selectedChatId = g_session.chats()[g_selected].id;

    if (g_mock) {
        if (!g_mockLoginScreen.empty())
            draw_login_mock(ui);
        else
            draw_chat_layout(ui, shell);
        draw_settings(ui);
        draw_info_panes(ui);
        draw_features(ui);
        cui_box_end(ui);  // root
        return;
    }
    if (!g_td.available()) {
        draw_setup(ui);
        draw_settings(ui);
        draw_info_panes(ui);
        draw_features(ui);
        cui_box_end(ui);  // root
        return;
    }
    if (!g_startAttempted) {
        g_startAttempted = true;
        telim::Credentials creds = telim::readCredentials();
        if (creds.present) {
            g_creds = creds;
            // Multi-account (Completion B): start on the ACTIVE
            // account's own data dir (adoptLegacyDir registered the
            // pre-multi-account dir as the first account).
            const telim::accounts::Account *acc = g_accounts.active();
            g_td.start(creds, acc ? acc->dataDir
                                  : telim::defaultDataDir());
        }
    }

    std::vector<Json> updates = g_td.pollUpdates();
    if (!updates.empty()) applyUpdates(updates);

    // Setup-email lock flow: match the server replies by @extra id.
    {
        std::string emailErr = g_shell.pumpEmailFlow(updates);
        if (!emailErr.empty())
            std::snprintf(g_setupEmailError, sizeof g_setupEmailError, "%s",
                          emailErr.c_str());
    }

    // Phone submit pending after a QR -> phone auth reset: the client
    // has restarted by now, so send the number.
    if (g_phonePending && g_td.authState() == AuthState::WaitPhoneNumber) {
        g_phonePending = false;
        g_td.sendPhoneNumber(g_pendingPhone);
    }

    // Code-screen error: a fresh lastError after a code submit means the
    // code was rejected — clear the boxes and show the error inline.
    if (g_codeSubmitted) {
        std::string err = g_td.lastError();
        if (!err.empty() && err != g_lastSeenError) {
            g_lastSeenError = err;
            g_codeSubmitted = false;
            g_code[0] = '\0';
            std::snprintf(g_codeError, sizeof g_codeError, "%s", err.c_str());
        }
    }

    // Passcode lock replaces the whole content (top overlay slot).
    if (g_shell.locked()) {
        draw_lock_screen(ui);
        draw_settings(ui);
        draw_info_panes(ui);
        draw_features(ui);
        cui_box_end(ui);  // root
        return;
    }
    // Setup-email lock, same slot.
    if (g_shell.emailLock() == telim::shell::Shell::EmailLock::WantEmail ||
        g_shell.emailLock() == telim::shell::Shell::EmailLock::WantCode) {
        draw_setup_email_screen(ui);
        draw_settings(ui);
        draw_info_panes(ui);
        draw_features(ui);
        cui_box_end(ui);  // root
        return;
    }

    AuthState auth = g_td.authState();
    if (auth == AuthState::Ready) {
        if (!g_wasReady) {
            // First Ready: drop the P0 placeholder chats (P1 left them in
            // the list alongside live chats); live chats arrive via
            // updateNewChat from here on.
            g_session.clear();
            g_selected = 0;
            g_selectedChatId = 0;
            // Sign-up profile photo (Completion B): the account was
            // just created in this run — remind once that the photo
            // is set in Settings → My Account.
            if (g_justRegistered) {
                g_justRegistered = false;
                cui_toast_ex(ui,
                             "Account created — set a profile photo in "
                             "Settings → My Account",
                             nullptr);
            }
        }
        g_wasReady = true;
        if (!g_chatsRequested) {
            g_chatsRequested = true;
            g_api.requestChats();
        }
        if (g_shell.autoLockDue()) g_shell.lock();
        // Multi-account (Completion B): keep the active account's
        // label in sync with the logged-in user (the tray menu and
        // window title show it). updateUser arrives asynchronously;
        // the label is set once, when the peer is known.
        if (const telim::accounts::Account *acc = g_accounts.active()) {
            if (acc->label.empty()) {
                if (const telim::data::Peer *me =
                        g_session.peer(g_session.myUserId())) {
                    if (!me->name.empty())
                        g_accounts.updateLabel(acc->id, me->name);
                }
            }
        }
        updateWindowTitle();
        // Tray badge + menu snapshot (main thread pushes, tray reads).
        g_tray.setUnread(unreadForFilter(fluid::ChatFilter::All));
        telim::tray::MenuState ms;
        ms.windowVisible = g_windowVisible;
        ms.locked = g_shell.locked();
        ms.notificationsOn = g_shell.notificationsOn();
        if (g_accounts.accounts().size() > 1) {
            for (const telim::accounts::Account &acc :
                 g_accounts.accounts())
                ms.accounts.push_back(telim::tray::AccountEntry{
                    acc.id, acc.label.empty() ? acc.id : acc.label});
        }
        g_tray.setMenu(ms);
        draw_chat_layout(ui, shell);
        draw_connecting_strip(ui);
    } else {
        if (g_wasReady) clearLiveState();  // logged out / session ended
        if (auth == AuthState::MissingCredentials || auth == AuthState::Unstarted)
            draw_setup(ui);
        else
            draw_login(ui, auth);
    }

    // Terms lock modal (over the content, persistent). confirmBox only
    // renders while *open is true, so raise the flag when terms arrive.
    if (auth == AuthState::Ready) {
        if (!g_td.pendingTerms().id.empty() && !g_termsOpen &&
            !g_termsDeclineOpen && !g_termsDeleteOpen)
            g_termsOpen = true;
        draw_terms_lock(ui);
    }

    // Log-out confirm (from the main menu).
    if (g_logoutConfirmOpen) {
        int r = telim::kit::confirmBox(
            ui, "Log out",
            "Logging out ends this session on this device. Your chats "
            "stay on Telegram's servers.",
            "Log out", "Cancel", true, false, &g_logoutConfirmOpen);
        if (r == 1) g_td.logout();
    }

    draw_settings(ui);
    draw_info_panes(ui);
    draw_features(ui);
    cui_box_end(ui);  // root
}

}  // namespace

int main(int argc, char **argv) {
    g_fluid.load();
    g_shell.load();
    g_settingsStore.load();
    // Batch 11: interface language. TELIM_LANG=<code> overrides the
    // saved choice (dev / screenshots). The bundled or cached pack is
    // painted now; live mode fetches the cloud pack once connected.
    {
        telim::i18n::Controller &lc = telim::i18n::controller();
        std::string code = telim::i18n::legacyLanguageCode(g_settingsStore.language());
        if (const char *tl = std::getenv("TELIM_LANG"); tl && *tl) code = tl;
        telim::i18n::setPersianDigits(
            g_settingsStore.get("persian_digits", "1") != "0");
        if (!telim::i18n::switchLanguage(lc, code, nullptr, true)) {
            // No bundled / cached pack yet: English until the cloud
            // pack arrives (live mode), keeping the user's choice.
            lc.error.clear();
        }
        lc.savedId = code;
        // Later switches (Settings › Language) persist the choice.
        lc.onApplied = [](const std::string &id) {
            if (g_settingsStore.language() != id) {
                g_settingsStore.setLanguage(id);
                g_settingsStore.save();
            }
        };
        g_settingsUi.langSender = [](const telim::Json &r) -> int64_t {
            return g_mock ? 0 : g_api.client().send(r);
        };
    }
    // Multi-account (Completion B): the registry lives in
    // ~/.config/telim/accounts.json. The account base dir is the
    // parent of the TDLib data dir, so a throwaway TELIM_DATA_DIR
    // keeps its accounts next to it instead of in the real home dir.
    // A first run with an existing single-account dir adopts it in
    // place as the first account (no data moved).
    {
        std::string dataDir = telim::defaultDataDir();
        while (!dataDir.empty() && dataDir.back() == '/')
            dataDir.pop_back();
        std::string base = dataDir.substr(0, dataDir.find_last_of('/'));
        if (base.empty()) base = dataDir;
        g_accounts = telim::accounts::AccountManager("", base);
    }
    g_accounts.load();
    if (g_accounts.accounts().empty())
        g_accounts.adoptLegacyDir(telim::defaultDataDir());
    // Mock dev override: TELIM_LOGIN_SCREEN=qr|phone|code|code-sms|email|
    // password|registration renders that login screen with fake data.
    if (const char *ls = std::getenv("TELIM_LOGIN_SCREEN"))
        g_mockLoginScreen = ls;
    // Mock dev data: two pinned chats so the PINNED section is visible.
    seedMockData();
    // Wallet (P3): wire the live TON submit hooks. The wallet UI stays
    // decoupled from TdClient/ApiWrap — these lambdas are the seam
    // between ui/wallet.cpp and the TonWallet manager. In mock mode
    // the hooks stay null and sends are refused honestly.
    g_walletState.submitTransfer =
        [](const telim::walletui::SignedTransfer &t) {
            return g_api.tonWallet().sendTonWalletTransfer(
                t.userId, t.address, t.amountNano, t.comment,
                t.commentEncrypted, t.sendingId, t.regularSignedBase64,
                t.gaslessSignedBase64);
        };
    g_walletState.submitTransaction =
        [](const std::string &regular, const std::string &gasless) {
            return g_api.tonWallet().sendTonWalletTransaction(regular,
                                                             gasless);
        };
    // Send journal persistence: the active account's own data dir
    // (wallet-journal.json next to its TDLib database), so pending
    // sends survive restarts per account. Set once at startup; an
    // account switch mid-session keeps the startup account's path
    // until restart (coordinator follow-up).
    if (const telim::accounts::Account *acc = g_accounts.active())
        g_walletState.journalPath =
            telim::wallet::defaultJournalPath(acc->dataDir);
    g_walletState.requestTonCenter =
        [](const std::string &endpoint, bool isPost,
           const std::string &queryOrPayload) {
            return g_api.tonWallet().sendTonCenterApiRequest(
                endpoint, isPost, queryOrPayload);
        };
    // History + collectibles pages, requested on wallet panel open
    // (live mode only; mock issues nothing). Responses are matched
    // by @extra in applyTonWalletResponse.
    g_walletState.requestHistory =
        [](const std::string &offset, int32_t limit) {
            return g_api.tonWallet().getTonWalletTransactions(
                "", offset, limit);
        };
    g_walletState.requestNfts =
        [](const std::string &offset, int32_t limit) {
            return g_api.tonWallet().getTonWalletNfts(offset, limit);
        };
    // Wallet creation (wallet tail C): createUserTonWallet for the
    // current user + getTonWalletSecretPhrase. In mock mode the UI
    // simulates creation and never calls these hooks.
    g_walletState.createWallet = []() -> int64_t {
        int64_t me = g_session.myUserId();
        if (me == 0) return 0;
        return g_api.tonWallet().createUserTonWallet(me);
    };
    g_walletState.requestSecretPhrase =
        [](const std::string &password) {
            return g_api.tonWallet().getTonWalletSecretPhrase(password);
        };
    // NFT images + pending-tx polling (wallet tail worker C): poll
    // pending journal entries by msg_hash, download collectible
    // thumbnail/image files through the Files manager, and render
    // downloaded paths through the same cached thumbnailTexture
    // path history thumbnails use. updateFile frames are observed
    // by applyTonWalletUpdate without being consumed, so the
    // Session file-progress mirror still receives them. In mock
    // mode the wallet UI never calls these hooks.
    g_walletState.requestTxByMsgHash =
        [](const std::string &msgHashBase64) {
            return g_api.tonWallet()
                .getTonWalletTransactionByMsgHash(msgHashBase64);
        };
    g_walletState.downloadWalletFile =
        [](int32_t fileId, int32_t priority) {
            return g_api.files().downloadFile(fileId, priority, 0, 0,
                                              false);
        };
    g_walletState.textureForPath =
        [](cui_ctx *ui, const std::string &path) {
            return thumbnailTexture(ui, path);
        };
    // P2 media: history thumbnail callback (cached textures) and the
    // stories refresh flag (a getStory response rebuilds the viewer).
    g_historyState.mediaThumbnailFor = historyThumbnail;
    // Batch 4: the stories strip sits between the list search and tabs.
    g_dialogsState.drawBelowSearch = [](cui_ctx *ui) {
        drawStoriesStripInList(ui);
    };
    g_session.bus().subscribe([](const telim::data::Event &e) {
        if (e.type == telim::data::EventType::StoryUpdated)
            g_storiesDirty = true;
    });
    g_audio.init();
    // OCR packaging: probe the platform OCR engine once at startup.
    // The viewer and Settings read the snapshot (media/ocr.h); the
    // probe is display-only — recognition re-probes on demand, so a
    // stale snapshot can only ever show an out-of-date label.
    telim::media::ocrSetStartupEngine(telim::media::ocrProbeEngine());
    for (int i = 1; i < argc; i++)
        if (std::strcmp(argv[i], "--mock") == 0) g_mock = true;
    // Dev overrides for screenshots (mock mode):
    // TELIM_DEBUG_CHAT=<index> selects a chat at startup,
    // TELIM_DEBUG_INSPECTOR=1 opens the info panel,
    // TELIM_DEBUG_TAB=<0-3> picks the shared-media tab,
    // TELIM_DEBUG_VIEWER=photo|video|audio|voice|document|stories|
    //   editor opens that media UI at startup (Media chat / Alice's
    //   stories / the photo fixture).
    if (const char *dc = std::getenv("TELIM_DEBUG_CHAT")) {
        int idx = std::atoi(dc);
        if (idx >= 0 && idx < (int)g_session.chats().size()) {
            selectChat(idx);
            // selectChat is a no-op when idx is already selected, so
            // set the selected chat id explicitly either way (the
            // info panes and inspector read it, not g_selected).
            g_selectedChatId = g_session.chats()[idx].id;
        }
    }
    if (const char *di = std::getenv("TELIM_DEBUG_INSPECTOR")) {
        // Batch 4: a name (members|admins|kick|promote|media|actions|
        // add|block|leave) opens the panel and that state.
        if (std::atoi(di) != 0 || (di[0] && !std::isdigit((unsigned char)di[0])))
            g_fluid.inspectorOpen = true;
        if (di[0] && !std::isdigit((unsigned char)di[0])) g_debugInspector = di;
    }
    if (const char *ds = std::getenv("TELIM_DEBUG_STORIES")) g_debugStories = ds;
    // Batch 5 dev hooks (mock): TELIM_DEBUG_POLLS=results|vote|quiz|
    // explain|checklist|create|quiz-create|checklist-create|
    // create-error|voters|stop, TELIM_DEBUG_SCHEDULED=1|empty|edit|
    // delete|reschedule, TELIM_DEBUG_PINNED=list|unpinall|cycle (1 keeps
    // the old pin-the-first-message hook), TELIM_DEBUG_THREAD=comments|
    // replies|empty.
    if (const char *v = std::getenv("TELIM_DEBUG_POLLS")) g_debugPolls = v;
    if (const char *v = std::getenv("TELIM_DEBUG_SCHEDULED")) g_debugScheduled = v;
    if (const char *v = std::getenv("TELIM_DEBUG_PINNED"); v && std::string(v) != "1")
        g_debugPinned = v;
    if (const char *v = std::getenv("TELIM_DEBUG_THREAD")) g_debugThread = v;
    if (const char *v = std::getenv("TELIM_DEBUG_ADMIN")) g_debugAdmin = v;
    if (const char *v = std::getenv("TELIM_DEBUG_FORUM")) g_debugForum = v;
    if (const char *v = std::getenv("TELIM_DEBUG_PICKER")) g_debugPicker = v;
    // Batch 10 dev hooks (mock): TELIM_DEBUG_TRANSLATE=bar|on|message,
    // TELIM_DEBUG_TRANSCRIBE=pending|done|error, TELIM_DEBUG_SPONSORED=1,
    // TELIM_DEBUG_BOT=start|menu|commands|keyboard|inline|alert.
    if (const char *v = std::getenv("TELIM_DEBUG_TRANSLATE")) g_debugTranslate = v;
    if (const char *v = std::getenv("TELIM_DEBUG_TRANSCRIBE")) g_debugTranscribe = v;
    if (const char *v = std::getenv("TELIM_DEBUG_SPONSORED")) g_debugSponsored = std::string(v) == "1";
    if (const char *v = std::getenv("TELIM_DEBUG_BOT")) g_debugBot = v;
    if (const char *dt = std::getenv("TELIM_DEBUG_TAB")) {
        int tab = std::atoi(dt);
        if (tab >= 0 && tab < 4) g_fluid.inspectorTab = tab;
    }
    if (const char *dv = std::getenv("TELIM_DEBUG_VIEWER")) {
        std::string v = dv;
        if (v == "stories") {
            openStoriesForChat(-2);  // Alice's seeded stories
        } else if (v == "editor") {
            if (!g_fixturesDir.empty())
                openEditorForPath(g_fixturesDir + "/photo.png");
        } else if (const telim::data::Chat *c = g_session.chat(-11)) {
            for (const auto &m : c->messages) {
                if (m.media.kind == v) {
                    openViewerForMessage(m);
                    break;
                }
            }
        }
    }
    // OCR packaging dev overrides (mock-mode screenshots):
    // TELIM_DEBUG_OCR_IMAGE=<png> opens the viewer on that image
    // instead of the Media chat photo; TELIM_DEBUG_OCR=1 runs
    // recognition on the open viewer once it has loaded (see the
    // g_ocrAutoRun check after drawMediaViewer) and opens the OCR
    // panel. The recognised text always comes from the real engine
    // (or the panel shows the honest Unavailable state).
    if (const char *oi = std::getenv("TELIM_DEBUG_OCR_IMAGE")) {
        if (std::filesystem::is_regular_file(oi)) {
            telim::ui::mediaviewer::ViewerItem item;
            item.kind = "photo";
            item.path = oi;
            item.title = "OCR test image";
            item.isLocal = true;
            telim::ui::mediaviewer::openViewer(g_viewer, std::move(item));
        }
    }
    if (std::getenv("TELIM_DEBUG_OCR")) g_ocrAutoRun = true;
    // Profiles + settings tranche dev overrides (mock mode):
    // TELIM_DEBUG_SETTINGS=<section> opens Settings on that screen
    // (e.g. main, privacy, chat, notifications, datastorage, calls,
    // business, credits, folders, experimental),
    // TELIM_DEBUG_PROFILE=<chat index> selects the chat and opens the
    // info panel, TELIM_DEBUG_INFO=<pane> opens that info pane
    // (members, statistics, stories, gifts, requests, downloads,
    // polls, saved, common, similar).
    if (const char *ds = std::getenv("TELIM_DEBUG_SETTINGS")) {
        g_fluid.settingsOpen = true;
        telim::settingsui::Screen s =
            telim::settingsui::screenFromId(ds);
        g_settingsUi.stack = {telim::settingsui::Screen::Main};
        // Batch 9: sub-screens open with their parent underneath
        // (storage / autodl / proxy under Advanced, folder-edit under
        // Folders, exceptions under Notifications).
        using SS = telim::settingsui::Screen;
        if (s == SS::LocalStorage || s == SS::AutoDownload || s == SS::Proxy)
            g_settingsUi.stack.push_back(SS::DataStorage);
        if (s == SS::FolderEdit) {
            g_settingsUi.stack.push_back(SS::Folders);
            int32_t first = g_session.folders().empty()
                                ? 0
                                : g_session.folders().begin()->first;
            telim::settingsx::beginFolderEdit(g_settingsUi.extra, g_session,
                                              first);
        }
        if (s == SS::NotifyExceptions)
            g_settingsUi.stack.push_back(SS::Notifications);
        if (s != telim::settingsui::Screen::Main)
            g_settingsUi.stack.push_back(s);
    }
    // Batch 11 (mock): TELIM_DEBUG_MIXED=1 adds mixed-direction sample
    // messages (Persian, Arabic, Hebrew, mixed Persian/English) to the
    // open chat, for checking per-message direction in any UI language.
    if (g_mock && std::getenv("TELIM_DEBUG_MIXED") && !g_session.chats().empty()) {
        const int64_t chatId = g_session.chats()[(size_t)std::max(0, g_selected)].id;
        const int64_t now = (int64_t)std::time(nullptr);
        struct S { const char *text; bool mine; };
        static const S kSamples[] = {
            {"سلام! پیش‌نویس طرح جدید آماده است.", false},
            {"Great, I'll review it tonight.", true},
            {"این پیام هم فارسی است و هم English دارد: Telim 1.5", false},
            {"Mixed: the word «سلام» means hello.", true},
            {"مرحبا، كيف حالك اليوم؟", false},
            {"שלום, מה שלומך?", false},
            {"۱۲۳ — numbers first, then text", true},
        };
        int i = 0;
        for (const S &smp : kSamples) {
            telim::data::Message m;
            m.id = nextMockMsgId();
            m.chatId = chatId;
            m.text = smp.text;
            m.mine = smp.mine;
            m.date = now - 600 + 60 * (i++);
            m.status = telim::data::Message::Status::Read;
            g_session.addMessage(chatId, m);
        }
    }
    // Batch 9: TELIM_DEBUG_NOTIFY=1 fires one sample notification (to
    // the session bus when there is one, else to the log) and prints
    // every notification decision on stderr.
    if (const char *dn = std::getenv("TELIM_DEBUG_NOTIFY"))
        g_debugNotify = std::atoi(dn) != 0;
    // TELIM_DEBUG_SETTINGS_SEARCH=<query> pre-fills the settings
    // search (headless verification of the search index).
    if (const char *ss = std::getenv("TELIM_DEBUG_SETTINGS_SEARCH")) {
        g_fluid.settingsOpen = true;
        std::snprintf(g_settingsUi.searchBuf,
                      sizeof(g_settingsUi.searchBuf), "%s", ss);
        g_settingsUi.searchQuery = ss;
    }
    // Completion B dev override: TELIM_DEBUG_ACCOUNTS=1 opens the
    // accounts panel at startup (mock-mode screenshots).
    if (const char *da = std::getenv("TELIM_DEBUG_ACCOUNTS")) {
        if (std::atoi(da) != 0) g_accountsOpen = true;
    }
    // Completion B dev override: TELIM_DEBUG_SECRET=1 opens the "New
    // secret chat" contact picker at startup (mock-mode screenshots).
    if (const char *dsec = std::getenv("TELIM_DEBUG_SECRET")) {
        if (std::atoi(dsec) != 0) {
            g_secretBoxState = telim::boxes::PeerListBoxState{};
            g_secretBoxOpen = true;
        }
    }
    if (const char *dp = std::getenv("TELIM_DEBUG_PROFILE")) {
        int idx = std::atoi(dp);
        if (idx >= 0 && idx < (int)g_session.chats().size())
            selectChat(idx);
        g_fluid.inspectorOpen = true;
    }
    if (const char *di2 = std::getenv("TELIM_DEBUG_INFO")) {
        std::string p = di2;
        telim::info::Pane pane = telim::info::Pane::None;
        if (p == "members") pane = telim::info::Pane::Members;
        else if (p == "statistics") pane = telim::info::Pane::Statistics;
        else if (p == "stories") pane = telim::info::Pane::Stories;
        else if (p == "gifts") pane = telim::info::Pane::Gifts;
        else if (p == "requests") pane = telim::info::Pane::Requests;
        else if (p == "downloads") pane = telim::info::Pane::Downloads;
        else if (p == "polls") pane = telim::info::Pane::Polls;
        else if (p == "saved") pane = telim::info::Pane::Saved;
        else if (p == "common") pane = telim::info::Pane::CommonGroups;
        else if (p == "similar") pane = telim::info::Pane::Similar;
        if (pane != telim::info::Pane::None)
            telim::info::openPane(g_infoState, pane, g_selectedChatId);
    }
    // Features tranche dev overrides (mock mode):
    // TELIM_DEBUG_CALL=1 seeds a live 1:1 call and shows its panel
    // (no group panel); TELIM_DEBUG_CALLS=1 seeds a live 1:1 + group
    // call and opens the group panel; TELIM_DEBUG_GROUPCALL=1 opens
    // the group panel only; TELIM_DEBUG_HISTORY=1 opens the
    // calls-history box.
    // Batch 12: the call controller. Live mode sends through TDLib and
    // uses the tgcalls engine when this build has it; mock mode plays
    // the peer locally on the mock engine.
    g_callCtl = std::make_unique<telim::calls::CallController>(
        [](const telim::Json &r) -> int64_t {
            return g_td.available() ? g_td.send(r) : 0;
        },
        g_mock);
    g_callCtl->setHistory(&g_callsState.history);
    telim::calls::setCallController(g_callCtl.get());
    // TELIM_DEBUG_CALL=incoming|outgoing|active|video|ended|rating|group
    // (mock mode; "1" = active) drives the real controller through the
    // scripted mock peer to that state.
    if (const char *dc = std::getenv("TELIM_DEBUG_CALL")) {
        std::string mode = dc;
        telim::calls::seedMockCalls(g_session);
        auto &c = g_callsState.activeCall;
        std::string err;
        int64_t t = 0;
        auto runUntil = [&](auto pred) {
            for (int i = 0; i < 400 && !pred(); i++) g_callCtl->tick(c, t += 50);
        };
        if (mode == "group") {
            telim::calls::seedMockCalls(g_callsState);
            g_callsState.activeCall = telim::calls::Call{};
            g_callsState.showGroupPanel = true;
            g_callsState.showTopBar = true;
        } else if (mode == "incoming") {
            g_callCtl->mockIncoming(c, -2, "Alice", mode == "incoming-video");
        } else if (mode == "outgoing") {
            g_callCtl->startOutgoing(c, -2, "Alice", false, err);
            g_callCtl->setMockPaused(true);
        } else {
            bool video = mode == "video";
            g_callCtl->startOutgoing(c, -2, "Alice", video, err);
            runUntil([&] {
                return c.state == telim::calls::CallState::Ready &&
                       g_callCtl->engine() &&
                       g_callCtl->engine()->state() ==
                           telim::calls::engine::EngineState::Established;
            });
            for (int i = 0; i < 6; i++) g_callCtl->tick(c, t += 70);
            c.startedAt -= 83;  // a call that has been going for a while
            if (mode == "ended" || mode == "rating") {
                g_callCtl->tick(c, t += 50);
                g_callCtl->hangUp(c);
                runUntil([&] {
                    return c.state == telim::calls::CallState::Discarded;
                });
                if (mode == "ended") c.needRating = false;
                if (mode == "rating") g_callsState.rating = 3;
            }
            if (mode == "minimised") g_callsState.callMinimised = true;
        }
    }
    if (std::getenv("TELIM_DEBUG_CALLS")) {
        telim::calls::seedMockCalls(g_callsState);
        telim::calls::seedMockCalls(g_session);
        g_callsState.showGroupPanel = true;
        g_callsState.showTopBar = true;
    }
    if (std::getenv("TELIM_DEBUG_GROUPCALL")) {
        if (g_callsState.activeGroupCall.state ==
            telim::calls::GroupCallState::Idle) {
            telim::calls::seedMockCalls(g_callsState);
            telim::calls::seedMockCalls(g_session);
        }
        g_callsState.showGroupPanel = true;
    }
    if (std::getenv("TELIM_DEBUG_HISTORY")) {
        if (g_callsState.history.empty()) {
            telim::calls::seedMockCalls(g_callsState);
            telim::calls::seedMockCalls(g_session);
        }
        g_callsState.showHistory = true;
    }
    // Completion C dev override (mock mode): TELIM_DEBUG_LIVESTREAM=1
    // opens the live-stream viewer on the demo video as a labelled
    // MOCK stream.
    if (std::getenv("TELIM_DEBUG_LIVESTREAM") && !g_fixturesDir.empty()) {
        g_liveStream.openMock("Demo live stream", "Telegram News",
                              g_fixturesDir + "/video.mp4", 3.0);
        g_liveStream.addChatMessage(
            {"Alice", "Hello from the mock chat!", 0, false});
    }
    // Stream tranche dev override: TELIM_DEBUG_LIVESTREAM_SEGMENTS=1
    // opens the live panel in segment-fed mock mode — the same fetch
    // loop, fed by a locally generated fragmented-MP4 file through
    // canned TDLib-shaped responses (no Telegram involved). =gap
    // delays one segment by 10 s (visible waiting state, then
    // recovery); =drop drops one segment (retry, then resync to the
    // live edge). The stream ends on its own a couple of segments
    // after the last segment, showing the "Stream ended" state.
    if (const char *dls = std::getenv("TELIM_DEBUG_LIVESTREAM_SEGMENTS")) {
        std::string mode = dls;
        std::string srcPath =
            std::filesystem::temp_directory_path().string() +
            "/telim-stream-mock.mp4";
        if (telim::media::writeFragmentedMp4File(srcPath, 320, 240, 3.0)) {
            std::ifstream in(srcPath, std::ios::binary);
            std::vector<uint8_t> bytes(
                (std::istreambuf_iterator<char>(in)),
                std::istreambuf_iterator<char>());
            if (!bytes.empty()) {
                auto src = std::make_unique<
                    telim::ui::livestream::MockSegmentSource>(
                    std::move(bytes), 500, 1700000000000LL);
                telim::ui::livestream::MockSegmentFaults faults;
                if (mode == "gap") {
                    faults.delaySegment = 3;
                    faults.delayTicksMs = 10000;
                } else if (mode == "drop") {
                    faults.dropSegment = 3;
                }
                src->setFaults(faults);
                int64_t nowMs =
                    (int64_t)std::chrono::duration_cast<
                        std::chrono::milliseconds>(
                        std::chrono::steady_clock::now().time_since_epoch())
                        .count();
                src->begin(nowMs);
                g_liveMockSource = std::move(src);
                g_liveMockViewers = true;
                g_liveStream.openSegmentMock(1, "Demo live stream",
                                             "Telegram News");
                g_liveStream.addChatMessage(
                    {"Alice", "Hello from the mock chat!", 0, false});
            }
        }
    }
    // Completion C dev override (mock mode): TELIM_DEBUG_VIDEO_EDITOR=1
    // opens the video editor on the demo clip, so the video/audio
    // timelines can be exercised without a live chat.
    if (std::getenv("TELIM_DEBUG_VIDEO_EDITOR") && !g_fixturesDir.empty())
        openEditorForPath(g_fixturesDir + "/video.mp4");
    // TELIM_DEBUG_PASSKEYS=1 seeds mock passkeys and opens the
    // Passkeys page.
    if (std::getenv("TELIM_DEBUG_PASSKEYS")) {
        telim::webauthn::seedMockPasskeys(g_passkeyState);
        g_passkeyState.pageOpen = true;
    }
    // TELIM_DEBUG_INLINE=<query> seeds mock inline results and opens
    // the results panel; TELIM_DEBUG_ATTACH=1 seeds attach-menu bots.
    if (const char *iq = std::getenv("TELIM_DEBUG_INLINE")) {
        telim::inline_bots::seedMockInlineResults(g_inlineBotsState,
                                                  g_selectedChatId);
        g_inlineBotsState.query.query = iq;
        g_inlineBotsState.resultsPanelOpen = true;
    }
    if (std::getenv("TELIM_DEBUG_ATTACH")) {
        telim::inline_bots::seedMockAttachBots(g_inlineBotsState);
        g_inlineBotsState.attachMenuOpen = true;
    }
    // Boxes-A dev overrides (mock mode): TELIM_DEBUG_REPORT[=
    // options|text|messages|done] opens the report box for the first
    // message of the selected chat (mock reason options; the step
    // argument jumps straight to that step for screenshots);
    // TELIM_DEBUG_UNPIN=1 pins the first message and opens the unpin
    // box; TELIM_DEBUG_CALENDAR=1 opens the calendar jump dialog with
    // mock days from the selected chat; TELIM_DEBUG_GIFS=1 opens the
    // picker on the GIFs tab (saved GIFs seeded in seedMockData);
    // TELIM_DEBUG_STICKERS=1 opens the picker on the Stickers tab
    // (mock set with per-sticker cells seeded in seedMockData).
    // These run before the first frame, so g_selectedChatId may still
    // be 0 unless TELIM_DEBUG_CHAT was passed — fall back to the
    // default-selected chat.
    int64_t boxesAChatId =
        g_selectedChatId != 0
            ? g_selectedChatId
            : (g_selected >= 0 &&
               g_selected < (int)g_session.chats().size()
                   ? g_session.chats()[g_selected].id
                   : 0);
    if (const char *dr = std::getenv("TELIM_DEBUG_REPORT")) {
        if (const telim::data::Chat *c = g_session.chat(boxesAChatId)) {
            if (!c->messages.empty()) {
                openReportBox(boxesAChatId, c->messages.front().id);
                std::string step = dr;
                if (step == "text") {
                    g_reportBox.step =
                        telim::completion::ReportStep::Text;
                    g_reportBox.optionId = "mock-spam";
                    g_reportBox.textOptional = false;
                } else if (step == "messages") {
                    g_reportBox.step =
                        telim::completion::ReportStep::Messages;
                    g_reportBox.optionId = "mock-spam";
                    for (const auto &m : c->messages) {
                        if (g_reportBox.messageChoices.size() >= 5) break;
                        std::string label = m.text;
                        if (label.size() > 80)
                            label = label.substr(0, 80) + "…";
                        if (label.empty()) label = "(message)";
                        g_reportBox.messageChoices.push_back({m.id, label});
                    }
                    g_reportBox.messageSelected.assign(
                        g_reportBox.messageChoices.size(), false);
                } else if (step == "done") {
                    g_reportBox.step = telim::completion::ReportStep::Done;
                }
            }
        }
    }
    if (std::getenv("TELIM_DEBUG_UNPIN")) {
        if (const telim::data::Chat *c = g_session.chat(boxesAChatId)) {
            if (!c->messages.empty()) {
                int64_t mid = c->messages.front().id;
                g_session.applyMessageIsPinned(boxesAChatId, mid, true);
                g_historyState.pinnedMessageId = mid;
                g_historyState.pinnedText = c->messages.front().text;
                // Keep drawHistory from re-requesting (and clearing)
                // the pinned bar for this chat.
                g_historyState.pinnedRequestedForChat = boxesAChatId;
                openUnpinBox(boxesAChatId, mid);
            }
        }
    }
    if (std::getenv("TELIM_DEBUG_REPORT_PHOTO"))
        openReportPhotoBox(boxesAChatId);
    if (std::getenv("TELIM_DEBUG_UNPIN_ALL")) {
        if (const telim::data::Chat *c = g_session.chat(boxesAChatId)) {
            if (!c->messages.empty()) {
                int64_t mid = c->messages.front().id;
                g_session.applyMessageIsPinned(boxesAChatId, mid, true);
                g_historyState.pinnedMessageId = mid;
                g_historyState.pinnedText = c->messages.front().text;
                g_historyState.pinnedRequestedForChat = boxesAChatId;
                openUnpinAllBox(boxesAChatId);
            }
        }
    }
    if (std::getenv("TELIM_DEBUG_CALENDAR")) {
        if (const telim::data::Chat *c = g_session.chat(boxesAChatId)) {
            telim::completion::seedCalendarDays(g_historyState.calendar,
                                                c->messages);
            g_historyState.calendar.open = true;
            g_historyState.calendar.chatId = boxesAChatId;
        }
    }
    if (std::getenv("TELIM_DEBUG_GIFS")) {
        g_historyState.pickerOpen = true;
        g_historyState.picker.tab = telim::chathelpers::PickerTab::Gifs;
        telim::completion::seedMockGifResults(g_gifTab);
    }
    if (std::getenv("TELIM_DEBUG_STICKERS")) {
        g_historyState.pickerOpen = true;
        g_historyState.picker.tab = telim::chathelpers::PickerTab::Stickers;
    }
    // TELIM_DEBUG_WIDGET=1 seeds the mock widget and opens the bubble;
    // TELIM_DEBUG_BOTWIDGET=<bot name> opens the bot profile widget
    // page.
    if (std::getenv("TELIM_DEBUG_WIDGET")) {
        telim::tgw::seedMockWidget(g_tgwState, 1);
        g_tgwState.bubbleOpen = true;
    }
    if (const char *bw = std::getenv("TELIM_DEBUG_BOTWIDGET")) {
        telim::tgw::seedMockWebApp(g_tgwState);
        g_tgwState.profilePage.open = true;
        g_tgwState.profilePage.botName = bw;
        g_tgwState.profilePage.hasMiniApp = true;
    }
    // TELIM_DEBUG_PASSPORT=1 seeds the mock Passport form (optional
    // TELIM_DEBUG_PASSPORT_SCREEN=ask|create|error|edit-doc|
    // edit-contact forces the screen, TELIM_DEBUG_PASSPORT_BOX=
    // type|delete|verify-phone|verify-email|setup forces the box).
    if (std::getenv("TELIM_DEBUG_PASSPORT")) {
        telim::passport::seedMockPassport(g_passportState);
        if (const char *ps = std::getenv("TELIM_DEBUG_PASSPORT_SCREEN")) {
            std::string s = ps;
            using telim::passport::PassportScreen;
            if (s == "ask") g_passportState.screen = PassportScreen::AskPassword;
            else if (s == "create") g_passportState.screen = PassportScreen::CreatePassword;
            else if (s == "error") g_passportState.screen = PassportScreen::CriticalError;
            else if (s == "edit-doc") g_passportState.screen = PassportScreen::EditDocument;
            else if (s == "edit-contact") g_passportState.screen = PassportScreen::EditContact;
        }
        if (const char *pb = std::getenv("TELIM_DEBUG_PASSPORT_BOX")) {
            std::string b = pb;
            using telim::passport::PassportBox;
            if (b == "type") g_passportState.box = PassportBox::DocTypeChooser;
            else if (b == "delete") g_passportState.box = PassportBox::DeleteConfirm;
            else if (b == "verify-phone") g_passportState.box = PassportBox::VerifyPhone;
            else if (b == "verify-email") g_passportState.box = PassportBox::VerifyEmail;
            else if (b == "setup") g_passportState.box = PassportBox::CloudPasswordSetup;
        }
    }
    // TELIM_DEBUG_PAYMENT=1 seeds a mock checkout; =stars seeds the
    // Stars box; =receipt seeds a checkout and opens its receipt.
    // Batch 13: TELIM_DEBUG_PREMIUM=<premium|giftcode|giveaway|stars|
    // subscriptions|buystars|paidreaction|paidmedia|boosts|business|
    // chatbot|quickreplies|greeting|away|giftpremium|launchgiveaway|
    // invoice|receipt> opens that dialog over mock data.
    if (const char *pv = std::getenv("TELIM_DEBUG_PREMIUM"); pv && *pv) {
        if (!telim::premium::openDebug(g_premium, pv, batch10Sender()))
            std::fprintf(stderr, "TELIM_DEBUG_PREMIUM: unknown value %s\n", pv);
    }
    if (const char *pm = std::getenv("TELIM_DEBUG_PAYMENT")) {
        std::string m = pm;
        if (m == "stars") {
            telim::payments::seedMockStarsPayment(g_paymentState);
        } else if (m == "receipt") {
            telim::payments::seedMockPayment(g_paymentState);
            telim::payments::openPaymentReceipt(g_paymentState, -2, 1);
        } else {
            telim::payments::seedMockPayment(g_paymentState);
        }
    }
    // TELIM_DEBUG_IV=<url> opens the Instant View reader (mock article
    // in mock mode); TELIM_DEBUG_IV_FILE=<path.md> loads a local
    // Markdown file instead.
    if (const char *iv = std::getenv("TELIM_DEBUG_IV")) {
        telim::iv::openInstantView(g_ivState, g_td, iv, g_mock);
        if (g_mock) telim::iv::seedMockInstantView(g_ivState);
        g_ivState.open = true;
    }
    if (const char *ivf = std::getenv("TELIM_DEBUG_IV_FILE")) {
        telim::iv::IvPage page;
        std::string loadError;
        if (telim::iv::loadLocalMarkdownFile(ivf, page, loadError)) {
            g_ivState = telim::iv::IvState{};
            g_ivState.page = page;
            g_ivState.url = ivf;
            g_ivState.open = true;
        }
    }
    // TELIM_DEBUG_EXPORT=1 opens the full export panel;
    // TELIM_DEBUG_EXPORT_CHAT=<chat index> opens the single-chat
    // variant for that chat.
    if (std::getenv("TELIM_DEBUG_EXPORT")) {
        telim::exporter::seedMockExport(g_exportState);
        g_exportState.open = true;
    }
    if (const char *ec = std::getenv("TELIM_DEBUG_EXPORT_CHAT")) {
        int idx = std::atoi(ec);
        telim::exporter::seedMockExport(g_exportState);
        g_exportState.scope = telim::exporter::ExportScope::SingleChat;
        if (idx >= 0 && idx < (int)g_session.chats().size()) {
            g_exportState.options.singleChatId =
                g_session.chats()[idx].id;
            g_exportState.options.singleChatTitle =
                g_session.chats()[idx].title;
        }
        g_exportState.open = true;
    }
    // Statistics triggers below seed by chat id: resolve the selected
    // chat id here, the same way the frame() backstop does — at
    // trigger time g_selectedChatId is still 0, so seeding with it
    // stored the mock statistics under key 0 and the pages (which
    // read the draw-time selected id) found nothing.
    if (g_selectedChatId == 0 && !g_session.chats().empty() &&
        g_selected >= 0 && g_selected < (int)g_session.chats().size())
        g_selectedChatId = g_session.chats()[g_selected].id;
    // TELIM_DEBUG_STATS=1 opens the statistics full page;
    // TELIM_DEBUG_STATS_MSG=<chat index>:<message id> opens the
    // message statistics page; TELIM_DEBUG_STATS_REVENUE=<chat index>
    // (0 = own Stars/Gram revenue) opens the revenue page.
    if (std::getenv("TELIM_DEBUG_STATS")) {
        telim::info::seedMockStatistics(g_statsPageState, g_session,
                                        g_selectedChatId);
        g_statsPageState.open = true;
        g_statsOpen = 1;
    }
    if (const char *sm = std::getenv("TELIM_DEBUG_STATS_MSG")) {
        int ci = 0;
        long midLong = 0;
        if (std::sscanf(sm, "%d:%ld", &ci, &midLong) == 2) {
            int64_t mid = midLong;
            int64_t cid = g_selectedChatId;
            if (ci >= 0 && ci < (int)g_session.chats().size())
                cid = g_session.chats()[ci].id;
            telim::info::seedMockStatistics(g_statsPageState, g_session,
                                            cid);
            g_statsMessageId = mid;
            g_statsPageState.open = true;
            g_statsOpen = 2;
        }
    }
    if (const char *sr = std::getenv("TELIM_DEBUG_STATS_REVENUE")) {
        int ci = std::atoi(sr);
        int64_t cid = 0;
        if (ci > 0 && ci < (int)g_session.chats().size())
            cid = g_session.chats()[ci].id;
        telim::info::seedMockStatistics(g_statsPageState, g_session, cid);
        g_statsRevenueChatId = cid;
        g_statsPageState.open = true;
        g_statsOpen = 3;
    }
    // TELIM_DEBUG_WALLET=<value> opens a wallet screen (mock-seeded);
    // values are documented on openWalletDebug() in src/ui/wallet.h.
    // TELIM_DEBUG_NEWS=<value> seeds mock News and opens the section
    // (1/for-you, added, settings, interests) — see
    // applyNewsDebugTrigger() in src/ui/news.h.
    if (const char *dw = std::getenv("TELIM_DEBUG_WALLET"))
        telim::walletui::openWalletDebug(g_walletState, dw);
    if (telim::newsui::newsDebugEnvSet())
        telim::newsui::applyNewsDebugTrigger(g_news, g_newsUi);
    // Fluid pack dev override: TELIM_DEBUG_WALLPAPER=flow|orbit|doodle|
    // mesh picks the chat-background wallpaper for this run (not saved).
    if (const char *wp = std::getenv("TELIM_DEBUG_WALLPAPER")) {
        std::string w = wp;
        if (w == "flow" || w == "orbit" || w == "doodle" || w == "mesh")
            g_fluid.wallpaper = w;
    }
    // Chat-list batch 1 dev override (mock mode only, for screenshots):
    // TELIM_DEBUG_CHATLIST=
    //   demo          run a few list actions through the real plan path
    //                 (archive Bob, pin Dave and move him to the top,
    //                 mark Alice unread, mute BotFather for 1 hour);
    //   menu          open Family Group's row menu;
    //   delete        open the delete-chat confirmation for Alice
    //                 (with "Also delete for Alice");
    //   leave         open the leave confirmation for Family Group;
    //   deletegroup   open "Delete group" for Design Team (owner).
    if (g_mock) {
        if (const char *dl = std::getenv("TELIM_DEBUG_CHATLIST")) {
            std::string v = dl;
            using telim::menu::MenuAction;
            namespace ca = telim::chat_actions;
            auto run = [](int64_t id, MenuAction a) {
                ca::applyPlan(g_session, ca::planMenuAction(g_session, id, a),
                              (int64_t)std::time(nullptr));
            };
            if (v == "demo") {
                run(-5, MenuAction::kArchive);
                run(-10, MenuAction::kPin);
                run(-10, MenuAction::kMovePinnedUp);
                run(-10, MenuAction::kMovePinnedUp);
                run(-10, MenuAction::kMovePinnedUp);
                run(-2, MenuAction::kMarkUnread);
                ca::applyPlan(g_session, ca::planMute(-7, 3600),
                              (int64_t)std::time(nullptr));
            } else if (v == "menu") {
                g_debugOpenRowMenuChat = -3;
            } else if (v == "delete" || v == "leave" || v == "deletegroup") {
                int64_t id = v == "delete" ? -2 : v == "leave" ? -3 : -6;
                ca::ConfirmKind k = v == "delete" ? ca::ConfirmKind::DeleteChat
                                    : v == "leave"
                                        ? ca::ConfirmKind::Leave
                                        : ca::ConfirmKind::DeleteForEveryone;
                if (const telim::data::Chat *c = g_session.chat(id))
                    g_chatConfirm = ca::openConfirm(*c, k);
            }
        }
    }
    // History batch 2 dev overrides (mock mode only, for screenshots):
    // TELIM_DEBUG_THEME=dark|light forces the theme;
    // TELIM_DEBUG_HISTORY_CORE=select   selects three messages (toolbar);
    //                          jump     jumps to the (unloaded) pinned
    //                                   message, as a strip click does;
    //                          top      scrolls to the top, so older
    //                                   pages load from the mock archive.
    if (const char *th = std::getenv("TELIM_DEBUG_THEME")) {
        g_settingsStore.setDark(std::string(th) == "dark");
        g_fluid.dark = g_settingsStore.dark();
    }
    if (g_mock) {
        if (const char *hc = std::getenv("TELIM_DEBUG_HISTORY_CORE"))
            g_debugHistoryCore = hc;
        if (const char *dc = std::getenv("TELIM_DEBUG_COMPOSER"))
            g_debugComposer = dc;
        if (const char *ds = std::getenv("TELIM_DEBUG_SEARCH"))
            g_debugSearch = ds;
    }
    // Completion tranche dev override (mock mode only):
    // TELIM_DEBUG_COMPLETION=search|react|schedule|mute|sendfiles|
    // share|pin|delete|gif|masks opens that new UI at startup so it
    // can be screenshotted without a network. The boxes target
    // Alice's chat (TELIM_DEBUG_CHAT=1, id -2); search prefills query
    // "you" with its window results selected.
    if (g_mock) {
        if (const char *dc = std::getenv("TELIM_DEBUG_COMPLETION")) {
            std::string v = dc;
            const int64_t alice = -2;
            if (v == "search") {
                g_historyState.search.active = true;
                std::strncpy(g_historyState.search.query, "you",
                             sizeof g_historyState.search.query - 1);
                g_historyState.searchChatId = alice;
                if (const telim::data::Chat *c = g_session.chat(alice)) {
                    g_historyState.search.results =
                        telim::completion::searchInWindow(*c, "you");
                    g_historyState.search.selected = 0;
                    g_historyState.highlightMessageId =
                        telim::completion::searchCurrentMessageId(
                            g_historyState.search);
                }
            } else if (v == "react") {
                g_reactPicker.open = true;
                g_reactPicker.chatId = alice;
                g_reactPicker.messageId = 2;
            } else if (v == "schedule") {
                g_schedulePicker.open = true;
                g_schedulePicker.preset =
                    telim::completion::SchedulePreset::TomorrowMorning;
                g_schedulePicker.text = "Scheduled hello";
            } else if (v == "mute") {
                g_mutePicker.open = true;
                g_mutePicker.chatId = alice;
            } else if (v == "sendfiles") {
                g_sendFiles.open = true;
                g_sendFiles.chatId = alice;
                telim::completion::sendFilesAdd(g_sendFiles,
                                                "/tmp/shot-photo.jpg");
                telim::completion::sendFilesAdd(g_sendFiles,
                                                "/tmp/shot-doc.pdf");
            } else if (v == "share") {
                g_shareBox.open = true;
                g_shareBox.fromChatId = alice;
                g_shareBox.messageId = 2;
            } else if (v == "pin") {
                g_pinBox.open = true;
                g_pinBox.chatId = alice;
                g_pinBox.messageId = 2;
            } else if (v == "delete") {
                g_deleteBox.open = true;
                g_deleteBox.chatId = alice;
                g_deleteBox.messageId = 3;
                g_deleteBox.mine = true;
            } else if (v == "gif" || v == "masks") {
                g_historyState.pickerOpen = true;
                g_historyState.picker.tab =
                    v == "gif" ? telim::chathelpers::PickerTab::Gifs
                               : telim::chathelpers::PickerTab::Masks;
            }
        }
    }
    // Boxes B tranche dev overrides (mock mode only): one trigger
    // per box so headless screenshots can open them without a
    // network. TELIM_DEBUG_RINGTONES=1 opens the ringtones box;
    // TELIM_DEBUG_TTL=1 opens the account self-destruction box
    // (=sessions opens the sessions-TTL half);
    // TELIM_DEBUG_USERNAME=1 opens the username box;
    // TELIM_DEBUG_TRANSLATE=1 opens the translate box on Alice's
    // message 2 with its canned French result;
    // TELIM_DEBUG_URLAUTH=1 opens the login-confirm box (=phone the
    // phone-share confirm, =link the open-link confirm).
    if (g_mock) {
        if (std::getenv("TELIM_DEBUG_RINGTONES")) {
            g_ringtonesBox = telim::boxesb::RingtonesState{};
            g_ringtonesBox.open = true;
            telim::boxesb::seedMockRingtones(g_ringtonesBox);
        }
        if (const char *ttl = std::getenv("TELIM_DEBUG_TTL")) {
            g_selfDestructBox = telim::boxesb::SelfDestructState{};
            g_selfDestructBox.open = true;
            g_selfDestructBox.kind =
                std::string(ttl) == "sessions"
                    ? telim::boxesb::SelfDestructKind::Sessions
                    : telim::boxesb::SelfDestructKind::Account;
            telim::boxesb::seedMockSelfDestruct(g_selfDestructBox);
        }
        if (std::getenv("TELIM_DEBUG_USERNAME")) {
            g_usernameBox = telim::boxesb::UsernameState{};
            g_usernameBox.open = true;
            telim::boxesb::seedMockUsername(g_usernameBox);
            // Show a new name being checked (available) rather than
            // the unchanged current one, so the screenshot shows the
            // green available state with Save enabled.
            std::snprintf(g_usernameBox.field,
                          sizeof g_usernameBox.field, "newname123");
            g_usernameBox.fieldPrev.clear();
        }
        if (const char *tr = std::getenv("TELIM_DEBUG_TRANSLATE");
            tr && std::string(tr) == "1") {  // batch 10 uses bar|on|message
            g_translateBox = telim::boxesb::TranslateState{};
            g_translateBox.open = true;
            telim::boxesb::seedMockTranslate(
                g_translateBox, -2, 2,
                "The chat component looks perfect for Telim");
        }
        if (const char *ua = std::getenv("TELIM_DEBUG_URLAUTH")) {
            std::string v = ua;
            g_urlAuthBox = telim::boxesb::UrlAuthState{};
            g_urlAuthBox.open = true;
            if (v == "phone")
                telim::boxesb::seedMockUrlAuthPhone(g_urlAuthBox,
                                                    "ExampleBot");
            else if (v == "link")
                telim::boxesb::seedMockUrlAuthLink(
                    g_urlAuthBox, "https://example.com/login");
            else
                telim::boxesb::seedMockUrlAuthLogin(g_urlAuthBox);
        }
    // Boxes group C dev overrides (mock mode only): one trigger per
    // box/screen, each seeding mock data and opening that box so it can
    // be screenshotted without a network.
        if (std::getenv("TELIM_DEBUG_STORY_DRAFT")) {
            telim::boxes_c::seedMockStoryDrafts(g_boxesCState.storyDraft);
            g_boxesCState.storyDraft.draftsPath =
                telim::boxes_c::defaultStoryDraftsPath("mock");
            g_boxesCState.storyDraft.loadedFromDisk = true;
        }
        if (std::getenv("TELIM_DEBUG_STORY_PRIVACY"))
            telim::boxes_c::seedMockStoryPrivacy(g_boxesCState.storyPrivacy);
        if (std::getenv("TELIM_DEBUG_REACTIONS_SETTINGS"))
            telim::boxes_c::seedMockReactionsSettings(g_boxesCState.reactions);
        if (const char *sg = std::getenv("TELIM_DEBUG_STAR_GIFT")) {
            telim::boxes_c::seedMockStarGifts(g_boxesCState.starGift);
            std::string mode = sg;
            if (mode == "auction") g_boxesCState.starGift.mode = 1;
            else if (mode == "craft") g_boxesCState.starGift.mode = 2;
            else if (mode == "onchain") g_boxesCState.starGift.mode = 3;
        }
        if (std::getenv("TELIM_DEBUG_STICKER_CREATOR"))
            telim::boxes_c::seedMockStickerCreator(g_boxesCState.stickerCreator);
        if (std::getenv("TELIM_DEBUG_OWNER"))
            telim::boxes_c::seedMockFutureOwner(g_boxesCState.futureOwner);
    }
    cui_app_desc desc{};
    desc.title = "Telim";
    desc.width = 1440;   // Fluid reference size
    desc.height = 900;
    // Headless verification: CUI's built-in screenshot
    // (CUI_SCREENSHOT=<path>, CUI_SCREENSHOT_FRAMES=N, default 90)
    // saves a PNG and quits. CUI only redraws on X events by default,
    // so an idle headless run would never advance to the screenshot
    // frame — force continuous rendering while it is armed.
    if (std::getenv("CUI_SCREENSHOT")) desc.continuous = true;
    // Restore the saved window geometry (shell.conf).
    cui_window_placement savedPlacement{};
    {
        telim::shell::Shell::Geometry geo = g_shell.geometry();
        if (geo.hasPosition && geo.width >= 560 && geo.height >= 460) {
            savedPlacement.x = geo.x;
            savedPlacement.y = geo.y;
            savedPlacement.width = geo.width;
            savedPlacement.height = geo.height;
            savedPlacement.state = geo.maximized ? CUI_WINDOW_MAXIMIZED : CUI_WINDOW_NORMAL;
            savedPlacement.has_position = true;
            desc.placement = &savedPlacement;
        }
    }
    // Tray-only work mode starts with the window hidden.
    if (g_shell.workMode() == telim::shell::WorkMode::TrayOnly) desc.hidden = true;
    // Dev override for responsive screenshots: TELIM_WINDOW=1024x768.
    const char *winSize = std::getenv("TELIM_WINDOW");
    if (winSize) {
        int w = 0, h = 0;
        if (std::sscanf(winSize, "%dx%d", &w, &h) == 2 && w >= 560 && h >= 460) {
            desc.width = w;
            desc.height = h;
        }
    }
    desc.min_width = 560;  // DESIGN_SYSTEM.md suggested minimum
    desc.min_height = 460;
    desc.accent = CUI_ACCENT_BLUE;
    desc.theme = g_fluid.dark ? CUI_THEME_DARK : CUI_THEME_LIGHT;
    desc.app_id = "org.zeroexlive.Telim";
    int rc = cui_app_run(&desc, frame, nullptr);
    // Close the TDLib client while all statics are still alive: leaving
    // this to the global TdClient destructor races TDLib's own static
    // teardown (its ClientManager can be destroyed first, and a
    // td_receive racing that destruction aborts/segfaults the process).
    g_td.stop();
    // Same for the audio engine: its playback thread is a TU static in
    // audio.cpp, and if that static's destructor runs before
    // ~AudioEngine, the joinable thread is destroyed and std::terminate
    // fires (seen in the video-viewer screenshot run, 9 Dec 2026 —
    // video audio feeds the engine via feedChunk, so the thread was
    // running; photo/editor runs never start it and never crashed).
    g_audio.shutdown();
    return rc;
}
