// Telim — stories strip + own-story management, see stories_strip.h.
#include "stories_strip.h"
#include "ui/i18n.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include <cui/cui_icons.h>

#include "ui/fluid/theme.h"

namespace telim::ui::storystrip {

namespace {

constexpr float kPi = 3.14159265358979f;

Json obj(const char *type) {
    Json j = Json::makeObj();
    j.set("@type", Json::makeStr(type));
    return j;
}

int64_t fInt(const Json &o, const char *k) {
    const Json *v = o.find(k);
    return v ? v->asInt() : 0;
}

std::string fStr(const Json &o, const char *k) {
    const Json *v = o.find(k);
    return v ? v->asString() : std::string();
}

bool fBool(const Json &o, const char *k) {
    const Json *v = o.find(k);
    return v && v->type == Json::Type::Bool && v->boolean;
}

std::string lower(std::string s) {
    for (char &c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

}  // namespace

// ------------------------------------------------------------------ rings
int RingInfo::unseen() const {
    return (int)std::count(seen.begin(), seen.end(), false);
}

RingInfo ringFor(const std::vector<data::Story> &stories) {
    std::vector<data::Story> sorted = stories;
    std::sort(sorted.begin(), sorted.end(),
              [](const data::Story &a, const data::Story &b) {
                  return a.date != b.date ? a.date < b.date : a.id < b.id;
              });
    RingInfo r;
    for (const data::Story &s : sorted) r.seen.push_back(s.isRead);
    return r;
}

RingKind ringKind(const RingInfo &ring) {
    if (ring.empty()) return RingKind::None;
    return ring.unseen() > 0 ? RingKind::Unseen : RingKind::Seen;
}

std::vector<Arc> ringArcs(const RingInfo &ring, float gap) {
    std::vector<Arc> out;
    int n = ring.segments();
    if (n == 0) return out;
    if (n == 1) {
        out.push_back(Arc{0, 2 * kPi, ring.seen[0]});
        return out;
    }
    int shown = std::min(n, kMaxSegments);
    // With more stories than arcs, the first arcs stand for the oldest
    // stories one-to-one and the last arc stands for the rest: it is
    // seen only when every remaining story is.
    float step = 2 * kPi / shown;
    for (int i = 0; i < shown; i++) {
        bool seen = ring.seen[i];
        if (i == shown - 1)
            for (int k = i; k < n; k++) seen = seen && ring.seen[k];
        Arc a;
        a.a0 = i * step + gap * 0.5f;
        a.a1 = (i + 1) * step - gap * 0.5f;
        a.seen = seen;
        out.push_back(a);
    }
    return out;
}

// ------------------------------------------------------------------ strip
std::vector<Entry> stripEntries(const data::Session &session,
                                int64_t selfChatId, bool hidden) {
    std::vector<Entry> out;
    for (int64_t chatId : session.chatsWithStories()) {
        if (chatId == selfChatId) continue;
        const data::Chat *c = session.chat(chatId);
        bool isHidden = c && c->storiesHidden;
        if (isHidden != hidden) continue;
        std::vector<data::Story> stories = session.storiesForChat(chatId);
        if (stories.empty()) continue;
        Entry e;
        e.chatId = chatId;
        e.name = c ? c->title : ("Chat " + std::to_string(chatId));
        e.ring = ringFor(stories);
        for (const data::Story &s : stories)
            e.latestDate = std::max(e.latestDate, s.date);
        e.order = c ? c->storiesOrder : 0;
        e.hidden = isHidden;
        out.push_back(std::move(e));
    }
    std::sort(out.begin(), out.end(), [](const Entry &a, const Entry &b) {
        bool ua = a.ring.unseen() > 0, ub = b.ring.unseen() > 0;
        if (ua != ub) return ua;
        if (a.order != b.order) return a.order > b.order;
        if (a.latestDate != b.latestDate) return a.latestDate > b.latestDate;
        return a.chatId < b.chatId;
    });
    return out;
}

int stripVisibleTiles(float width, float tileW, float gap) {
    if (tileW <= 0) return 1;
    int n = (int)std::floor((width + gap) / (tileW + gap));
    return std::max(1, n);
}

// --------------------------------------------------------------- posting
const char *privacyLabel(Privacy p) {
    switch (p) {
        case Privacy::Everyone: return "Everyone";
        case Privacy::Contacts: return "My contacts";
        case Privacy::CloseFriends: return "Close friends";
    }
    return "Everyone";
}

std::string storyMediaKind(const std::string &path) {
    size_t dot = path.find_last_of('.');
    if (dot == std::string::npos) return "";
    std::string ext = lower(path.substr(dot + 1));
    if (ext == "jpg" || ext == "jpeg" || ext == "png" || ext == "webp")
        return "photo";
    if (ext == "mp4" || ext == "mov" || ext == "webm" || ext == "m4v")
        return "video";
    return "";
}

std::string validatePostDraft(const PostDraft &d, bool fileExists,
                              bool premium) {
    if (d.mediaPath.empty()) return "Choose a photo or video first.";
    if (storyMediaKind(d.mediaPath).empty())
        return "Stories take a photo (JPG, PNG, WebP) or a video (MP4, MOV, WebM).";
    if (!fileExists) return "That file doesn't exist.";
    // story_caption_length_max is a server option (1024 for Premium,
    // 200 otherwise per the app config defaults); count code points.
    size_t cps = 0;
    for (unsigned char c : d.caption)
        if ((c & 0xC0) != 0x80) cps++;
    size_t cap = premium ? 2048 : 200;
    if (cps > cap)
        return "Caption is too long (" + std::to_string(cps) + "/" +
               std::to_string(cap) + ").";
    bool okPeriod = false;
    for (int h : kPeriods) okPeriod = okPeriod || h == d.periodHours;
    if (!okPeriod) return "Pick 6, 12, 24 or 48 hours.";
    if (d.periodHours != 24 && !premium)
        return "Only 24 hours is available without Telegram Premium.";
    return "";
}

Json postStoryRequest(int64_t chatId, const PostDraft &d) {
    Json r = obj("postStory");
    r.set("chat_id", Json::makeInt(chatId));
    Json file = obj("inputFileLocal");
    file.set("path", Json::makeStr(d.mediaPath));
    Json content;
    if (storyMediaKind(d.mediaPath) == "video") {
        content = obj("inputStoryContentVideo");
        content.set("video", file);
        content.set("added_sticker_file_ids", Json::makeArr());
        content.set("duration", Json::makeNum(d.videoDuration));
        content.set("cover_frame_timestamp", Json::makeNum(0));
        content.set("is_animation", Json::makeBool(false));
    } else {
        content = obj("inputStoryContentPhoto");
        content.set("photo", file);
        content.set("added_sticker_file_ids", Json::makeArr());
    }
    r.set("content", content);
    Json areas = obj("inputStoryAreas");
    areas.set("areas", Json::makeArr());
    r.set("areas", areas);
    Json caption = obj("formattedText");
    caption.set("text", Json::makeStr(d.caption));
    caption.set("entities", Json::makeArr());
    r.set("caption", caption);
    r.set("music", Json());  // null: no music
    Json privacy;
    switch (d.privacy) {
        case Privacy::Everyone:
            privacy = obj("storyPrivacySettingsEveryone");
            privacy.set("except_user_ids", Json::makeArr());
            break;
        case Privacy::Contacts:
            privacy = obj("storyPrivacySettingsContacts");
            privacy.set("except_user_ids", Json::makeArr());
            break;
        case Privacy::CloseFriends:
            privacy = obj("storyPrivacySettingsCloseFriends");
            break;
    }
    r.set("privacy_settings", privacy);
    r.set("album_ids", Json::makeArr());
    r.set("active_period", Json::makeInt((int64_t)d.periodHours * 3600));
    r.set("from_story_full_id", Json());
    r.set("is_posted_to_chat_page", Json::makeBool(d.postToProfile));
    r.set("protect_content", Json::makeBool(d.protectContent));
    return r;
}

Json deleteStoryRequest(int64_t chatId, int32_t storyId) {
    Json r = obj("deleteStory");
    r.set("story_poster_chat_id", Json::makeInt(chatId));
    r.set("story_id", Json::makeInt(storyId));
    return r;
}

Json togglePostedToProfileRequest(int64_t chatId, int32_t storyId,
                                  bool posted) {
    Json r = obj("toggleStoryIsPostedToChatPage");
    r.set("story_poster_chat_id", Json::makeInt(chatId));
    r.set("story_id", Json::makeInt(storyId));
    r.set("is_posted_to_chat_page", Json::makeBool(posted));
    return r;
}

Json setStoriesHiddenRequest(int64_t chatId, bool hidden) {
    Json r = obj("setChatActiveStoriesList");
    r.set("chat_id", Json::makeInt(chatId));
    r.set("story_list", obj(hidden ? "storyListArchive" : "storyListMain"));
    return r;
}

Json storyViewersRequest(int64_t chatId, int32_t storyId,
                         const std::string &offset, int limit) {
    Json r = obj("getChatStoryInteractions");
    r.set("story_poster_chat_id", Json::makeInt(chatId));
    r.set("story_id", Json::makeInt(storyId));
    r.set("reaction_type", Json());  // null: every interaction
    r.set("prefer_forwards", Json::makeBool(false));
    r.set("offset", Json::makeStr(offset));
    r.set("limit", Json::makeInt(limit));
    return r;
}

Json archivedStoriesRequest(int64_t chatId, int32_t fromStoryId, int limit) {
    Json r = obj("getChatArchivedStories");
    r.set("chat_id", Json::makeInt(chatId));
    r.set("from_story_id", Json::makeInt(fromStoryId));
    r.set("limit", Json::makeInt(limit));
    return r;
}

Json openStoryRequest(int64_t chatId, int32_t storyId) {
    Json r = obj("openStory");
    r.set("story_poster_chat_id", Json::makeInt(chatId));
    r.set("story_id", Json::makeInt(storyId));
    return r;
}

Json loadActiveStoriesRequest(bool archive) {
    Json r = obj("loadActiveStories");
    r.set("story_list", obj(archive ? "storyListArchive" : "storyListMain"));
    return r;
}

// ---------------------------------------------------------------- viewers
ViewersPage parseStoryInteractions(const Json &o, const data::Session &session) {
    ViewersPage p;
    p.total = (int)fInt(o, "total_count");
    p.reactions = (int)fInt(o, "total_reaction_count");
    p.nextOffset = fStr(o, "next_offset");
    const Json *arr = o.find("interactions");
    if (!arr || !arr->isArray()) return p;
    for (const Json &it : arr->arr) {
        Viewer v;
        if (const Json *actor = it.find("actor_id")) {
            v.userId = fInt(*actor, "user_id");
            if (v.userId == 0) v.userId = fInt(*actor, "chat_id");
        }
        v.date = fInt(it, "interaction_date");
        if (const Json *type = it.find("type")) {
            if (const Json *rt = type->find("chosen_reaction_type"))
                v.reaction = fStr(*rt, "emoji");
        }
        if (const data::Peer *peer = session.peer(v.userId)) v.name = peer->name;
        if (v.name.empty()) {
            if (const data::Chat *c = session.chat(v.userId)) v.name = c->title;
        }
        if (v.name.empty()) v.name = "User " + std::to_string(v.userId);
        p.viewers.push_back(std::move(v));
    }
    return p;
}

std::vector<ArchivedStory> parseStories(const Json &o) {
    std::vector<ArchivedStory> out;
    const Json *arr = o.find("stories");
    if (!arr || !arr->isArray()) return out;
    for (const Json &s : arr->arr) {
        ArchivedStory a;
        a.id = (int32_t)fInt(s, "id");
        a.date = fInt(s, "date");
        a.postedToProfile = fBool(s, "is_posted_to_chat_page");
        if (const Json *c = s.find("content")) {
            std::string t = c->tdType();
            a.kind = t == "storyContentPhoto"   ? "Photo"
                     : t == "storyContentVideo" ? "Video"
                                                : "";
        }
        if (const Json *cap = s.find("caption")) a.caption = fStr(*cap, "text");
        if (a.id != 0) out.push_back(std::move(a));
    }
    std::sort(out.begin(), out.end(),
              [](const ArchivedStory &a, const ArchivedStory &b) {
                  return a.date != b.date ? a.date > b.date : a.id > b.id;
              });
    return out;
}

// ----------------------------------------------------------------- state
bool applyStoriesResponse(State &st, data::Session &session, const Json &frame) {
    const Json *ex = frame.find("@extra");
    int64_t extra = ex ? ex->asInt() : 0;
    if (extra == 0) return false;
    const bool isError = frame.tdType() == "error";
    auto errText = [&]() {
        std::string m = fStr(frame, "message");
        return m.empty() ? std::string("Unknown error") : m;
    };
    if (extra == st.postExtra) {
        st.postExtra = 0;
        if (isError) {
            st.postError = "Couldn't post the story: " + errText();
            st.postOpen = true;
        } else if (frame.tdType() == "story") {
            session.applyStory(fInt(frame, "poster_chat_id"), frame);
            st.postOpen = false;
        }
        return true;
    }
    if (extra == st.viewersExtra) {
        st.viewersExtra = 0;
        st.viewersLoading = false;
        if (isError) st.viewersError = errText();
        else {
            ViewersPage page = parseStoryInteractions(frame, session);
            for (auto &v : page.viewers) st.viewers.viewers.push_back(v);
            st.viewers.total = page.total;
            st.viewers.reactions = page.reactions;
            st.viewers.nextOffset = page.nextOffset;
        }
        return true;
    }
    if (extra == st.archiveExtra) {
        st.archiveExtra = 0;
        st.archiveLoading = false;
        if (isError) st.archiveError = errText();
        else st.archive = parseStories(frame);
        return true;
    }
    return false;
}

void openPost(State &st) {
    st.postOpen = true;
    st.postPath[0] = '\0';
    st.postCaption[0] = '\0';
    st.postPrivacy = 0;
    st.postPeriod = 2;
    st.postToProfile = true;
    st.postProtect = false;
    st.postError.clear();
}

void openViewers(State &st, int64_t chatId, int32_t storyId) {
    st.viewersOpen = true;
    st.viewersChatId = chatId;
    st.viewersStoryId = storyId;
    st.viewers = ViewersPage{};
    st.viewersError.clear();
    st.viewersLoading = false;
    st.viewersExtra = 0;
}

void openArchive(State &st, int64_t chatId) {
    st.archiveOpen = true;
    st.archiveChatId = chatId;
    st.archive.clear();
    st.archiveError.clear();
    st.archiveLoading = false;
    st.archiveExtra = 0;
}

void openDeleteConfirm(State &st, int64_t chatId, int32_t storyId) {
    st.deleteConfirmOpen = true;
    st.deleteChatId = chatId;
    st.deleteStoryId = storyId;
}

PostDraft draftFromState(const State &st) {
    PostDraft d;
    d.mediaPath = st.postPath;
    // Trim surrounding whitespace / quotes a pasted path may carry.
    while (!d.mediaPath.empty() &&
           (std::isspace((unsigned char)d.mediaPath.back()) ||
            d.mediaPath.back() == '\'' || d.mediaPath.back() == '"'))
        d.mediaPath.pop_back();
    size_t lead = 0;
    while (lead < d.mediaPath.size() &&
           (std::isspace((unsigned char)d.mediaPath[lead]) ||
            d.mediaPath[lead] == '\'' || d.mediaPath[lead] == '"'))
        lead++;
    d.mediaPath = d.mediaPath.substr(lead);
    if (d.mediaPath.rfind("file://", 0) == 0) d.mediaPath = d.mediaPath.substr(7);
    d.caption = st.postCaption;
    d.privacy = (Privacy)std::clamp(st.postPrivacy, 0, 2);
    d.periodHours = kPeriods[std::clamp(st.postPeriod, 0, 3)];
    d.postToProfile = st.postToProfile;
    d.protectContent = st.postProtect;
    return d;
}

void seedMockViewers(State &st, const data::Session &session) {
    (void)session;
    st.viewers = ViewersPage{};
    const int64_t now = (int64_t)std::time(nullptr);
    struct Row { int64_t id; const char *name; int mins; const char *re; };
    static const Row rows[] = {
        {101, "Alex Morgan", 3, "❤️"}, {102, "Maya Patel", 9, ""},
        {103, "Emma Wilson", 26, "🔥"}, {104, "Oliver James", 54, ""},
        {105, "Mum", 120, "👍"},
    };
    for (const Row &r : rows) {
        Viewer v;
        v.userId = r.id;
        v.name = r.name;
        v.date = now - r.mins * 60;
        v.reaction = r.re;
        st.viewers.viewers.push_back(v);
    }
    st.viewers.total = 5;
    st.viewers.reactions = 3;
}

void seedMockArchive(State &st) {
    st.archive.clear();
    const int64_t now = (int64_t)std::time(nullptr);
    st.archive.push_back({41, now - 2 * 86400, "Photo", "Sunset run", true});
    st.archive.push_back({38, now - 5 * 86400, "Video", "Concert", false});
    st.archive.push_back({33, now - 9 * 86400, "Photo", "", true});
    st.archive.push_back({30, now - 14 * 86400, "Photo", "Barcelona", false});
}

// ------------------------------------------------------------------- draw
namespace {

struct RingPaint {
    Arc arcs[kMaxSegments];
    int count = 0;
    bool dashed = false;     // "Your story" create tile
    bool plusBadge = false;  // own stories exist: small + badge
    cui_color from, to, seen, badgeBg, badgeFg, surface;
};

cui_color lerp(cui_color a, cui_color b, float t) {
    cui_color c;
    c.r = a.r + (b.r - a.r) * t;
    c.g = a.g + (b.g - a.g) * t;
    c.b = a.b + (b.b - a.b) * t;
    c.a = a.a + (b.a - a.a) * t;
    return c;
}

void paintRing(cui_ctx *ui, cui_rect r, void *user) {
    const RingPaint &p = *static_cast<const RingPaint *>(user);
    cui_vec2 c{r.x + r.w * 0.5f, r.y + r.h * 0.5f};
    float radius = std::min(r.w, r.h) * 0.5f - 1.5f;
    const float thick = 2.2f;
    // cui_draw_arc angles: 0 = 3 o'clock, counter-clockwise? Draw from
    // 12 o'clock clockwise by offsetting -pi/2.
    auto arc = [&](float a0, float a1, cui_color col) {
        cui_draw_arc(ui, c, radius, a0 - kPi * 0.5f, a1 - kPi * 0.5f, thick, col);
    };
    if (p.dashed) {
        const int dashes = 18;
        float step = 2 * kPi / dashes;
        for (int i = 0; i < dashes; i++)
            arc(i * step, i * step + step * 0.55f, p.from);
    } else {
        for (int i = 0; i < p.count; i++) {
            const Arc &a = p.arcs[i];
            if (a.seen) {
                arc(a.a0, a.a1, p.seen);
                continue;
            }
            // Unseen: token gradient (online -> accent) along the ring,
            // drawn as short sub-arcs.
            int pieces = std::max(2, (int)((a.a1 - a.a0) / 0.12f));
            float step = (a.a1 - a.a0) / pieces;
            for (int k = 0; k < pieces; k++) {
                float mid = a.a0 + (k + 0.5f) * step;
                float t = mid / (2 * kPi);
                arc(a.a0 + k * step, a.a0 + (k + 1) * step + 0.01f,
                    lerp(p.from, p.to, t));
            }
        }
    }
    if (p.plusBadge) {
        cui_vec2 b{c.x + radius * 0.72f, c.y + radius * 0.72f};
        cui_draw_circle(ui, b, 9, p.surface);
        cui_draw_circle(ui, b, 7.5f, p.badgeBg);
        cui_draw_icon(ui, CUI_ICON_PLUS, cui_rect{b.x - 6, b.y - 6, 12, 12}, 11,
                      p.badgeFg);
    }
}

constexpr float kTileW = 64;
constexpr float kRingPx = 52;
constexpr float kAvatarPx = 44;

void label(cui_ctx *ui, const char *s, float size, cui_color color,
           bool center, cui_font font = CUI_FONT_BODY) {
    cui_text_opts o{};
    o.font = font;
    o.size = size;
    o.color = color;
    o.nowrap = true;
    o.width = CUI_FILL;
    if (center) o.align = CUI_TEXT_CENTER;
    cui_text_ex(ui, s, &o);
}

// One tile: ring canvas with the avatar stacked on top, name under it.
// Returns the canvas result (clicked / hovered).
cui_canvas_result tile(cui_ctx *ui, const char *id, const char *name,
                       const char *caption, const RingPaint &paint,
                       bool plusInside, const fluid::FluidPalette &pal) {
    cui_box col{};
    col.width = CUI_PX(kTileW);
    col.gap = 4;
    col.align = CUI_ALIGN_CENTER;
    cui_column_begin(ui, &col);
    cui_box stack{};
    stack.dir = CUI_STACK;
    stack.width = CUI_PX(kRingPx);
    stack.height = CUI_PX(kRingPx);
    stack.align = CUI_ALIGN_CENTER;
    stack.justify = CUI_JUSTIFY_CENTER;
    cui_box_begin(ui, &stack);
    cui_canvas_result res = cui_canvas(ui, id, CUI_PX(kRingPx), CUI_PX(kRingPx),
                                       paintRing, &paint, sizeof paint);
    if (plusInside) {
        cui_icon(ui, CUI_ICON_PLUS, 22, fluid::fluid_rgb(pal.accent));
    } else {
        cui_avatar_opts ao{};
        ao.size = kAvatarPx;
        cui_avatar_ex(ui, name, &ao);
    }
    cui_box_end(ui);
    label(ui, caption, 12, CUI_COLOR_FOREGROUND, true);
    cui_box_end(ui);
    return res;
}

RingPaint ringPaintFor(const RingInfo &ring, const fluid::FluidPalette &pal) {
    RingPaint p{};
    std::vector<Arc> arcs = ringArcs(ring, 0.16f);
    p.count = (int)std::min<size_t>(arcs.size(), kMaxSegments);
    for (int i = 0; i < p.count; i++) p.arcs[i] = arcs[i];
    p.from = fluid::fluid_rgb(pal.online);
    p.to = fluid::fluid_rgb(pal.accent);
    p.seen = cui_alpha(fluid::fluid_rgb(pal.muted), 0.55f);
    p.badgeBg = fluid::fluid_rgb(pal.accent);
    p.badgeFg = fluid::fluid_rgb(pal.accentText);
    p.surface = fluid::fluid_rgb(pal.surface);
    return p;
}

std::string shortName(const std::string &name) {
    size_t sp = name.find(' ');
    return sp == std::string::npos ? name : name.substr(0, sp);
}

std::string ago(int64_t date) {
    int64_t d = (int64_t)std::time(nullptr) - date;
    if (d < 60) return "just now";
    if (d < 3600) return std::to_string(d / 60) + " min ago";
    if (d < 86400) return std::to_string(d / 3600) + " h ago";
    return std::to_string(d / 86400) + " d ago";
}

std::string dayLabel(int64_t date) {
    std::time_t t = (std::time_t)date;
    std::tm tm{};
    localtime_r(&t, &tm);
    char buf[32];
    std::strftime(buf, sizeof buf, "%b %e", &tm);
    std::string s = buf;
    size_t dbl = s.find("  ");
    if (dbl != std::string::npos) s.erase(dbl, 1);
    return s;
}

}  // namespace

Action drawStrip(cui_ctx *ui, const data::Session &session, State &st,
                 int64_t selfChatId, const char *selfName, bool dark) {
    Action act;
    const fluid::FluidPalette &pal = fluid::fluid_palette(dark);
    std::vector<Entry> entries = stripEntries(session, selfChatId, false);
    std::vector<data::Story> own = session.storiesForChat(selfChatId);
    std::vector<Entry> hidden = stripEntries(session, selfChatId, true);
    // Fluid: "Never show feature if unsupported" — the strip shows when
    // there is something to show or the user can post (always, with an
    // account); the create tile is the post entry point.

    // Header: STORIES ........ View all
    cui_box hr{};
    hr.dir = CUI_ROW;
    hr.width = CUI_FILL;
    hr.align = CUI_ALIGN_CENTER;
    hr.pad_top = 2;
    cui_row_begin(ui, &hr);
    {
        cui_text_opts o{};
        o.font = CUI_FONT_MEDIUM;
        o.size = 11;
        o.color = CUI_COLOR_TEXT_SECONDARY;
        o.nowrap = true;
        o.width = CUI_FILL;
        cui_text_ex(ui, i18n::trc("telim_stories"), &o);
    }
    if (!entries.empty() || !hidden.empty() || !own.empty()) {
        cui_button_opts bo{};
        bo.variant = CUI_BUTTON_LINK;
        bo.size = CUI_SIZE_SM;
        if (cui_button_ex(ui, i18n::trc("telim_view_all"), &bo)) st.viewAllOpen = true;
    }
    cui_box_end(ui);

    cui_scroll_opts sc{};
    sc.id = "stories-strip";
    sc.width = CUI_FILL;
    sc.height = CUI_PX(kRingPx + 24);
    sc.horizontal = true;
    sc.gap = 6;
    cui_scroll_begin(ui, &sc);
    cui_box row{};
    row.dir = CUI_ROW;
    row.gap = 6;
    cui_row_begin(ui, &row);
    // Your story.
    {
        RingInfo ownRing = ringFor(own);
        RingPaint p = ringPaintFor(ownRing, pal);
        bool hasOwn = !own.empty();
        p.dashed = !hasOwn;
        p.plusBadge = hasOwn;
        p.from = fluid::fluid_rgb(pal.accent);
        if (hasOwn) {
            // Own ring: always the seen/neutral look unless unseen views.
            p.from = fluid::fluid_rgb(pal.online);
        }
        cui_canvas_result r = tile(ui, "story-tile-self",
                                   selfName && *selfName ? selfName : "You",
                                   "Your story", p, !hasOwn, pal);
        if (r.clicked) {
            if (hasOwn) act.openOwn = true;
            else openPost(st);
        }
        cui_tooltip(ui, hasOwn ? "Open your stories" : "Post a story");
        if (hasOwn && cui_context_menu_begin(ui, "story-tile-self-menu")) {
            if (cui_menu_item_ex(ui, "Add story", nullptr)) openPost(st);
            if (cui_menu_item_ex(ui, "Archived stories", nullptr))
                openArchive(st, selfChatId);
            cui_context_menu_end(ui);
        }
    }
    for (const Entry &e : entries) {
        RingPaint p = ringPaintFor(e.ring, pal);
        std::string id = "story-tile-" + std::to_string(e.chatId);
        std::string nm = shortName(e.name);
        cui_canvas_result r = tile(ui, id.c_str(), e.name.c_str(), nm.c_str(), p,
                                   false, pal);
        if (r.clicked) act.openChatId = e.chatId;
        std::string mid = id + "-menu";
        if (cui_context_menu_begin(ui, mid.c_str())) {
            if (cui_menu_item_ex(ui, "Open stories", nullptr))
                act.openChatId = e.chatId;
            cui_menu_item_opts mo{};
            mo.icon = CUI_ICON_EYE_OFF;
            if (cui_menu_item_ex(ui, "Hide stories", &mo)) act.hideChatId = e.chatId;
            cui_context_menu_end(ui);
        }
    }
    cui_box_end(ui);
    cui_scroll_end(ui);
    return act;
}

Action drawSheets(cui_ctx *ui, const data::Session &session, State &st,
                  int64_t selfChatId, bool premium, bool dark) {
    Action act;
    const fluid::FluidPalette &pal = fluid::fluid_palette(dark);

    // ---- View all: every chat with stories, hidden ones at the end.
    if (st.viewAllOpen) {
        cui_dialog_opts d{};
        d.width = 420;
        d.description = "Chats with active stories. Right-click a story in "
                        "the strip to hide it here.";
        if (cui_dialog_begin(ui, "Stories", &st.viewAllOpen, &d)) {
            std::vector<Entry> shown = stripEntries(session, selfChatId, false);
            std::vector<Entry> hidden = stripEntries(session, selfChatId, true);
            auto rowFor = [&](const Entry &e, bool isHidden) {
                cui_box r{};
                r.dir = CUI_ROW;
                r.width = CUI_FILL;
                r.gap = 12;
                r.align = CUI_ALIGN_CENTER;
                cui_row_begin(ui, &r);
                RingPaint p = ringPaintFor(e.ring, pal);
                std::string id = "story-all-" + std::to_string(e.chatId);
                cui_box stack{};
                stack.dir = CUI_STACK;
                stack.width = CUI_PX(kRingPx);
                stack.height = CUI_PX(kRingPx);
                stack.align = CUI_ALIGN_CENTER;
                stack.justify = CUI_JUSTIFY_CENTER;
                cui_box_begin(ui, &stack);
                cui_canvas_result cr = cui_canvas(ui, id.c_str(), CUI_PX(kRingPx),
                                                  CUI_PX(kRingPx), paintRing, &p,
                                                  sizeof p);
                cui_avatar_opts ao{};
                ao.size = kAvatarPx;
                cui_avatar_ex(ui, e.name.c_str(), &ao);
                cui_box_end(ui);
                cui_box tc{};
                tc.width = CUI_FILL;
                tc.gap = 2;
                cui_column_begin(ui, &tc);
                label(ui, e.name.c_str(), 14, CUI_COLOR_FOREGROUND, false,
                      CUI_FONT_MEDIUM);
                std::string sub = std::to_string(e.ring.segments()) +
                                  (e.ring.segments() == 1 ? " story" : " stories");
                if (e.ring.unseen() > 0)
                    sub += " · " + std::to_string(e.ring.unseen()) + " new";
                sub += " · " + ago(e.latestDate);
                label(ui, sub.c_str(), 12, CUI_COLOR_TEXT_SECONDARY, false);
                cui_box_end(ui);
                cui_button_opts bo{};
                bo.variant = CUI_BUTTON_GHOST;
                bo.size = CUI_SIZE_SM;
                std::string bid = std::string(isHidden ? "Unhide" : "Hide") +
                                  "##" + std::to_string(e.chatId);
                if (cui_button_ex(ui, bid.c_str(), &bo)) {
                    if (isHidden) act.unhideChatId = e.chatId;
                    else act.hideChatId = e.chatId;
                }
                cui_box_end(ui);
                if (cr.clicked) {
                    act.openChatId = e.chatId;
                    st.viewAllOpen = false;
                }
            };
            if (shown.empty() && hidden.empty()) {
                cui_empty_opts eo{};
                eo.icon = CUI_ICON_IMAGE;
                eo.description = "When your contacts post stories, they show here.";
                cui_empty_state_ex(ui, "No active stories", &eo);
            }
            for (const Entry &e : shown) rowFor(e, false);
            if (!hidden.empty()) {
                cui_separator(ui);
                label(ui, "HIDDEN STORIES", 11, CUI_COLOR_TEXT_SECONDARY, false,
                      CUI_FONT_MEDIUM);
                for (const Entry &e : hidden) rowFor(e, true);
            }
            cui_dialog_footer_begin(ui);
            cui_button_opts bo{};
            bo.variant = CUI_BUTTON_GHOST;
            if (cui_button_ex(ui, "Your archived stories", &bo)) {
                st.viewAllOpen = false;
                openArchive(st, selfChatId);
            }
            cui_dialog_footer_end(ui);
            cui_dialog_end(ui);
        }
    }

    // ---- Post a story: media, caption, privacy, period, profile.
    if (st.postOpen) {
        cui_dialog_opts d{};
        d.width = 460;
        d.description = "Pick a photo or video. Stories stay visible for the "
                        "period you choose.";
        if (cui_dialog_begin(ui, "New story", &st.postOpen, &d)) {
            cui_input_opts io{};
            io.placeholder = "/path/to/photo.jpg or video.mp4";
            io.width = CUI_FILL;
            io.label = "Photo or video";
            cui_input_ex(ui, "story-post-path", st.postPath, sizeof st.postPath, &io);
            {
                cui_button_opts bo{};
                bo.variant = CUI_BUTTON_SECONDARY;
                bo.size = CUI_SIZE_SM;
                bo.icon = CUI_ICON_FOLDER_OPEN;
                if (cui_button_ex(ui, "Browse…", &bo))
                    cui_popover_open(ui, "story-post-browse");
            }
            std::string kind = storyMediaKind(draftFromState(st).mediaPath);
            if (!kind.empty()) {
                std::string k = kind == "video" ? "Video story" : "Photo story";
                label(ui, k.c_str(), 12, CUI_COLOR_TEXT_SECONDARY, false);
            }
            cui_input_opts co{};
            co.placeholder = "Add a caption…";
            co.width = CUI_FILL;
            co.label = "Caption";
            cui_textarea_ex(ui, "story-post-caption", st.postCaption,
                            sizeof st.postCaption, &co);
            label(ui, "Who can see it", 13, CUI_COLOR_FOREGROUND, false,
                  CUI_FONT_MEDIUM);
            const char *priv[] = {"Everyone", "My contacts", "Close friends"};
            cui_segmented_ex(ui, "story-post-privacy", priv, 3, &st.postPrivacy,
                             nullptr);
            label(ui, "Keep for", 13, CUI_COLOR_FOREGROUND, false, CUI_FONT_MEDIUM);
            const char *per[] = {"6 h", "12 h", "24 h", "48 h"};
            cui_segmented_ex(ui, "story-post-period", per, 4, &st.postPeriod,
                             nullptr);
            if (!premium)
                label(ui, "6, 12 and 48 hours need Telegram Premium.", 12,
                      CUI_COLOR_TEXT_SECONDARY, false);
            cui_check_opts ck{};
            cui_checkbox_ex(ui, "Post to profile (keep after it expires)",
                            &st.postToProfile, &ck);
            cui_checkbox_ex(ui, "Protect content (no screenshots or saving)",
                            &st.postProtect, &ck);
            if (!st.postError.empty()) {
                cui_text_opts eo{};
                eo.color = CUI_COLOR_DANGER;
                eo.size = 13;
                eo.width = CUI_FILL;
                cui_text_ex(ui, st.postError.c_str(), &eo);
            }
            cui_dialog_footer_begin(ui);
            cui_button_opts cb{};
            cb.variant = CUI_BUTTON_GHOST;
            if (cui_button_ex(ui, "Cancel", &cb)) st.postOpen = false;
            cui_button_opts pb{};
            pb.variant = CUI_BUTTON_PRIMARY;
            pb.loading = st.postExtra != 0;
            if (cui_button_ex(ui, "Post story", &pb) && st.postExtra == 0)
                act.post = true;
            cui_dialog_footer_end(ui);
            // File browser popover for the path field.
            if (cui_popover_begin(ui, "story-post-browse", nullptr)) {
                static char dir[512] = "";
                if (!dir[0]) {
                    const char *home = std::getenv("HOME");
                    std::snprintf(dir, sizeof dir, "%s", home ? home : "/");
                }
                cui_file_browser_opts fo{};
                fo.width = CUI_PX(420);
                fo.height = CUI_PX(320);
                cui_file_browser_result fr =
                    cui_file_browser_ex(ui, "story-post-fb", dir, sizeof dir, &fo);
                if (fr.picked) {
                    std::snprintf(st.postPath, sizeof st.postPath, "%s", fr.picked);
                    cui_popover_close(ui, "story-post-browse");
                }
                cui_popover_end(ui);
            }
            cui_dialog_end(ui);
        }
    }

    // ---- Viewers of an own story.
    if (st.viewersOpen) {
        cui_dialog_opts d{};
        d.width = 420;
        if (cui_dialog_begin(ui, "Viewers", &st.viewersOpen, &d)) {
            if (st.viewersLoading && st.viewers.viewers.empty()) {
                cui_spinner_opts so{};
                cui_spinner_ex(ui, 20, &so);
                label(ui, "Loading viewers…", 13, CUI_COLOR_TEXT_SECONDARY, false);
            } else if (!st.viewersError.empty()) {
                label(ui, "Couldn't load viewers.", 14, CUI_COLOR_FOREGROUND, false);
                label(ui, st.viewersError.c_str(), 12, CUI_COLOR_TEXT_SECONDARY,
                      false);
            } else if (st.viewers.viewers.empty()) {
                cui_empty_opts eo{};
                eo.icon = CUI_ICON_EYE;
                eo.description = "Nobody has viewed this story yet.";
                cui_empty_state_ex(ui, "No views yet", &eo);
            } else {
                std::string head = std::to_string(st.viewers.total) +
                                   (st.viewers.total == 1 ? " view" : " views");
                if (st.viewers.reactions > 0)
                    head += " · " + std::to_string(st.viewers.reactions) +
                            (st.viewers.reactions == 1 ? " reaction" : " reactions");
                label(ui, head.c_str(), 13, CUI_COLOR_TEXT_SECONDARY, false);
                for (const Viewer &v : st.viewers.viewers) {
                    cui_box r{};
                    r.dir = CUI_ROW;
                    r.width = CUI_FILL;
                    r.gap = 10;
                    r.align = CUI_ALIGN_CENTER;
                    r.pad_y = 4;
                    cui_row_begin(ui, &r);
                    cui_avatar_opts ao{};
                    ao.size = 36;
                    cui_avatar_ex(ui, v.name.c_str(), &ao);
                    cui_box tc{};
                    tc.width = CUI_FILL;
                    cui_column_begin(ui, &tc);
                    label(ui, v.name.c_str(), 14, CUI_COLOR_FOREGROUND, false,
                          CUI_FONT_MEDIUM);
                    label(ui, ago(v.date).c_str(), 12, CUI_COLOR_TEXT_SECONDARY,
                          false);
                    cui_box_end(ui);
                    if (!v.reaction.empty()) label(ui, v.reaction.c_str(), 16,
                                                   CUI_COLOR_FOREGROUND, false);
                    cui_box_end(ui);
                }
            }
            cui_dialog_end(ui);
        }
    }

    // ---- Archived own stories (expired ones; pin to profile toggles).
    if (st.archiveOpen) {
        cui_dialog_opts d{};
        d.width = 440;
        d.description = "Your expired stories. Pinned ones stay on your profile.";
        if (cui_dialog_begin(ui, "Archived stories", &st.archiveOpen, &d)) {
            if (st.archiveLoading && st.archive.empty()) {
                cui_spinner_opts so{};
                cui_spinner_ex(ui, 20, &so);
            } else if (!st.archiveError.empty()) {
                label(ui, "Couldn't load the archive.", 14, CUI_COLOR_FOREGROUND,
                      false);
                label(ui, st.archiveError.c_str(), 12, CUI_COLOR_TEXT_SECONDARY,
                      false);
            } else if (st.archive.empty()) {
                cui_empty_opts eo{};
                eo.icon = CUI_ICON_ARCHIVE;
                eo.description = "Stories you post land here after they expire.";
                cui_empty_state_ex(ui, "No archived stories", &eo);
            } else {
                for (const ArchivedStory &a : st.archive) {
                    cui_box r{};
                    r.dir = CUI_ROW;
                    r.width = CUI_FILL;
                    r.gap = 10;
                    r.align = CUI_ALIGN_CENTER;
                    r.pad_y = 4;
                    cui_row_begin(ui, &r);
                    cui_box tileBox{};
                    tileBox.width = CUI_PX(40);
                    tileBox.height = CUI_PX(52);
                    tileBox.radius = 8;
                    tileBox.bg = CUI_COLOR_SURFACE_MUTED;
                    tileBox.align = CUI_ALIGN_CENTER;
                    tileBox.justify = CUI_JUSTIFY_CENTER;
                    cui_column_begin(ui, &tileBox);
                    cui_icon(ui, a.kind == "Video" ? CUI_ICON_VIDEO : CUI_ICON_IMAGE,
                             18, CUI_COLOR_TEXT_SECONDARY);
                    cui_box_end(ui);
                    cui_box tc{};
                    tc.width = CUI_FILL;
                    cui_column_begin(ui, &tc);
                    std::string title = a.caption.empty()
                                            ? (a.kind.empty() ? "Story" : a.kind)
                                            : a.caption;
                    label(ui, title.c_str(), 14, CUI_COLOR_FOREGROUND, false,
                          CUI_FONT_MEDIUM);
                    std::string sub = dayLabel(a.date) +
                                      (a.postedToProfile ? " · On profile" : "");
                    label(ui, sub.c_str(), 12, CUI_COLOR_TEXT_SECONDARY, false);
                    cui_box_end(ui);
                    cui_button_opts bo{};
                    bo.variant = CUI_BUTTON_GHOST;
                    bo.size = CUI_SIZE_SM;
                    std::string bid = std::string(a.postedToProfile
                                                      ? "Unpin"
                                                      : "Pin to profile") +
                                      "##arch" + std::to_string(a.id);
                    if (cui_button_ex(ui, bid.c_str(), &bo)) {
                        act.togglePostedId = a.id;
                        act.togglePostedTo = !a.postedToProfile;
                    }
                    cui_box_end(ui);
                }
            }
            cui_dialog_end(ui);
        }
    }

    // ---- Delete confirmation (own story).
    if (st.deleteConfirmOpen) {
        cui_dialog_opts d{};
        d.width = 400;
        if (cui_dialog_begin(ui, "Delete this story?", &st.deleteConfirmOpen, &d)) {
            cui_text_opts to{};
            to.color = CUI_COLOR_TEXT_SECONDARY;
            to.width = CUI_FILL;
            cui_text_ex(ui,
                        "It disappears for everyone, including from your "
                        "profile and archive. This can't be undone.",
                        &to);
            cui_dialog_footer_begin(ui);
            cui_button_opts cb{};
            cb.variant = CUI_BUTTON_GHOST;
            if (cui_button_ex(ui, "Cancel", &cb)) st.deleteConfirmOpen = false;
            cui_button_opts db{};
            db.variant = CUI_BUTTON_DANGER;
            if (cui_button_ex(ui, "Delete story", &db)) {
                act.confirmDelete = true;
                st.deleteConfirmOpen = false;
            }
            cui_dialog_footer_end(ui);
            cui_dialog_end(ui);
        }
    }
    return act;
}

}  // namespace telim::ui::storystrip
