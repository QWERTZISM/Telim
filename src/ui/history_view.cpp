// Telim — history/: the Fluid message list widget (batch 2).
// See history_view.h for the design. Behaviour reference: tdesktop
// history/view (scroll anchoring, grouping, selection, jump highlight)
// — behaviour only, no code (tdesktop is GPLv3).

#include "ui/history_view.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <unordered_map>
#include <vector>

#include "ui/chat_helpers.h"
#include "ui/fluid/theme.h"
#include "ui/fluid_assets.h"
#include "ui/i18n.h"
#include "ui/menu.h"
#include "ui/polls.h"
#include "ui/rich_text.h"

namespace telim::history {

namespace hl = telim::history_list;

namespace {

// ---------------------------------------------------------------- metrics
constexpr float kSidePad = 24;      // history horizontal padding
constexpr float kAvatar = 30;       // message avatar
constexpr float kAvatarGap = 8;
constexpr float kBubblePadX = 12;
constexpr float kBubblePadY = 8;
constexpr float kRadius = 14;
constexpr float kSenderCorner = 4;
constexpr float kGroupGap = 3;      // between bubbles of one group
constexpr float kBlockGap = 10;     // between groups
constexpr float kTextSize = 14;
constexpr float kContextMenuWidth = 220;  // Fluid menu width (as drawPopoverMenu)
constexpr float kLineH = 20;        // 14 * ~1.45
constexpr float kNameSize = 13;
constexpr float kMetaSize = 11;
constexpr float kSelectGutter = 36;
constexpr float kOverscan = 400;
constexpr float kPageThreshold = 600;

// ---------------------------------------------------------------- draw list
struct Cmd {
    enum Kind { Rect, Text, Icon, Image, Circle, Line } kind = Rect;
    cui_rect r{};
    cui_corners rad{};
    cui_color fill{};
    cui_color border{};
    float borderW = 0;
    cui_font font = CUI_FONT_BODY;
    float size = 0;
    std::string s;
    cui_texture tex = 0;
};

// What a click on a rectangle does.
struct Hit {
    enum Kind {
        Bubble, Quote, Media, Voice, Download, Reaction, Keyboard, Retry,
        Link, Spoiler,  // batch 4: rich text (url in emoji, spoiler id in kbRow)
        // batch 5: poll option (index in kbRow), poll footer action
        // (name in emoji), checklist task (id in kbRow), comments entry
        PollOption, PollAction, Task, Comments,
        Transcribe, TranscriptToggle  // batch 10
    } kind = Bubble;
    cui_rect r{};
    int64_t messageId = 0;
    int64_t target = 0;     // quote: the quoted message
    std::string emoji;      // reaction
    int kbRow = -1, kbCol = -1;
};

struct RowLayout {
    uint64_t signature = 0;
    float height = 0;
    std::vector<Cmd> cmds;  // relative to the row origin
    std::vector<Hit> hits;
};

struct Row {
    enum Kind { Date, Unread, Message } kind = Message;
    int64_t key = 0;
    std::string label;                   // date / unread label
    std::vector<int> views;              // indices into the views vector
    int dayLabelRow = -1;                // nearest date row at or above
};

struct Cache {
    std::unordered_map<int64_t, RowLayout> layouts;
    // Rows derived from the loaded window, rebuilt only when the gate
    // says the window (or the unread bar / local day / scale) changed.
    hl::RowCacheGate gate;
    std::vector<MessageView> views;
    std::vector<Row> rows;
    std::vector<int64_t> messageOrder;
    std::vector<Cmd> frame;  // this frame's draw list (canvas-relative)
    cui_id wheelId = 0;
};

Cache &cacheOf(HistoryState &state) {
    if (!state.view.cache)
        state.view.cache = std::shared_ptr<void>(
            new Cache(), [](void *p) { delete static_cast<Cache *>(p); });
    return *static_cast<Cache *>(state.view.cache.get());
}

// ---------------------------------------------------------------- helpers
cui_color rgb(uint32_t hex) { return CUI_RGB(hex); }
cui_color withAlpha(cui_color c, float a) { return cui_alpha(c, a); }

std::string clockTime(int64_t unixSeconds) {
    std::time_t t = (std::time_t)unixSeconds;
    std::tm tm{};
    localtime_r(&t, &tm);
    char buf[16];
    std::strftime(buf, sizeof buf, "%H:%M", &tm);
    return buf;
}

long dayOf(int64_t unixSeconds) {
    std::time_t t = (std::time_t)unixSeconds;
    std::tm tm{};
    localtime_r(&t, &tm);
    return (long)(tm.tm_year + 1900) * 400 + tm.tm_yday;
}

// "Today, December 8" style pill labels (the design's date pill).
std::string pillLabel(int64_t unixSeconds) {
    // Batch 11: other languages use the localized pill.
    const std::string &lang = i18n::current().id;
    if (!lang.empty() && lang != "en")
        return i18n::formatDayPill(unixSeconds, (int64_t)std::time(nullptr));
    std::string base = formatDayLabel(unixSeconds);
    std::time_t t = (std::time_t)unixSeconds;
    std::tm tm{};
    localtime_r(&t, &tm);
    char md[32];
    std::strftime(md, sizeof md, "%B %e", &tm);
    std::string monthDay = md;
    // strftime %e pads with a space: "December  8" -> "December 8".
    size_t dbl = monthDay.find("  ");
    if (dbl != std::string::npos) monthDay.erase(dbl, 1);
    if (base == "Today" || base == "Yesterday") return base + ", " + monthDay;
    return base;
}

std::string initialsOf(const std::string &name) {
    std::string out;
    bool take = true;
    for (size_t i = 0; i < name.size() && out.size() < 8;) {
        unsigned char c = (unsigned char)name[i];
        size_t n = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : 4;
        if (c == ' ') {
            take = true;
        } else if (take) {
            out += name.substr(i, n);
            take = false;
            if (out.size() >= 2 && (unsigned char)out[0] < 0x80) break;
        }
        i += n;
    }
    for (char &ch : out)
        if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 32);
    return out;
}

// Telegram-like per-peer avatar tints (fixed semantic colours).
cui_color avatarColor(int64_t id) {
    static const uint32_t kColors[] = {0xE17076, 0xF0A15C, 0x9B7BE0,
                                       0x6AC46A, 0x52A7E0, 0x4FB6C2,
                                       0xE57AAE};
    uint64_t h = (uint64_t)(id < 0 ? -id : id);
    return rgb(kColors[h % 7]);
}

struct Palette {
    bool dark = false;
    cui_color incoming, outgoing, incomingText, outgoingText, incomingMeta,
        outgoingMeta, line, accent, secondary, muted, surface, field, chat,
        danger, selected, text, onAccent, online;
};

Palette paletteFor(bool dark) {
    const fluid::FluidPalette &p = fluid::fluid_palette(dark);
    Palette c;
    c.dark = dark;
    c.incoming = rgb(p.incoming);
    c.outgoing = rgb(p.outgoing);
    c.incomingText = rgb(p.text);
    c.outgoingText = rgb(0xFFFFFF);  // spec: white on both themes
    c.incomingMeta = rgb(p.muted);
    c.outgoingMeta = rgb(0xE4EEFF);  // spec: timestamp on blue bubbles
    c.line = rgb(p.line);
    c.accent = rgb(p.accent);
    c.secondary = rgb(p.secondary);
    c.muted = rgb(p.muted);
    c.surface = rgb(p.surface);
    c.field = rgb(p.field);
    c.chat = rgb(p.chat);
    c.danger = rgb(p.danger);
    c.selected = rgb(p.selected);
    c.text = rgb(p.text);
    c.onAccent = rgb(p.accentText);
    c.online = rgb(p.online);
    return c;
}

// Oblique face for italic entities (setItalicFont; -1 = none loaded).
int &italicFontSlot() {
    static int f = -1;
    return f;
}
int italicFont() { return italicFontSlot(); }

struct Measure {
    cui_ctx *ui;
    float width(const std::string &s, cui_font font, float size) const {
        if (s.empty()) return 0;
        return cui_measure_text(ui, font, size, s.c_str(), (int)s.size()).width;
    }
};

std::string ellipsize(const Measure &m, const std::string &s, cui_font font,
                      float size, float maxW) {
    if (m.width(s, font, size) <= maxW) return s;
    std::string out = s;
    while (!out.empty()) {
        // drop one code point
        size_t i = out.size() - 1;
        while (i > 0 && ((unsigned char)out[i] & 0xC0) == 0x80) i--;
        out.erase(i);
        if (m.width(out + "…", font, size) <= maxW) return out + "…";
    }
    return "…";
}

void addRect(std::vector<Cmd> &v, cui_rect r, cui_corners rad, cui_color fill,
             cui_color border = cui_color{}, float bw = 0) {
    Cmd c;
    c.kind = Cmd::Rect;
    c.r = r;
    c.rad = rad;
    c.fill = fill;
    c.border = border;
    c.borderW = bw;
    v.push_back(std::move(c));
}

void addText(std::vector<Cmd> &v, float x, float y, const std::string &s,
             cui_font font, float size, cui_color color) {
    if (s.empty()) return;
    Cmd c;
    c.kind = Cmd::Text;
    c.r = cui_rect{x, y, 0, 0};
    c.font = font;
    c.size = size;
    c.fill = color;
    c.s = s;
    v.push_back(std::move(c));
}

void addIcon(std::vector<Cmd> &v, cui_rect r, const char *icon, float size,
             cui_color color) {
    Cmd c;
    c.kind = Cmd::Icon;
    c.r = r;
    c.size = size;
    c.fill = color;
    c.s = icon;
    v.push_back(std::move(c));
}

void addCircle(std::vector<Cmd> &v, float cx, float cy, float radius,
               cui_color color) {
    Cmd c;
    c.kind = Cmd::Circle;
    c.r = cui_rect{cx, cy, radius, radius};
    c.fill = color;
    v.push_back(std::move(c));
}

void addImage(std::vector<Cmd> &v, cui_rect r, cui_texture tex, cui_corners rad) {
    Cmd c;
    c.kind = Cmd::Image;
    c.r = r;
    c.tex = tex;
    c.rad = rad;
    v.push_back(std::move(c));
}

std::string fmtDuration(int seconds) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "%d:%02d", seconds / 60, seconds % 60);
    return buf;
}

std::string fmtSize(int64_t bytes) {
    char buf[32];
    if (bytes >= 1024 * 1024)
        std::snprintf(buf, sizeof buf, "%.1f MB", bytes / (1024.0 * 1024.0));
    else if (bytes >= 1024)
        std::snprintf(buf, sizeof buf, "%.0f KB", bytes / 1024.0);
    else
        std::snprintf(buf, sizeof buf, "%lld B", (long long)bytes);
    return buf;
}

bool isVisualMedia(const data::Message &m) {
    const std::string &k = m.media.kind;
    return k == "photo" || k == "video" || k == "animation" ||
           k == "sticker" || k == "videoNote";
}

// ---------------------------------------------------------------- row layout
struct LayoutInput {
    const std::vector<MessageView> *views = nullptr;
    const Row *row = nullptr;
    float width = 0;         // content width (history minus side padding)
    bool group = false;      // group chat: avatars + sender names
    bool connected = false;  // bot keyboards are live
    const data::Session *session = nullptr;
    HistoryState *state = nullptr;
    cui_ctx *ui = nullptr;
    Palette pal;
    float scale = 1;         // UI scale: text metrics change with it
    bool rtl = false;        // batch 11: right-to-left UI (mirrored rows)
};

uint64_t rowSignature(const LayoutInput &in) {
    uint64_t h = 0;
    h = hl::hashMix(h, (int64_t)in.row->kind);
    h = hl::hashMix(h, (int64_t)std::lround(in.width));
    h = hl::hashMix(h, (int64_t)in.pal.dark);
    h = hl::hashMix(h, (int64_t)std::lround(in.scale * 100));
    h = hl::hashMix(h, (int64_t)in.rtl);
    h = hl::hashMix(h, (int64_t)i18n::revision());
    h = hl::hashMix(h, in.row->label);
    for (int vi : in.row->views) {
        const MessageView &v = (*in.views)[vi];
        const data::Message &m = *v.message;
        h = hl::hashMix(h, m.id);
        h = hl::hashMix(h, m.text);
        for (const data::TextEntity &e : m.entities) {
            h = hl::hashMix(h, (int64_t)e.offset * 65536 + e.length);
            h = hl::hashMix(h, e.type);
        }
        if (in.state)
            for (const auto &rv : in.state->view.revealedSpoilers)
                if (rv.first == m.id) h = hl::hashMix(h, (int64_t)rv.second + 7);
        h = hl::hashMix(h, m.media.caption);
        h = hl::hashMix(h, (int64_t)m.status);
        h = hl::hashMix(h, (int64_t)m.edited);
        h = hl::hashMix(h, (int64_t)((v.showSender ? 1 : 0) |
                                     (v.grouped ? 2 : 0) |
                                     (v.lastInGroup ? 4 : 0)));
        h = hl::hashMix(h, v.replyQuote);
        h = hl::hashMix(h, v.forwardedFrom);
        for (const ReactionView &r : v.reactions) {
            h = hl::hashMix(h, r.emoji);
            h = hl::hashMix(h, (int64_t)(r.count * 2 + (r.mine ? 1 : 0)));
        }
        // Batch 5: poll results / selection, checklist state, threads.
        if (m.poll.valid) {
            h = hl::hashMix(h, m.poll.question);
            h = hl::hashMix(h, (int64_t)m.poll.totalVoters * 4 +
                                   (m.poll.closed ? 1 : 0) + (m.poll.quiz ? 2 : 0));
            for (const auto &o : m.poll.options) {
                h = hl::hashMix(h, o.text);
                h = hl::hashMix(h, (int64_t)o.percent * 1000 + o.voterCount * 4 +
                                       (o.chosen ? 1 : 0) + (o.beingChosen ? 2 : 0));
            }
            if (in.state) {
                auto it = in.state->pollSelection.find(m.id);
                if (it != in.state->pollSelection.end())
                    for (int sel : it->second) h = hl::hashMix(h, (int64_t)sel + 97);
                h = hl::hashMix(h, (int64_t)(in.state->pollExplainId == m.id));
            }
        }
        if (m.checklist.valid) {
            h = hl::hashMix(h, m.checklist.title);
            for (const auto &t : m.checklist.tasks) {
                h = hl::hashMix(h, t.text);
                h = hl::hashMix(h, (int64_t)t.id * 2 + (t.done() ? 1 : 0));
            }
        }
        h = hl::hashMix(h, (int64_t)m.replyCount * 2 + (m.hasReplyInfo ? 1 : 0));
        if (in.state) h = hl::hashMix(h, (int64_t)(in.state->threadRootId == m.id));
        for (const data::TextEntity &e : m.media.captionEntities) {
            h = hl::hashMix(h, (int64_t)e.offset * 65536 + e.length);
            h = hl::hashMix(h, e.type);
        }
        h = hl::hashMix(h, m.replyMarkupJson);
        if (in.state && in.state->messageExtras) {
            MessageExtras ex = in.state->messageExtras(m);
            h = hl::hashMix(h, (int64_t)(ex.replaceText ? 1 : 0) + ex.transcribe * 2 +
                                   (ex.expanded ? 64 : 0));
            h = hl::hashMix(h, ex.text);
            h = hl::hashMix(h, ex.transcript);
        }
        h = hl::hashMix(h, (int64_t)in.connected);
        h = hl::hashMix(h, (int64_t)m.media.isLocal);
        h = hl::hashMix(h, m.media.downloadedSize);
        if (in.state && in.state->mediaThumbnailFor && m.hasMedia() &&
            isVisualMedia(m))
            h = hl::hashMix(h, (int64_t)in.state->mediaThumbnailFor(in.ui, m));
        if (in.state && in.state->customEmojiTexture)
            for (const data::TextEntity &e : m.entities)
                if (e.customEmojiId)
                    h = hl::hashMix(h, (int64_t)in.state->customEmojiTexture(in.ui, e.customEmojiId));
        if (m.senderId != 0 && in.session) {
            const data::Peer *p = in.session->peer(m.senderId);
            h = hl::hashMix(h, p ? p->name : std::string());
        }
    }
    return h;
}

// ---------------------------------------------------------------- batch 5
// Poll block inside a bubble (question, type, options or results, the
// footer action). Returns the new y.
float layoutPoll(const LayoutInput &in, const data::Message &m, const Measure &M,
                 const Palette &pal, float innerMax, float y, std::vector<Cmd> &inner,
                 std::vector<Hit> &hits, float &contentW) {
    const polls::Poll &p = m.poll;
    const bool mine = m.mine;
    const float w = std::min(innerMax, 330.0f);
    cui_color textC = mine ? pal.outgoingText : pal.incomingText;
    cui_color metaC = mine ? pal.outgoingMeta : pal.incomingMeta;
    cui_color accentC = mine ? pal.outgoingText : pal.accent;
    cui_color trackC = mine ? withAlpha(pal.outgoingText, 0.22f)
                            : withAlpha(pal.accent, pal.dark ? 0.2f : 0.1f);
    contentW = std::max(contentW, w);
    // Question (wraps).
    std::vector<std::string> q = hl::wrapText(p.question, w, [&](const std::string &s) {
        return M.width(s, CUI_FONT_MEDIUM, kTextSize);
    });
    for (const std::string &ln : q) {
        addText(inner, 0, y + 1, ln, CUI_FONT_MEDIUM, kTextSize, textC);
        y += kLineH;
    }
    addText(inner, 0, y + 1, polls::typeLabel(p), CUI_FONT_BODY, 12, metaC);
    y += 22;
    const bool results = polls::showResults(p);
    const std::vector<int> *sel = nullptr;
    if (in.state) {
        auto it = in.state->pollSelection.find(m.id);
        if (it != in.state->pollSelection.end()) sel = &it->second;
    }
    for (int i = 0; i < (int)p.options.size(); i++) {
        const auto &o = p.options[i];
        if (!results) {
            // Vote row: radio (single) or square (multiple) + text.
            std::vector<std::string> lines = hl::wrapText(
                o.text, w - 30, [&](const std::string &s) {
                    return M.width(s, CUI_FONT_BODY, kTextSize);
                });
            float rh = std::max(36.0f, 16.0f + lines.size() * kLineH);
            bool picked = sel && std::find(sel->begin(), sel->end(), i) != sel->end();
            float cy = y + 18;
            cui_color ring = mine ? withAlpha(pal.outgoingText, 0.8f) : pal.muted;
            if (p.multiple) {
                addRect(inner, cui_rect{0, cy - 9, 18, 18}, CUI_CORNERS(5),
                        picked ? accentC : cui_color{}, picked ? cui_color{} : ring,
                        picked ? 0 : 1.6f);
                if (picked)
                    addIcon(inner, cui_rect{0, cy - 9, 18, 18}, CUI_ICON_CHECK, 13,
                            mine ? pal.outgoing : pal.onAccent);
            } else {
                addCircle(inner, 9, cy, 9, ring);
                addCircle(inner, 9, cy, 7.4f, mine ? pal.outgoing : pal.incoming);
                if (o.beingChosen) addCircle(inner, 9, cy, 4.5f, accentC);
            }
            for (size_t l = 0; l < lines.size(); l++)
                addText(inner, 30, y + 8 + l * kLineH, lines[l], CUI_FONT_BODY, kTextSize,
                        textC);
            Hit h;
            h.kind = Hit::PollOption;
            h.r = cui_rect{0, y, w, rh};
            h.messageId = m.id;
            h.kbRow = i;
            hits.push_back(h);
            y += rh;
            if (i + 1 < (int)p.options.size())
                addRect(inner, cui_rect{30, y - 1, w - 30, 1}, CUI_CORNERS(0),
                        mine ? withAlpha(pal.outgoingText, 0.18f) : pal.line);
        } else {
            // Result row: percentage, text, bar (+ mark).
            char pc[8];
            std::snprintf(pc, sizeof pc, "%d%%", o.percent);
            polls::Mark mark = polls::optionMark(p, i);
            addText(inner, 0, y + 4, pc, CUI_FONT_MEDIUM, 13, textC);
            std::vector<std::string> lines = hl::wrapText(
                o.text, w - 48, [&](const std::string &s) {
                    return M.width(s, CUI_FONT_BODY, kTextSize);
                });
            for (size_t l = 0; l < lines.size(); l++)
                addText(inner, 46, y + 3 + l * kLineH, lines[l], CUI_FONT_BODY, kTextSize,
                        textC);
            float by = y + 6 + lines.size() * kLineH;
            cui_color barC = accentC;
            if (mark == polls::Mark::Correct) barC = mine ? pal.outgoingText : pal.online;
            if (mark == polls::Mark::Wrong) barC = mine ? rgb(0xFFC2CB) : pal.danger;
            float frac = polls::barFraction(p, i);
            float bw = w - 46;
            addRect(inner, cui_rect{46, by, bw, 4}, CUI_CORNERS(2), trackC);
            if (frac > 0)
                addRect(inner, cui_rect{46, by, std::max(4.0f, bw * frac), 4},
                        CUI_CORNERS(2), barC);
            if (mark != polls::Mark::None) {
                const char *ic = mark == polls::Mark::Wrong ? CUI_ICON_X : CUI_ICON_CHECK;
                addCircle(inner, 36, by + 2, 7, barC);
                addIcon(inner, cui_rect{30, by - 4, 12, 12}, ic, 10,
                        mine ? pal.outgoing : (pal.dark ? pal.chat : rgb(0xFFFFFF)));
            }
            y = by + 12;
        }
    }
    // Quiz explanation (after a wrong answer, or on demand).
    bool explainable = p.quiz && results && !p.explanation.empty();
    if (explainable && in.state && in.state->pollExplainId == m.id) {
        y += 2;
        std::vector<std::string> ex = hl::wrapText(
            p.explanation, w - 20, [&](const std::string &s) {
                return M.width(s, CUI_FONT_BODY, 13);
            });
        float eh = 12 + ex.size() * 18;
        addRect(inner, cui_rect{0, y, w, eh}, CUI_CORNERS(8), trackC);
        for (size_t l = 0; l < ex.size(); l++)
            addText(inner, 10, y + 6 + l * 18, ex[l], CUI_FONT_BODY, 13, textC);
        y += eh + 4;
    }
    // Footer: voters label left, one action right.
    y += 4;
    std::string label = polls::votersLabel(p);
    addText(inner, 0, y + 4, label, CUI_FONT_BODY, 12, metaC);
    std::string act, actId;
    if (!results && p.multiple && !p.closed) {
        act = i18n::tr("telim_poll_vote");
        actId = "vote";
    } else if (polls::canViewVoters(p)) {
        act = i18n::tr("telim_poll_view_results");
        actId = "voters";
    } else if (explainable) {
        act = in.state && in.state->pollExplainId == m.id ? i18n::tr("telim_poll_hide_explanation")
                                                          : i18n::tr("telim_poll_explanation");
        actId = "explain";
    }
    if (!act.empty()) {
        bool enabled = actId != "vote" || (sel && !sel->empty());
        float aw = M.width(act, CUI_FONT_MEDIUM, 13);
        cui_rect ar{w - aw - 8, y, aw + 8, 22};
        addText(inner, ar.x + 4, y + 3, act, CUI_FONT_MEDIUM, 13,
                enabled ? accentC : metaC);
        if (enabled) {
            Hit h;
            h.kind = Hit::PollAction;
            h.r = ar;
            h.messageId = m.id;
            h.emoji = actId;
            hits.push_back(h);
        }
    }
    y += 22;
    return y;
}

// Checklist block: title, progress, task rows (toggle when allowed).
float layoutChecklist(const LayoutInput &in, const data::Message &m,
                      const Measure &M, const Palette &pal, float innerMax, float y,
                      std::vector<Cmd> &inner, std::vector<Hit> &hits,
                      float &contentW) {
    (void)in;
    const polls::Checklist &c = m.checklist;
    const bool mine = m.mine;
    const float w = std::min(innerMax, 330.0f);
    cui_color textC = mine ? pal.outgoingText : pal.incomingText;
    cui_color metaC = mine ? pal.outgoingMeta : pal.incomingMeta;
    cui_color accentC = mine ? pal.outgoingText : pal.accent;
    contentW = std::max(contentW, w);
    std::vector<std::string> t = hl::wrapText(c.title, w, [&](const std::string &s) {
        return M.width(s, CUI_FONT_MEDIUM, kTextSize);
    });
    for (const std::string &ln : t) {
        addText(inner, 0, y + 1, ln, CUI_FONT_MEDIUM, kTextSize, textC);
        y += kLineH;
    }
    int done = 0;
    for (const auto &task : c.tasks) done += task.done() ? 1 : 0;
    char prog[48];
    std::snprintf(prog, sizeof prog, "Checklist · %d of %d done", done,
                  (int)c.tasks.size());
    addText(inner, 0, y + 1, prog, CUI_FONT_BODY, 12, metaC);
    y += 24;
    for (const auto &task : c.tasks) {
        std::vector<std::string> lines = hl::wrapText(
            task.text, w - 30, [&](const std::string &s) {
                return M.width(s, CUI_FONT_BODY, kTextSize);
            });
        float rh = std::max(32.0f, 12.0f + lines.size() * kLineH);
        float cy = y + 16;
        cui_color ring = mine ? withAlpha(pal.outgoingText, 0.8f) : pal.muted;
        bool d = task.done();
        addRect(inner, cui_rect{0, cy - 9, 18, 18}, CUI_CORNERS(5),
                d ? accentC : cui_color{}, d ? cui_color{} : ring, d ? 0 : 1.6f);
        if (d)
            addIcon(inner, cui_rect{0, cy - 9, 18, 18}, CUI_ICON_CHECK, 13,
                    mine ? pal.outgoing : pal.onAccent);
        for (size_t l = 0; l < lines.size(); l++) {
            float lx = 30, ly = y + 6 + l * kLineH;
            cui_color tc = d ? metaC : textC;
            addText(inner, lx, ly, lines[l], CUI_FONT_BODY, kTextSize, tc);
            if (d)
                addRect(inner, cui_rect{lx, ly + kLineH * 0.5f,
                                        M.width(lines[l], CUI_FONT_BODY, kTextSize), 1},
                        CUI_CORNERS(0), tc);
        }
        if (c.canMarkDone) {
            Hit h;
            h.kind = Hit::Task;
            h.r = cui_rect{0, y, w, rh};
            h.messageId = m.id;
            h.kbRow = task.id;
            hits.push_back(h);
        }
        y += rh;
    }
    y += 4;
    return y;
}

// ---------------------------------------------------------------- batch 10
// The "Aa" Transcribe button (28 px, rounded) of a voice / round video
// message; a spinner-like dots label while pending, chevron when done.
void layoutTranscribeButton(std::vector<Cmd> &inner, std::vector<Hit> &hits,
                            const data::Message &m, const MessageExtras &ex,
                            const Measure &M, const Palette &pal, float x, float y) {
    (void)M;
    const bool mine = m.mine;
    cui_color bg = mine ? withAlpha(pal.outgoingText, 0.18f)
                        : withAlpha(pal.accent, pal.dark ? 0.22f : 0.12f);
    cui_color fg = mine ? pal.outgoingText : pal.accent;
    cui_rect r{x, y, 28, 28};
    addRect(inner, r, CUI_CORNERS(8), bg);
    if (ex.transcribe == 2) {
        addText(inner, x + 6, y + 6, "\xE2\x80\xA6", CUI_FONT_MEDIUM, 14, fg);
    } else if (ex.transcribe == 3) {
        addIcon(inner, r, ex.expanded ? CUI_ICON_CHEVRON_UP : CUI_ICON_CHEVRON_DOWN, 16, fg);
    } else if (ex.transcribe == 4) {
        addIcon(inner, r, CUI_ICON_CIRCLE_ALERT, 16, mine ? pal.outgoingText : pal.danger);
    } else {
        addText(inner, x + 5, y + 6, "Aa", CUI_FONT_MEDIUM, 13, fg);
    }
    Hit h;
    h.kind = (ex.transcribe == 3) ? Hit::TranscriptToggle : Hit::Transcribe;
    h.r = r;
    h.messageId = m.id;
    hits.push_back(h);
}

// The transcription text under the waveform: collapsed to 3 lines
// until expanded; the pending state shows the partial text with an
// ellipsis, the error state a short line. Returns the new y.
float layoutTranscript(std::vector<Cmd> &inner, std::vector<Hit> &hits,
                       const data::Message &m, const MessageExtras &ex, const Measure &M,
                       const Palette &pal, float innerMax, float y, float &contentW) {
    if (ex.transcribe < 2) return y;
    if (ex.transcribe == 3 && !ex.expanded) return y;
    const bool mine = m.mine;
    cui_color textC = mine ? pal.outgoingText : pal.incomingText;
    cui_color metaC = mine ? pal.outgoingMeta : pal.incomingMeta;
    std::string body = ex.transcript;
    cui_color c = textC;
    if (ex.transcribe == 2) {
        body = body.empty() ? std::string("Transcribing\xE2\x80\xA6")
                            : body + "\xE2\x80\xA6";
        c = metaC;
    } else if (ex.transcribe == 4) {
        c = mine ? pal.outgoingText : pal.danger;
    }
    float w = std::min(innerMax, 300.0f);
    std::vector<std::string> lines = hl::wrapText(body, w, [&](const std::string &s) {
        return M.width(s, CUI_FONT_BODY, 13);
    });
    y += 2;
    addRect(inner, cui_rect{0, y, 2, lines.size() * 18.0f}, CUI_CORNERS(1),
            mine ? withAlpha(pal.outgoingText, 0.5f) : withAlpha(pal.accent, 0.6f));
    for (size_t i = 0; i < lines.size(); i++) {
        addText(inner, 8, y + i * 18.0f, lines[i], CUI_FONT_BODY, 13, c);
        contentW = std::max(contentW, 8 + M.width(lines[i], CUI_FONT_BODY, 13));
    }
    if (ex.transcribe == 3) {
        Hit h;
        h.kind = Hit::TranscriptToggle;
        h.r = cui_rect{0, y, w, lines.size() * 18.0f};
        h.messageId = m.id;
        hits.push_back(h);
    }
    return y + lines.size() * 18.0f + 6;
}

// Batch 11: mirror a laid-out row for a right-to-left UI. Text keeps
// its glyph order (CUI shapes and orders it); only positions flip.
void mirrorRow(RowLayout &out, float W, const Measure &M) {
    for (Cmd &c : out.cmds) {
        switch (c.kind) {
            case Cmd::Circle:
                c.r.x = W - c.r.x;
                break;
            case Cmd::Text: {
                float w = c.font < 0 ? c.r.w : M.width(c.s, c.font, c.size);
                c.r.x = W - c.r.x - w;
                break;
            }
            case Cmd::Icon:
                c.r.x = W - c.r.x - c.r.w;
                if (c.s == CUI_ICON_CHEVRON_RIGHT) c.s = CUI_ICON_CHEVRON_LEFT;
                else if (c.s == CUI_ICON_CHEVRON_LEFT) c.s = CUI_ICON_CHEVRON_RIGHT;
                break;
            default:
                c.r.x = W - c.r.x - c.r.w;
                std::swap(c.rad.tl, c.rad.tr);
                std::swap(c.rad.bl, c.rad.br);
                break;
        }
    }
    for (Hit &h : out.hits) h.r.x = W - h.r.x - h.r.w;
}

RowLayout layoutRow(const LayoutInput &in) {
    RowLayout out;
    const Palette &pal = in.pal;
    Measure M{in.ui};
    const Row &row = *in.row;
    if (row.kind == Row::Date) {
        float tw = M.width(row.label, CUI_FONT_MEDIUM, 12);
        float pw = tw + 20, ph = 24;
        float x = (in.width - pw) * 0.5f;
        cui_color bg = pal.dark ? withAlpha(pal.field, 0.92f)
                                : withAlpha(pal.surface, 0.92f);
        addRect(out.cmds, cui_rect{x, 8, pw, ph}, CUI_CORNERS(ph * 0.5f), bg,
                pal.dark ? cui_color{} : pal.line, pal.dark ? 0 : 1);
        addText(out.cmds, x + 10, 8 + 5, row.label, CUI_FONT_MEDIUM, 12,
                pal.secondary);
        out.height = 40;
        return out;
    }
    if (row.kind == Row::Unread) {
        addRect(out.cmds, cui_rect{-kSidePad, 6, in.width + 2 * kSidePad, 26},
                CUI_CORNERS(0), withAlpha(pal.accent, pal.dark ? 0.16f : 0.08f));
        float tw = M.width(row.label, CUI_FONT_MEDIUM, 12);
        addText(out.cmds, (in.width - tw) * 0.5f, 6 + 6, row.label,
                CUI_FONT_MEDIUM, 12, pal.accent);
        out.height = 38;
        return out;
    }

    // ---- message / album row
    const MessageView &first = (*in.views)[row.views.front()];
    const MessageView &last = (*in.views)[row.views.back()];
    const data::Message &m = *first.message;
    const bool mine = m.mine;
    const bool album = row.views.size() > 1;
    const bool showAvatar = in.group && !mine;
    const float leftInset = showAvatar ? kAvatar + kAvatarGap : 0;
    const float avail = in.width - leftInset;
    const bool textOnly = !m.hasMedia();
    const float maxW = std::min(hl::bubbleMaxWidth(in.width, textOnly), avail);
    const float innerMax = maxW - 2 * kBubblePadX;

    cui_color textC = mine ? pal.outgoingText : pal.incomingText;
    cui_color metaC = mine ? pal.outgoingMeta : pal.incomingMeta;
    cui_color accentC = mine ? pal.outgoingText : pal.accent;

    // Elements inside the bubble, stacked; x relative to bubble inner
    // left, y relative to the bubble top.
    std::vector<Cmd> inner;
    std::vector<Hit> innerHits;
    float y = kBubblePadY;
    float contentW = 0;  // widest inner element
    // Batch 10: translation / transcription supplied by main.cpp.
    MessageExtras ex;
    if (in.state && in.state->messageExtras) ex = in.state->messageExtras(m);

    // Forwarded header.
    if (!first.forwardedFrom.empty()) {
        std::string fwd = ellipsize(M, i18n::tr("telim_forwarded_from", {{"name", first.forwardedFrom}}),
                                    CUI_FONT_MEDIUM, 12, innerMax);
        addText(inner, 0, y, fwd, CUI_FONT_MEDIUM, 12, accentC);
        contentW = std::max(contentW, M.width(fwd, CUI_FONT_MEDIUM, 12));
        y += 18;
    }
    // Sender name (incoming, groups, first bubble of a group).
    if (in.group && !mine && first.showSender && m.senderId != 0 && in.session) {
        if (const data::Peer *p = in.session->peer(m.senderId)) {
            if (!p->name.empty()) {
                std::string name = ellipsize(M, p->name, CUI_FONT_MEDIUM,
                                             kNameSize, innerMax);
                addText(inner, 0, y, name, CUI_FONT_MEDIUM, kNameSize,
                        pal.accent);
                contentW = std::max(contentW,
                                    M.width(name, CUI_FONT_MEDIUM, kNameSize));
                y += 19;
            }
        }
    }
    // Reply quote.
    if (m.replyToId != 0) {
        // An unloaded original (older than the window): the quote
        // still jumps to it (load-around), it just cannot preview it.
        std::string who = i18n::tr("telim_original_message");
        std::string quote = i18n::tr("telim_click_to_view");
        if (first.replyTo) {
            quote = first.replyTo->hasMedia() && first.replyTo->media.caption.empty()
                        ? first.replyTo->text
                        : (first.replyTo->hasMedia() ? first.replyTo->media.caption
                                                     : first.replyTo->text);
            if (first.replyTo->mine) who = i18n::tr("telim_you");
            else if (in.session) {
                const data::Peer *p = in.session->peer(first.replyTo->senderId);
                who = p && !p->name.empty() ? p->name : "Message";
            }
        }
        for (char &ch : quote)
            if (ch == '\n') ch = ' ';
        float qw = std::min(innerMax, std::max(
            160.0f, std::max(M.width(who, CUI_FONT_MEDIUM, 12),
                             M.width(quote, CUI_FONT_BODY, 12)) + 18));
        cui_color qbg = mine ? withAlpha(pal.outgoingText, 0.16f)
                             : withAlpha(pal.accent, pal.dark ? 0.18f : 0.08f);
        addRect(inner, cui_rect{0, y, qw, 38}, CUI_CORNERS(6), qbg);
        addRect(inner, cui_rect{0, y, 3, 38}, cui_corners{6, 0, 0, 6}, accentC);
        addText(inner, 10, y + 3, ellipsize(M, who, CUI_FONT_MEDIUM, 12, qw - 16),
                CUI_FONT_MEDIUM, 12, accentC);
        addText(inner, 10, y + 20, ellipsize(M, quote, CUI_FONT_BODY, 12, qw - 16),
                CUI_FONT_BODY, 12, mine ? pal.outgoingMeta : pal.secondary);
        Hit h;
        h.kind = Hit::Quote;
        h.r = cui_rect{0, y, qw, 38};
        h.messageId = m.id;
        h.target = m.replyToId;
        innerHits.push_back(h);
        contentW = std::max(contentW, qw);
        y += 44;
    }

    // Media.
    bool mediaOnly = false;  // no caption/text under the media
    // Batch 8: a lone sticker draws without a bubble, at sticker size.
    const bool stickerOnly = m.media.kind == "sticker" && row.views.size() <= 1 &&
                             m.text.empty() && m.media.caption.empty();
    if (stickerOnly) metaC = pal.muted;
    std::string bodyText;
    if (m.hasMedia()) {
        // Album rows collect every item's visual media; the caption is
        // the first non-empty one (Telegram puts it on one item).
        std::vector<const data::Message *> items;
        for (int vi : row.views) items.push_back((*in.views)[vi].message);
        for (const data::Message *it : items)
            if (!it->media.caption.empty()) {
                bodyText = it->media.caption;
                break;
            }
        if (ex.replaceText && !bodyText.empty()) bodyText = ex.text;
        if (isVisualMedia(m)) {
            float aw = std::min(hl::kAlbumWidth, innerMax);
            float gridH = 0;
            std::vector<hl::Cell> cells;
            if (album) {
                cells = hl::albumGrid((int)items.size(), aw, 3, &gridH);
            } else {
                float ar = (m.media.width > 0 && m.media.height > 0)
                               ? (float)m.media.height / (float)m.media.width
                               : 0.66f;
                if (m.media.kind == "sticker") {
                    aw = std::min(180.0f, innerMax);
                    gridH = aw;
                } else if (m.media.kind == "videoNote") {
                    // Batch 10: round videos are circles (200 px).
                    aw = std::min(200.0f, innerMax);
                    gridH = aw;
                } else {
                    gridH = std::clamp(aw * ar, 120.0f, 360.0f);
                }
                cells.push_back(hl::Cell{0, 0, aw, gridH});
            }
            for (size_t i = 0; i < cells.size() && i < items.size(); i++) {
                const data::Message *it = items[i];
                cui_rect r{cells[i].x, y + cells[i].y, cells[i].w, cells[i].h};
                cui_texture tex = 0;
                if (in.state && in.state->mediaThumbnailFor)
                    tex = in.state->mediaThumbnailFor(in.ui, *it);
                const bool isRound = it->media.kind == "videoNote";
                const cui_corners cr = isRound ? CUI_CORNERS(r.w * 0.5f) : CUI_CORNERS(8);
                if (tex && it->media.kind == "sticker") {
                    addImage(inner, r, tex, CUI_CORNERS(0));
                } else if (tex) {
                    addImage(inner, r, tex, cr);
                } else if (it->media.kind == "sticker" && !it->media.stickerEmoji.empty()) {
                    // Not downloaded / decodable yet: the sticker's emoji.
                    addText(inner, r.x + r.w * 0.5f - 18, r.y + r.h * 0.5f - 20,
                            it->media.stickerEmoji, CUI_FONT_BODY, 32,
                            pal.text);
                } else {
                    addRect(inner, r, cr,
                            mine ? withAlpha(pal.outgoingText, 0.15f) : pal.field);
                    addIcon(inner, r, CUI_ICON_DOWNLOAD, 22,
                            mine ? pal.outgoingText : pal.muted);
                }
                if (it->media.kind == "video" || it->media.kind == "animation" ||
                    it->media.kind == "videoNote") {
                    float cx = r.x + r.w * 0.5f, cy = r.y + r.h * 0.5f;
                    addCircle(inner, cx, cy, 20, CUI_RGBA(0x00000078));
                    addIcon(inner, cui_rect{cx - 10, cy - 10, 20, 20},
                            CUI_ICON_PLAY, 16, rgb(0xFFFFFF));
                    std::string dur = it->media.kind == "animation"
                                          ? std::string("GIF")
                                          : fmtDuration(it->media.duration);
                    float dw = M.width(dur, CUI_FONT_MEDIUM, 11) + 10;
                    float bx = isRound ? r.x + r.w * 0.5f - dw * 0.5f : r.x + 6;
                    float byy = isRound ? r.y + r.h - 28 : r.y + 6;
                    addRect(inner, cui_rect{bx, byy, dw, 18},
                            CUI_CORNERS(9), CUI_RGBA(0x00000078));
                    addText(inner, bx + 5, byy + 2, dur, CUI_FONT_MEDIUM, 11,
                            rgb(0xFFFFFF));
                }
                Hit h;
                h.kind = tex ? Hit::Media : Hit::Download;
                h.r = r;
                h.messageId = it->id;
                innerHits.push_back(h);
            }
            contentW = std::max(contentW, aw);
            y += gridH + 6;
            // Batch 10: a round video's Transcribe button + text.
            if (!album && m.media.kind == "videoNote" && ex.transcribe != 0) {
                layoutTranscribeButton(inner, innerHits, m, ex, M, pal, 0, y);
                y += 34;
                y = layoutTranscript(inner, innerHits, m, ex, M, pal, innerMax, y, contentW);
            }
            mediaOnly = bodyText.empty();
        } else if (m.media.kind == "voice") {
            // Play button, waveform, duration.
            float bw = std::min(innerMax, 250.0f);
            float cy = y + 18;
            cui_color btn = mine ? pal.outgoingText : pal.accent;
            addCircle(inner, 18, cy, 18, btn);
            addIcon(inner, cui_rect{8, cy - 10, 20, 20}, CUI_ICON_PLAY, 16,
                    mine ? pal.outgoing : pal.onAccent);
            Hit h;
            h.kind = m.media.isLocal ? Hit::Voice : Hit::Download;
            h.r = cui_rect{0, y, 36, 36};
            h.messageId = m.id;
            innerHits.push_back(h);
            std::string dur = fmtDuration(m.media.duration);
            float durW = M.width(dur, CUI_FONT_BODY, 12);
            const float trW = ex.transcribe != 0 ? 34 : 0;  // batch 10
            float wx = 46, ww = bw - 46 - durW - 10 - trW;
            int bars = std::max(8, (int)(ww / 4));
            std::vector<float> wf = hl::waveformBars(m.media.waveform, bars);
            cui_color barC = mine ? withAlpha(pal.outgoingText, 0.85f) : pal.accent;
            for (int i = 0; i < bars; i++) {
                float bh = std::max(3.0f, wf[i] * 26);
                addRect(inner, cui_rect{wx + i * 4.0f, cy - bh * 0.5f, 2, bh},
                        CUI_CORNERS(1), barC);
            }
            addText(inner, wx + ww + 10, cy - 8, dur, CUI_FONT_BODY, 12, metaC);
            if (ex.transcribe != 0)
                layoutTranscribeButton(inner, innerHits, m, ex, M, pal, bw - 28, cy - 14);
            contentW = std::max(contentW, bw);
            y += 42;
            y = layoutTranscript(inner, innerHits, m, ex, M, pal, innerMax, y, contentW);
            mediaOnly = bodyText.empty();
        } else {
            // Document / audio: icon tile, name, size.
            float bw = std::min(innerMax, 260.0f);
            cui_color tile = mine ? withAlpha(pal.outgoingText, 0.18f)
                                  : withAlpha(pal.accent, 0.12f);
            addRect(inner, cui_rect{0, y, 40, 40}, CUI_CORNERS(10), tile);
            const char *ic = m.media.kind == "audio" ? CUI_ICON_PLAY : CUI_ICON_FILE;
            addIcon(inner, cui_rect{0, y, 40, 40}, ic, 18, accentC);
            std::string name = m.media.fileName.empty()
                                   ? (m.media.title.empty() ? std::string("File")
                                                            : m.media.title)
                                   : m.media.fileName;
            addText(inner, 50, y + 2,
                    ellipsize(M, name, CUI_FONT_MEDIUM, 13, bw - 50),
                    CUI_FONT_MEDIUM, 13, textC);
            std::string sub = m.media.size > 0 ? fmtSize(m.media.size) : "";
            if (m.media.duration > 0)
                sub += (sub.empty() ? "" : " · ") + fmtDuration(m.media.duration);
            addText(inner, 50, y + 21, sub, CUI_FONT_BODY, 12, metaC);
            Hit h;
            h.kind = m.media.isLocal
                         ? (m.media.kind == "audio" ? Hit::Voice : Hit::Media)
                         : Hit::Download;
            h.r = cui_rect{0, y, bw, 40};
            h.messageId = m.id;
            innerHits.push_back(h);
            contentW = std::max(contentW, bw);
            y += 46;
            mediaOnly = bodyText.empty();
        }
    } else if (m.poll.valid) {
        y = layoutPoll(in, m, M, pal, innerMax, y, inner, innerHits, contentW);
        mediaOnly = true;
    } else if (m.checklist.valid) {
        y = layoutChecklist(in, m, M, pal, innerMax, y, inner, innerHits, contentW);
        mediaOnly = true;
    } else {
        bodyText = ex.replaceText ? ex.text : m.text;
    }

    // Text body + time/ticks.
    std::string meta = i18n::localizeDigits(clockTime(m.date));
    if (first.edited) meta = "edited " + meta;
    // Batch 11: per-message text direction (first strong character;
    // neutral text follows the UI). Lines are aligned to the message's
    // start edge after the bubble width is known.
    struct LineSpan { size_t c0, c1, h0, h1; float w; };
    std::vector<LineSpan> bodyLines;
    const bool msgRtl = i18n::isRtlText(bodyText, in.rtl);
    float metaW = M.width(meta, CUI_FONT_BODY, kMetaSize);
    float ticksW = mine ? 18 : 0;
    float metaBlockW = metaW + ticksW;
    std::vector<std::string> lines;
    float lastLineW = 0;
    // Batch 4: formatted text (entities) goes through the rich layout;
    // plain text keeps the fast word-wrap path below.
    // Batch 5: captions carry their own entities.
    const bool captionBody = m.hasMedia() && !bodyText.empty() &&
                             bodyText == m.media.caption;
    const std::vector<data::TextEntity> &bodyEntities =
        captionBody ? m.media.captionEntities : m.entities;
    const bool rich = !bodyText.empty() && !bodyEntities.empty() &&
                      (bodyText == m.text || captionBody);
    if (rich) {
        auto fontFor = [](uint32_t st) -> cui_font {
            if (st & (richtext::kCode | richtext::kPre)) return CUI_FONT_MONO;
            if (st & richtext::kBold) return CUI_FONT_MEDIUM;
            if ((st & richtext::kItalic) && italicFont() >= 0)
                return (cui_font)italicFont();
            return CUI_FONT_BODY;
        };
        auto sizeFor = [](uint32_t st) -> float {
            return (st & (richtext::kCode | richtext::kPre)) ? kTextSize - 1
                                                             : kTextSize;
        };
        std::vector<richtext::Line> rl = richtext::layoutText(
            bodyText, bodyEntities, innerMax,
            [&](const std::string &s, uint32_t st) {
                return M.width(s, fontFor(st), sizeFor(st));
            });
        auto revealed = [&](int sid) {
            if (!in.state) return false;
            for (const auto &rv : in.state->view.revealedSpoilers)
                if (rv.first == m.id && rv.second == sid) return true;
            return false;
        };
        const cui_color linkC = mine ? pal.outgoingText : pal.accent;
        const cui_color codeBg = mine ? withAlpha(pal.outgoingText, 0.16f)
                                      : withAlpha(pal.accent, pal.dark ? 0.18f : 0.08f);
        for (size_t i = 0; i < rl.size(); i++) {
            const richtext::Line &ln = rl[i];
            float ly = y + i * kLineH;
            const size_t lineC0 = inner.size(), lineH0 = innerHits.size();
            if (ln.pre) {
                // Pre block: one tinted band per line, square inside
                // the block, rounded at its outer corners.
                bool top = i == 0 || !rl[i - 1].pre;
                bool bot = i + 1 == rl.size() || !rl[i + 1].pre;
                cui_corners rc{top ? 6.f : 0.f, top ? 6.f : 0.f,
                               bot ? 6.f : 0.f, bot ? 6.f : 0.f};
                addRect(inner, cui_rect{-4, ly, innerMax + 8, kLineH}, rc, codeBg);
            }
            for (const richtext::Run &r : ln.runs) {
                uint32_t st = r.style;
                cui_font f = fontFor(st);
                float fs = sizeFor(st);
                bool covered = (st & richtext::kSpoiler) && !revealed(r.spoilerId);
                cui_color c = textC;
                if (st & (richtext::kLink | richtext::kEntity)) c = linkC;
                else if ((st & richtext::kItalic) && italicFont() < 0)
                    c = mine ? withAlpha(pal.outgoingText, 0.82f) : pal.muted;
                if ((st & richtext::kCode) && !(st & richtext::kPre))
                    addRect(inner, cui_rect{r.x - 1, ly + 1, r.w + 2, kLineH - 2},
                            CUI_CORNERS(4), codeBg);
                if (covered) {
                    addRect(inner, cui_rect{r.x, ly + 2, r.w, kLineH - 4},
                            CUI_CORNERS(4),
                            mine ? withAlpha(pal.outgoingText, 0.45f)
                                 : withAlpha(textC, pal.dark ? 0.35f : 0.22f));
                    Hit h;
                    h.kind = Hit::Spoiler;
                    h.r = cui_rect{r.x, ly, r.w, kLineH};
                    h.messageId = m.id;
                    h.kbRow = r.spoilerId;
                    innerHits.push_back(h);
                    continue;
                }
                if ((st & richtext::kCustomEmoji) && in.state &&
                    in.state->customEmojiTexture) {
                    cui_texture ce = in.state->customEmojiTexture(
                        in.ui, richtext::customEmojiIdOf(r.url));
                    if (ce) {
                        float side = kLineH - 2;
                        addImage(inner, cui_rect{r.x + (r.w - side) * 0.5f, ly + 1, side, side},
                                 ce, CUI_CORNERS(0));
                        continue;
                    }
                }
                addText(inner, r.x, ly + 1 + (kTextSize - fs) * 0.5f, r.text, f,
                        fs, c);
                // Ink width of the run (trailing spaces excluded) for
                // the decoration lines.
                size_t endInk = r.text.find_last_not_of(' ');
                float inkW = endInk == std::string::npos
                                 ? 0
                                 : (endInk + 1 == r.text.size()
                                        ? r.w
                                        : M.width(r.text.substr(0, endInk + 1), f, fs));
                bool underline = (st & richtext::kUnderline) ||
                                 ((st & richtext::kLink) && mine);
                if (underline && inkW > 0)
                    addRect(inner, cui_rect{r.x, ly + kLineH - 3, inkW, 1},
                            CUI_CORNERS(0), c);
                if ((st & richtext::kStrike) && inkW > 0)
                    addRect(inner, cui_rect{r.x, ly + kLineH * 0.5f + 1, inkW, 1},
                            CUI_CORNERS(0), c);
                if ((st & richtext::kLink) && !r.url.empty()) {
                    Hit h;
                    h.kind = Hit::Link;
                    h.r = cui_rect{r.x, ly, r.w, kLineH};
                    h.messageId = m.id;
                    h.emoji = r.url;
                    innerHits.push_back(h);
                }
            }
            float lw = ln.pre ? innerMax : ln.width;
            if (!ln.pre)
                bodyLines.push_back({lineC0, inner.size(), lineH0, innerHits.size(), ln.width});
            contentW = std::max(contentW, lw);
            lastLineW = lw;
            lines.push_back(std::string());  // count only (meta placement)
        }
        y += rl.size() * kLineH;
    } else if (!bodyText.empty()) {
        lines = hl::wrapText(bodyText, innerMax, [&](const std::string &s) {
            return M.width(s, CUI_FONT_BODY, kTextSize);
        });
        for (size_t i = 0; i < lines.size(); i++) {
            float lw = M.width(lines[i], CUI_FONT_BODY, kTextSize);
            bodyLines.push_back({inner.size(), inner.size() + 1, innerHits.size(),
                                 innerHits.size(), lw});
            addText(inner, 0, y + i * kLineH + 1, lines[i], CUI_FONT_BODY,
                    kTextSize, textC);
            contentW = std::max(contentW, lw);
            lastLineW = lw;
        }
        y += lines.size() * kLineH;
    }
    // Reactions (chips under the content).
    if (!first.reactions.empty()) {
        y += 4;
        float rx = 0, rowH = 24;
        for (const ReactionView &r : first.reactions) {
            char cnt[16];
            std::snprintf(cnt, sizeof cnt, "%d", r.count);
            float ew = 16;  // emoji cell
            float cw = M.width(cnt, CUI_FONT_MEDIUM, 12);
            float chipW = 8 + ew + 4 + cw + 9;
            if (rx > 0 && rx + chipW > innerMax) {
                rx = 0;
                y += rowH + 4;
            }
            cui_color bg = r.mine ? (mine ? withAlpha(pal.outgoingText, 0.9f)
                                          : pal.accent)
                                  : (mine ? withAlpha(pal.outgoingText, 0.18f)
                                          : withAlpha(pal.accent, pal.dark ? 0.2f : 0.1f));
            cui_color fg = r.mine ? (mine ? pal.outgoing : pal.onAccent)
                                  : (mine ? pal.outgoingText : pal.accent);
            addRect(inner, cui_rect{rx, y, chipW, rowH}, CUI_CORNERS(rowH * 0.5f), bg);
            Cmd emo;
            emo.kind = Cmd::Text;
            emo.r = cui_rect{rx + 8, y + 4, ew, 16};
            emo.font = -1;  // emoji marker: drawn with cui_draw_emoji
            emo.fill = fg;  // tint for the icon fallback
            emo.s = r.emoji;
            inner.push_back(emo);
            addText(inner, rx + 8 + ew + 4, y + 5, cnt, CUI_FONT_MEDIUM, 12, fg);
            Hit h;
            h.kind = Hit::Reaction;
            h.r = cui_rect{rx, y, chipW, rowH};
            h.messageId = m.id;
            h.emoji = r.emoji;
            innerHits.push_back(h);
            rx += chipW + 6;
            contentW = std::max(contentW, rx - 6);
        }
        y += rowH;
    }
    // Meta: inline on the last text line when it fits, else own line.
    float metaY;
    bool inlineMeta = !lines.empty() && first.reactions.empty() &&
                      lastLineW + 10 + metaBlockW <= innerMax;
    if (inlineMeta) {
        metaY = y - kLineH + 5;
        contentW = std::max(contentW, lastLineW + 10 + metaBlockW);
    } else {
        y += mediaOnly ? 0 : 3;
        metaY = y;
        y += 15;
        contentW = std::max(contentW, metaBlockW);
    }
    y += kBubblePadY - (inlineMeta ? 0 : 2);
    // Batch 5: "N comments" (channel posts with a discussion group) /
    // "N replies" (group messages with a reply thread) bar at the
    // bottom of the bubble; not on the root of the open thread.
    const bool commentsBar =
        m.hasReplyInfo && m.id > 0 && !m.scheduled &&
        (m.isChannelPost || m.replyCount > 0) &&
        !(in.state && in.state->threadRootId == m.id);
    float commentsY = 0;
    if (commentsBar) {
        contentW = std::max(contentW, std::min(innerMax, 220.0f));
        commentsY = y;
        y += 38;
    }
    float bubbleW = std::max(contentW + 2 * kBubblePadX, 64.0f);
    bubbleW = std::min(bubbleW, maxW);
    float bubbleH = y;
    float innerW = bubbleW - 2 * kBubblePadX;
    // Batch 11: a line goes to the right edge (in this pre-mirror
    // frame) when the message direction differs from the UI direction;
    // the RTL mirror below then puts every line at its start edge.
    if (msgRtl != in.rtl) {
        for (const LineSpan &L : bodyLines) {
            float dx = std::max(0.0f, innerW - L.w);
            for (size_t k = L.c0; k < L.c1 && k < inner.size(); k++) inner[k].r.x += dx;
            for (size_t k = L.h0; k < L.h1 && k < innerHits.size(); k++) innerHits[k].r.x += dx;
        }
    }
    if (commentsBar) {
        cui_color lc = mine ? withAlpha(pal.outgoingText, 0.25f) : pal.line;
        addRect(inner, cui_rect{-kBubblePadX, commentsY, bubbleW, 1}, CUI_CORNERS(0), lc);
        std::string label = hl::commentsLabel(m.replyCount, m.isChannelPost);
        addIcon(inner, cui_rect{0, commentsY + 9, 20, 20}, CUI_ICON_MESSAGE_SQUARE, 16,
                accentC);
        addText(inner, 26, commentsY + 11, label, CUI_FONT_MEDIUM, 13, accentC);
        addIcon(inner, cui_rect{innerW - 18, commentsY + 9, 20, 20},
                CUI_ICON_CHEVRON_RIGHT, 16, accentC);
        Hit h;
        h.kind = Hit::Comments;
        h.r = cui_rect{-kBubblePadX, commentsY, bubbleW, 38};
        h.messageId = m.id;
        innerHits.push_back(h);
    }
    // Meta position: at the end edge of the message's direction (right
    // for LTR text, left for RTL text — batch 11). In this pre-mirror
    // frame that is the right edge when the message and UI directions
    // agree; the RTL mirror flips it.
    float metaX = msgRtl == in.rtl ? innerW - metaBlockW : 0;
    addText(inner, metaX, metaY, meta, CUI_FONT_BODY, kMetaSize, metaC);
    if (mine) {
        const char *tick = CUI_ICON_CHECK;
        cui_color tc = metaC;
        switch (m.status) {
            case data::Message::Status::Read: tick = CUI_ICON_CHECK_CHECK; break;
            case data::Message::Status::Sent: tick = CUI_ICON_CHECK; break;
            case data::Message::Status::Sending: tick = CUI_ICON_CLOCK; break;
            case data::Message::Status::Failed:
                tick = CUI_ICON_CIRCLE_ALERT;
                tc = pal.dark ? rgb(0xFFC2CB) : rgb(0xFFD6DD);
                break;
        }
        addIcon(inner, cui_rect{metaX + metaW + 3, metaY - 1, 14, 14}, tick, 13, tc);
    }

    // Bubble placement.
    float bx = mine ? in.width - bubbleW : leftInset;
    float by = 0;
    cui_corners rad = CUI_CORNERS(kRadius);
    if (last.lastInGroup) {
        if (mine) rad.br = kSenderCorner;
        else rad.bl = kSenderCorner;
    }
    cui_color bg = mine ? pal.outgoing : pal.incoming;
    if (!stickerOnly)
        addRect(out.cmds, cui_rect{bx, by, bubbleW, bubbleH}, rad, bg,
                mine ? cui_color{} : pal.line, mine ? 0 : 1);
    Hit bubbleHit;
    bubbleHit.kind = Hit::Bubble;
    bubbleHit.r = cui_rect{bx, by, bubbleW, bubbleH};
    bubbleHit.messageId = m.id;
    // Inner elements offset into the bubble.
    for (Cmd &c : inner) {
        c.r.x += bx + kBubblePadX;
        c.r.y += by;
        out.cmds.push_back(std::move(c));
    }
    for (Hit &h : innerHits) {
        h.r.x += bx + kBubblePadX;
        h.r.y += by;
        out.hits.push_back(std::move(h));
    }
    float rowBottom = by + bubbleH;

    // Avatar (incoming, groups, last bubble of the group).
    if (showAvatar && last.lastInGroup && in.session) {
        const data::Peer *p = m.senderId ? in.session->peer(m.senderId) : nullptr;
        if (p && !p->name.empty()) {
            float cy = rowBottom - kAvatar * 0.5f;
            addCircle(out.cmds, kAvatar * 0.5f, cy, kAvatar * 0.5f,
                      avatarColor(m.senderId));
            std::string ini = initialsOf(p->name);
            float iw = M.width(ini, CUI_FONT_MEDIUM, 12);
            addText(out.cmds, kAvatar * 0.5f - iw * 0.5f, cy - 8, ini,
                    CUI_FONT_MEDIUM, 12, rgb(0xFFFFFF));
        }
    }

    // Bot inline keyboard under the bubble.
    if (!m.replyMarkupJson.empty() &&
        chathelpers::replyMarkupKind(m.replyMarkupJson) == "inline") {
        chathelpers::InlineKeyboard kb = chathelpers::parseReplyMarkup(m.replyMarkupJson);
        float kw = std::max(bubbleW, std::min(maxW, 280.0f));
        float kx = mine ? in.width - kw : leftInset;
        float ky = rowBottom + 4;
        for (size_t r = 0; r < kb.rows.size(); r++) {
            const auto &rowBtns = kb.rows[r];
            if (rowBtns.empty()) continue;
            float cw = (kw - 4 * (rowBtns.size() - 1)) / rowBtns.size();
            for (size_t c = 0; c < rowBtns.size(); c++) {
                cui_rect br{kx + c * (cw + 4), ky, cw, 32};
                bool live = in.connected && !rowBtns[c].disabled;
                addRect(out.cmds, br, CUI_CORNERS(8),
                        pal.dark ? withAlpha(pal.field, 0.95f) : withAlpha(pal.surface, 0.95f),
                        pal.line, 1);
                std::string label = ellipsize(M, rowBtns[c].text, CUI_FONT_MEDIUM,
                                              13, cw - 12);
                float lw = M.width(label, CUI_FONT_MEDIUM, 13);
                addText(out.cmds, br.x + (cw - lw) * 0.5f, ky + 8, label,
                        CUI_FONT_MEDIUM, 13, live ? pal.accent : pal.muted);
                // Batch 10: the button's kind in its corner (link /
                // inline switch / mini app), as Telegram marks them.
                const std::string &bt = rowBtns[c].type;
                const char *corner = (bt == "url" || bt == "loginUrl" || bt == "webApp")
                                         ? CUI_ICON_ARROW_UP_RIGHT
                                     : bt == "switchInline" ? CUI_ICON_SHARE_2
                                     : bt == "copyText"     ? CUI_ICON_COPY
                                                            : nullptr;
                if (corner)
                    addIcon(out.cmds, cui_rect{br.x + cw - 16, br.y + 2, 14, 14}, corner, 10,
                            live ? pal.accent : pal.muted);
                if (live) {
                    Hit h;
                    h.kind = Hit::Keyboard;
                    h.r = br;
                    h.messageId = m.id;
                    h.kbRow = (int)r;
                    h.kbCol = (int)c;
                    out.hits.push_back(h);
                }
            }
            ky += 36;
        }
        rowBottom = ky;
    }

    // Failed: retry line under the bubble.
    if (mine && m.status == data::Message::Status::Failed) {
        std::string label = i18n::tr("telim_not_sent_retry");
        float lw = M.width(label, CUI_FONT_MEDIUM, 12);
        cui_rect rr{in.width - lw, rowBottom + 4, lw, 16};
        addText(out.cmds, rr.x, rr.y, label, CUI_FONT_MEDIUM, 12, pal.danger);
        Hit h;
        h.kind = Hit::Retry;
        h.r = rr;
        h.messageId = m.id;
        out.hits.push_back(h);
        rowBottom += 22;
    }

    // The bubble hit goes last so inner elements win.
    out.hits.push_back(bubbleHit);
    out.height = rowBottom + (last.lastInGroup ? kBlockGap : kGroupGap);
    // Batch 11: right-to-left UI — mirror the row horizontally (own
    // bubbles on the left, avatars on the right), as Telegram does.
    if (in.rtl) mirrorRow(out, in.width, M);
    return out;
}

// ---------------------------------------------------------------- paint
const char *reactionIconFallback(const std::string &emoji) {
    if (emoji.rfind("\xE2\x9D\xA4", 0) == 0) return CUI_ICON_HEART;       // ❤
    if (emoji.rfind("\xF0\x9F\x91\x8D", 0) == 0) return CUI_ICON_THUMBS_UP;   // 👍
    if (emoji.rfind("\xF0\x9F\x91\x8E", 0) == 0) return CUI_ICON_THUMBS_DOWN; // 👎
    if (emoji.rfind("\xE2\xAD\x90", 0) == 0) return CUI_ICON_STAR;        // ⭐
    return nullptr;
}

struct PaintArgs {
    Cache *cache;
};

void paintList(cui_ctx *ui, cui_rect rect, void *user) {
    PaintArgs *a = static_cast<PaintArgs *>(user);
    Cache *c = a->cache;
    if (c->wheelId) cui_wheel_region(ui, c->wheelId, rect);
    cui_push_clip(ui, rect);
    for (const Cmd &cmd : c->frame) {
        cui_rect r{rect.x + cmd.r.x, rect.y + cmd.r.y, cmd.r.w, cmd.r.h};
        switch (cmd.kind) {
            case Cmd::Rect:
                if (cmd.borderW > 0)
                    cui_draw_rect_border(ui, r, cmd.rad, cmd.fill, cmd.border,
                                         cmd.borderW);
                else
                    cui_draw_rect(ui, r, cmd.rad, cmd.fill);
                break;
            case Cmd::Text:
                if (cmd.font < 0) {
                    if (cui_emoji_supported(ui, cmd.s.c_str(), (int)cmd.s.size())) {
                        cui_draw_emoji(ui, cmd.s.c_str(), (int)cmd.s.size(), r);
                    } else if (const char *ic = reactionIconFallback(cmd.s)) {
                        // No colour-emoji font on this system: the common
                        // reactions fall back to their Lucide glyphs.
                        cui_draw_icon(ui, ic, r, 14, cmd.fill);
                    } else {
                        cui_draw_text(ui, CUI_FONT_BODY, 13, cui_vec2{r.x, r.y},
                                      cmd.fill, cmd.s.c_str(), (int)cmd.s.size());
                    }
                } else {
                    cui_draw_text(ui, cmd.font, cmd.size, cui_vec2{r.x, r.y},
                                  cmd.fill, cmd.s.c_str(), (int)cmd.s.size());
                }
                break;
            case Cmd::Icon:
                cui_draw_icon(ui, cmd.s.c_str(), r, cmd.size, cmd.fill);
                break;
            case Cmd::Image:
                cui_draw_image(ui, cmd.tex, r, cui_rect{0, 0, 1, 1}, cmd.rad,
                               CUI_RGB(0xFFFFFF));
                break;
            case Cmd::Circle:
                cui_draw_circle(ui, cui_vec2{r.x, r.y}, cmd.r.w, cmd.fill);
                break;
            case Cmd::Line:
                break;
        }
    }
    cui_pop_clip(ui);
}

bool inRect(cui_rect r, float x, float y) {
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

}  // namespace

void setItalicFont(int font) { italicFontSlot() = font; }

// ---------------------------------------------------------------- list
void drawMessageList(cui_ctx *ui, data::Session &session, data::Chat &chat,
                     HistoryState &state, HistoryAction &action) {
    Cache &cache = cacheOf(state);
    HistoryState::View &view = state.view;
    const double now = cui_time(ui);
    const bool dark = telim::fluid_assets::dark_theme(ui);
    const Palette pal = paletteFor(dark);

    // ---- chat switch: reset the per-chat view state.
    if (view.chatId != chat.id) {
        view.chatId = chat.id;
        view.list = hl::VirtualList();
        view.list.setEstimate(56);
        view.anchor = hl::ScrollAnchor{};
        view.scrollTop = 0;
        view.olderSerial = view.newerSerial = -1;
        view.unreadBarAfter = state.openUnreadChatId == chat.id
                                  ? state.openUnreadAfter
                                  : hl::firstUnreadId(chat);
        state.openUnreadChatId = 0;
        view.seenNewestId = 0;
        view.menuMessageId = 0;
        cache.layouts.clear();
        cache.gate.invalidate();
        hl::selectionClear(state.selection);
        state.jump = hl::JumpState{};
        if (view.unreadBarAfter != 0) {
            view.anchor.stickToBottom = false;
            view.anchor.key = kUnreadRowKey;
            view.anchor.offset = -48;
        }
    }

    // ---- rows (cached: rebuilt only when the loaded window, the
    // unread bar, the local day or the UI scale change — never per frame)
    std::vector<MessageView> &views = cache.views;
    std::vector<Row> &rows = cache.rows;
    std::vector<int64_t> &messageOrder = cache.messageOrder;
    const float uiScale = cui_dpi_scale(ui);
    {
        uint64_t extra = hl::hashMix(0, view.unreadBarAfter);
        extra = hl::hashMix(extra, (int64_t)dayOf((int64_t)std::time(nullptr)));
        extra = hl::hashMix(extra, (int64_t)std::lround(uiScale * 100));
        extra = hl::hashMix(extra, (int64_t)i18n::revision());  // batch 11: labels
        if (cache.gate.needsRebuild(chat, extra)) {
            views = buildMessageViews(chat);
            rows.clear();
            rows.reserve(views.size() + 8);
            messageOrder.clear();
            messageOrder.reserve(views.size());
            int lastDateRow = -1;
            bool unreadPlaced = false;
            for (size_t i = 0; i < views.size(); i++) {
                const MessageView &v = views[i];
                const data::Message &m = *v.message;
                messageOrder.push_back(m.id);
                if (v.showDateDivider) {
                    Row d;
                    d.kind = Row::Date;
                    d.key = dateRowKey(dayOf(m.date));
                    d.label = pillLabel(m.date);
                    lastDateRow = (int)rows.size();
                    d.dayLabelRow = lastDateRow;
                    rows.push_back(std::move(d));
                }
                if (!unreadPlaced && view.unreadBarAfter != 0 && m.id == view.unreadBarAfter) {
                    // Inside an album: the bar goes above the whole album.
                    if (m.mediaAlbumId != 0 && !rows.empty() &&
                        rows.back().kind == Row::Message &&
                        views[rows.back().views.back()].message->mediaAlbumId ==
                            m.mediaAlbumId) {
                        Row u;
                        u.kind = Row::Unread;
                        u.key = kUnreadRowKey;
                        u.label = i18n::tr("lng_unread_bar_some");
                        u.dayLabelRow = lastDateRow;
                        rows.insert(rows.end() - 1, std::move(u));
                        unreadPlaced = true;
                    }
                }
                if (!unreadPlaced && view.unreadBarAfter != 0 && m.id == view.unreadBarAfter) {
                    Row u;
                    u.kind = Row::Unread;
                    u.key = kUnreadRowKey;
                    u.label = i18n::tr("lng_unread_bar_some");
                    u.dayLabelRow = lastDateRow;
                    rows.push_back(std::move(u));
                    unreadPlaced = true;
                }
                // Album: extend the previous message row when this message
                // continues its album (same album id, same sender, no divider).
                if (m.mediaAlbumId != 0 && !v.showDateDivider && !rows.empty() &&
                    rows.back().kind == Row::Message) {
                    const MessageView &pv = views[rows.back().views.back()];
                    if (pv.message->mediaAlbumId == m.mediaAlbumId &&
                        pv.message->senderId == m.senderId &&
                        pv.message->mine == m.mine && rows.back().views.size() < 10) {
                        rows.back().views.push_back((int)i);
                        continue;
                    }
                }
                Row r;
                r.kind = Row::Message;
                r.key = m.id;
                r.views.push_back((int)i);
                r.dayLabelRow = lastDateRow;
                rows.push_back(std::move(r));
            }
            // Album rows: grouping flags come from the last item of the row.
            std::vector<int64_t> keys;
            keys.reserve(rows.size());
            for (const Row &r : rows) keys.push_back(r.key);
            view.list.setKeys(keys);
            hl::selectionPrune(state.selection, messageOrder);
        }
    }

    // ---- canvas (rect = last frame's layout)
    PaintArgs args{&cache};
    cache.wheelId = cui_make_id(ui, "history-wheel");
    // The canvas sits in a stack so the message menu's width probe
    // (below) overlays it instead of taking a row of the column. The
    // stack closes when this function returns, after the menu.
    cui_box stackBox{};
    stackBox.dir = CUI_STACK;
    stackBox.width = CUI_FILL;
    stackBox.height = CUI_FILL;
    cui_box_begin(ui, &stackBox);
    struct StackEnd {
        cui_ctx *ui;
        ~StackEnd() { cui_box_end(ui); }
    } stackEnd{ui};
    cui_canvas_result res = cui_canvas(ui, "history-canvas", CUI_FILL, CUI_FILL,
                                       paintList, &args, sizeof args);
    // A right click opens the message menu (drawn right after the
    // canvas so it anchors on it; the menu content is the message hit
    // by the click, recorded below — one frame behind is fine, the
    // popup opens on the press and stays).
    cache.frame.clear();
    const float W = res.rect.w;
    const float H = res.rect.h;
    view.viewport = H;
    if (W <= 0 || H <= 0) {
        cui_request_redraw(ui);
        return;
    }
    const bool selecting = state.selection.active();
    const float gutter = selecting ? kSelectGutter : 0;
    const float contentW = std::max(200.0f, W - 2 * kSidePad - gutter);
    if (std::fabs(view.lastWidth - contentW) > 0.5f) {
        // Width change: every row re-measures; the anchor keeps the
        // reading position.
        view.list.invalidateMeasurements();
        view.lastWidth = contentW;
    }
    const float topPad = 8, bottomPad = 12;

    LayoutInput base;
    base.views = &views;
    base.width = contentW;
    base.group = chat.kind == "Group";
    base.connected = state.connected || state.keyboardsEnabled;
    base.session = &session;
    base.state = &state;
    base.ui = ui;
    base.pal = pal;
    base.scale = uiScale;
    base.rtl = i18n::rtl();
    auto measureRow = [&](int idx) -> RowLayout & {
        LayoutInput in = base;
        in.row = &rows[idx];
        uint64_t sig = rowSignature(in);
        RowLayout &lay = cache.layouts[rows[idx].key];
        if (lay.signature != sig || lay.cmds.empty()) {
            lay = layoutRow(in);
            lay.signature = sig;
        }
        if (!view.list.isMeasured(idx, sig))
            view.list.setMeasured(idx, lay.height, sig);
        return lay;
    };

    // ---- resolve the anchor (prepends / re-measures since last frame)
    float total = view.list.totalHeight() + topPad + bottomPad;
    float scrollTop = hl::resolveAnchor(view.list, view.anchor, H - topPad - bottomPad,
                                        view.scrollTop);

    // ---- input: wheel, keys, scrollbar drag
    bool userScrolled = false;
    cui_vec2 wheel{0, 0};
    if (cui_wheel_take(ui, cache.wheelId, &wheel) && wheel.y != 0) {
        scrollTop -= wheel.y * 48.0f;
        userScrolled = true;
    }
    if (res.hovered && !cui_wants_keyboard(ui)) {
        if (cui_key_pressed(ui, CUI_KEY_PAGE_UP)) { scrollTop -= H * 0.85f; userScrolled = true; }
        if (cui_key_pressed(ui, CUI_KEY_PAGE_DOWN)) { scrollTop += H * 0.85f; userScrolled = true; }
    }
    const float listViewport = H - topPad - bottomPad;
    total = view.list.totalHeight();
    scrollTop = hl::clampScroll(scrollTop, total, listViewport);
    cui_vec2 mp = cui_mouse_pos(ui);
    const float mx = mp.x - res.rect.x, my = mp.y - res.rect.y;
    const bool clicked = res.hovered && cui_mouse_clicked(ui, CUI_MOUSE_LEFT);
    const bool rightClicked = res.hovered && cui_mouse_clicked(ui, CUI_MOUSE_RIGHT);
    bool clickConsumed = false;
    if (rightClicked) {
        view.menuMessageId = 0;  // set below from the hit
        view.menuFrames = 0;
    }
    // Scrollbar (overlay, right edge).
    float thumbH = 0, thumbY = 0;
    const bool scrollable = total > listViewport + 1;
    if (scrollable) {
        thumbH = std::max(32.0f, listViewport * listViewport / total);
        thumbY = topPad + (listViewport - thumbH) * (scrollTop / (total - listViewport));
        cui_rect track{W - 10, topPad, 10, listViewport};
        if (clicked && inRect(track, mx, my)) {
            view.draggingThumb = true;
            view.dragOffset = (my >= thumbY && my <= thumbY + thumbH) ? my - thumbY : thumbH * 0.5f;
            clickConsumed = true;
        }
        if (view.draggingThumb) {
            if (cui_mouse_down(ui, CUI_MOUSE_LEFT)) {
                float t = (my - view.dragOffset - topPad) / std::max(1.0f, listViewport - thumbH);
                scrollTop = hl::clampScroll(t * (total - listViewport), total, listViewport);
                userScrolled = true;
            } else {
                view.draggingThumb = false;
            }
        }
    } else {
        view.draggingThumb = false;
    }

    // ---- jump to message
    hl::ScrollAnchor jumpAnchor;
    bool jumped = false;
    {
        int targetIdx = -1;
        if (state.jump.target != 0) {
            for (size_t i = 0; i < rows.size() && targetIdx < 0; i++)
                if (rows[i].kind == Row::Message)
                    for (int vi : rows[i].views)
                        if (views[vi].message->id == state.jump.target) targetIdx = (int)i;
        }
        int64_t targetId = state.jump.target;
        hl::JumpStep js = hl::stepJump(state.jump, targetIdx >= 0, now);
        if (js.needLoad) {
            action.pageDirection = 2;
            action.page = hl::aroundPage(targetId);
        }
        if (js.scrollNow && targetIdx >= 0) {
            measureRow(targetIdx);
            scrollTop = hl::scrollToReveal(view.list, targetIdx, scrollTop, listViewport, true);
            userScrolled = true;
            // Keep the target where it was put while the rows around it
            // get measured.
            jumped = true;
            jumpAnchor.stickToBottom = false;
            jumpAnchor.key = rows[targetIdx].key;
            jumpAnchor.offset = scrollTop - view.list.offsetOf(targetIdx);
        }
    }

    // ---- measure the visible range, keeping the first visible row put
    // The anchor the measurement keeps fixed: the jump target after a
    // jump, the row under the viewport top after a user scroll, else
    // last frame's anchor (which may be "stuck to the bottom", or a row
    // such as the unread bar on open — never re-derived from estimated
    // heights, which would wrongly snap to the bottom).
    hl::ScrollAnchor keep = jumped ? jumpAnchor
                            : userScrolled
                                ? hl::captureAnchor(view.list, scrollTop, listViewport)
                                : view.anchor;
    for (int pass = 0; pass < 4; pass++) {
        hl::ScrollAnchor a = keep;
        hl::VirtualList::Range rg = view.list.visibleRange(scrollTop, listViewport, kOverscan);
        bool changed = false;
        float before = view.list.totalHeight();
        for (int i = rg.first; i <= rg.last; i++) {
            float h0 = view.list.heightAt(i);
            measureRow(i);
            if (view.list.heightAt(i) != h0) changed = true;
        }
        if (!changed && before == view.list.totalHeight()) break;
        cui_request_redraw(ui);
        scrollTop = hl::resolveAnchor(view.list, a, listViewport, scrollTop);
    }
    total = view.list.totalHeight();
    scrollTop = hl::clampScroll(scrollTop, total, listViewport);
    // Short history: pin it to the bottom of the viewport.
    float yBase = topPad;
    if (total < listViewport) yBase = topPad + (listViewport - total);

    // ---- emit visible rows
    hl::VirtualList::Range rg = view.list.visibleRange(scrollTop, listViewport, 0);
    view.drawnFirst = rg.first;
    view.drawnLast = rg.last;
    const float x0 = kSidePad + gutter;
    int64_t hoverMessage = 0;
    for (int i = rg.first; i <= rg.last; i++) {
        RowLayout &lay = measureRow(i);
        float ry = yBase + view.list.offsetOf(i) - scrollTop;
        const Row &row = rows[i];
        // Row backgrounds: selection / jump highlight.
        if (row.kind == Row::Message) {
            int64_t mid = views[row.views.front()].message->id;
            bool sel = false;
            for (int vi : row.views) sel = sel || state.selection.contains(views[vi].message->id);
            float hlA = 0;
            for (int vi : row.views)
                hlA = std::max(hlA, hl::highlightAlpha(state.jump, views[vi].message->id, now));
            float rowH = view.list.heightAt(i);
            if (sel)
                addRect(cache.frame, cui_rect{0, ry - 2, W, rowH}, CUI_CORNERS(0),
                        withAlpha(pal.accent, dark ? 0.22f : 0.12f));
            if (hlA > 0) {
                addRect(cache.frame, cui_rect{0, ry - 2, W, rowH}, CUI_CORNERS(0),
                        withAlpha(pal.accent, (dark ? 0.28f : 0.18f) * hlA));
                cui_request_redraw(ui);
            }
            if (selecting) {
                // Selection check circle in the gutter.
                float cy = ry + std::min(rowH, 40.0f) * 0.5f;
                if (sel) {
                    addCircle(cache.frame, kSidePad * 0.5f + 12, cy, 10, pal.accent);
                    addIcon(cache.frame, cui_rect{kSidePad * 0.5f + 4, cy - 8, 16, 16},
                            CUI_ICON_CHECK, 13, pal.onAccent);
                } else {
                    addCircle(cache.frame, kSidePad * 0.5f + 12, cy, 10, pal.line);
                    addCircle(cache.frame, kSidePad * 0.5f + 12, cy, 8.5f,
                              dark ? pal.chat : pal.surface);
                }
            }
            if (my >= ry && my < ry + rowH && res.hovered) hoverMessage = mid;
        }
        for (const Cmd &c : lay.cmds) {
            Cmd t = c;
            t.r.x += x0;
            t.r.y += ry;
            cache.frame.push_back(std::move(t));
        }
        // Hit testing (this frame's geometry, mouse from this frame).
        if ((clicked || rightClicked) && !clickConsumed) {
            const float lx = mx - x0, ly = my - ry;
            for (const Hit &h : lay.hits) {
                if (!inRect(h.r, lx, ly)) continue;
                if (rightClicked) {
                    view.menuMessageId = h.messageId;
                    break;
                }
                clickConsumed = true;
                if (selecting) {
                    bool shift = (cui_key_mods(ui) & CUI_MOD_SHIFT) != 0;
                    hl::selectionClick(state.selection, messageOrder, h.messageId, shift);
                    break;
                }
                switch (h.kind) {
                    case Hit::Quote:
                        hl::requestJump(state.jump, h.target, now, h.messageId);
                        break;
                    case Hit::Media: action.openMediaMessageId = h.messageId; break;
                    case Hit::Voice: action.playVoiceMessageId = h.messageId; break;
                    case Hit::Download: action.downloadMediaMessageId = h.messageId; break;
                    case Hit::Reaction:
                        action.reactionMessageId = h.messageId;
                        action.reactionEmoji = h.emoji;
                        break;
                    case Hit::Keyboard: {
                        const data::Message *km = findMessageInWindow(chat, h.messageId);
                        if (km) {
                            chathelpers::InlineKeyboard kb =
                                chathelpers::parseReplyMarkup(km->replyMarkupJson);
                            if (h.kbRow < (int)kb.rows.size() &&
                                h.kbCol < (int)kb.rows[h.kbRow].size()) {
                                action.keyboardAction.pressed = true;
                                action.keyboardAction.row = h.kbRow;
                                action.keyboardAction.col = h.kbCol;
                                action.keyboardAction.button = kb.rows[h.kbRow][h.kbCol];
                                action.keyboardMessageId = h.messageId;
                            }
                        }
                        break;
                    }
                    case Hit::Retry: action.retryMessageId = h.messageId; break;
                    case Hit::Transcribe: action.transcribeMessageId = h.messageId; break;
                    case Hit::TranscriptToggle:
                        action.transcriptToggleMessageId = h.messageId;
                        break;
                    case Hit::Link:
                        if (richtext::isOpenableUrl(h.emoji)) action.openUrl = h.emoji;
                        break;
                    case Hit::Spoiler:
                        state.view.revealedSpoilers.emplace_back(h.messageId, h.kbRow);
                        break;
                    case Hit::PollOption: {
                        const data::Message *pm = findMessageInWindow(chat, h.messageId);
                        if (!pm || !polls::canVote(pm->poll)) break;
                        if (pm->poll.multiple) {
                            auto &sel = state.pollSelection[pm->id];
                            sel = polls::toggleSelection(sel, h.kbRow, true);
                        } else {
                            action.pollVoteMessageId = pm->id;
                            action.pollVoteOptions = {h.kbRow};
                        }
                        break;
                    }
                    case Hit::PollAction:
                        if (h.emoji == "vote") {
                            auto it = state.pollSelection.find(h.messageId);
                            if (it != state.pollSelection.end() && !it->second.empty()) {
                                action.pollVoteMessageId = h.messageId;
                                action.pollVoteOptions = it->second;
                                state.pollSelection.erase(it);
                            }
                        } else if (h.emoji == "voters") {
                            action.pollVotersMessageId = h.messageId;
                        } else if (h.emoji == "explain") {
                            state.pollExplainId =
                                state.pollExplainId == h.messageId ? 0 : h.messageId;
                        }
                        break;
                    case Hit::Task: {
                        const data::Message *tm = findMessageInWindow(chat, h.messageId);
                        if (!tm) break;
                        for (const auto &t : tm->checklist.tasks)
                            if (t.id == h.kbRow) {
                                action.checklistMessageId = tm->id;
                                action.checklistTaskId = t.id;
                                action.checklistDone = !t.done();
                            }
                        break;
                    }
                    case Hit::Comments:
                        action.openThreadMessageId = h.messageId;
                        break;
                    case Hit::Bubble:
                        // Ctrl+click starts / extends a selection.
                        if (cui_key_mods(ui) & CUI_MOD_PRIMARY)
                            hl::selectionClick(state.selection, messageOrder, h.messageId, false);
                        break;
                }
                break;
            }
            // Selection mode: a click anywhere on the row toggles it.
            if (selecting && !clickConsumed && clicked && row.kind == Row::Message &&
                ly >= -2 && ly < view.list.heightAt(i)) {
                bool shift = (cui_key_mods(ui) & CUI_MOD_SHIFT) != 0;
                hl::selectionClick(state.selection, messageOrder,
                                   views[row.views.front()].message->id, shift);
                clickConsumed = true;
            }
        }
    }
    (void)hoverMessage;
    // Newest message seen so far / unread messages below the viewport
    // (for the jump-to-bottom counter): incoming messages after the
    // last visible row that are newer than both the unread boundary and
    // anything already shown.
    int unreadBelow = 0;
    if (rg.last >= 0) {
        for (int i = rg.first; i <= rg.last; i++)
            if (rows[i].kind == Row::Message)
                for (int vi : rows[i].views)
                    view.seenNewestId = std::max(view.seenNewestId, views[vi].message->id);
        int64_t boundary = view.unreadBarAfter != 0
                               ? std::max(view.unreadBarAfter, view.seenNewestId + 1)
                               : view.seenNewestId + 1;
        for (int i = rg.last + 1; i < (int)rows.size(); i++)
            if (rows[i].kind == Row::Message)
                for (int vi : rows[i].views) {
                    const data::Message *bm = views[vi].message;
                    if (!bm->mine && bm->id >= boundary) unreadBelow++;
                }
    }
    if (!chat.historyAtEnd) unreadBelow = std::max(unreadBelow, chat.unread);

    // Sticky date pill when the day's own pill has scrolled away.
    if (rg.first >= 0 && rg.first < (int)rows.size()) {
        int dr = rows[rg.first].dayLabelRow;
        if (dr >= 0 && dr != rg.first && dr < (int)rows.size() &&
            yBase + view.list.offsetOf(rg.first) - scrollTop < topPad + 4) {
            Measure M{ui};
            const std::string &label = rows[dr].label;
            float tw = M.width(label, CUI_FONT_MEDIUM, 12);
            float pw = tw + 20;
            float px = kSidePad + gutter + (contentW - pw) * 0.5f;
            // Batch 3: the sticky pill gets its own band on the chat
            // background, so it never sits on top of a bubble — the
            // bubble scrolls under the band instead.
            addRect(cache.frame, cui_rect{0, 0, W, 38}, CUI_CORNERS(0), pal.chat);
            addRect(cache.frame, cui_rect{px, 8, pw, 24}, CUI_CORNERS(12),
                    dark ? withAlpha(pal.field, 0.95f) : withAlpha(pal.surface, 0.95f),
                    dark ? cui_color{} : pal.line, dark ? 0 : 1);
            addText(cache.frame, px + 10, 13, label, CUI_FONT_MEDIUM, 12, pal.secondary);
        }
    }

    // Typing indicator (bottom-left, over the list).
    if (chat.typing) {
        Measure M{ui};
        std::string t = chat.title + " is typing…";
        float tw = M.width(t, CUI_FONT_BODY, 12);
        addRect(cache.frame, cui_rect{kSidePad, H - 30, tw + 20, 22}, CUI_CORNERS(11),
                dark ? withAlpha(pal.field, 0.95f) : withAlpha(pal.surface, 0.95f));
        addText(cache.frame, kSidePad + 10, H - 26, t, CUI_FONT_BODY, 12, pal.accent);
    }

    // Scrollbar thumb.
    if (scrollable && (res.hovered || view.draggingThumb)) {
        addRect(cache.frame, cui_rect{W - 7, thumbY, 4, thumbH}, CUI_CORNERS(2),
                withAlpha(pal.muted, view.draggingThumb ? 0.7f : 0.4f));
    }

    // ---- jump-to-bottom button with the unread counter
    float distBottom = total - (scrollTop + listViewport);
    bool showJump = distBottom > 240 || !chat.historyAtEnd;
    if (showJump) {
        float cx = W - kSidePad - 20, cy = H - 20 - 12;
        addCircle(cache.frame, cx, cy + 1.5f, 21, withAlpha(pal.text, dark ? 0.35f : 0.08f));
        addCircle(cache.frame, cx, cy, 20, dark ? pal.field : pal.surface);
        addIcon(cache.frame, cui_rect{cx - 10, cy - 10, 20, 20}, CUI_ICON_CHEVRON_DOWN, 18,
                pal.secondary);
        if (unreadBelow > 0) {
            char cnt[16];
            std::snprintf(cnt, sizeof cnt, "%d", unreadBelow);
            Measure M{ui};
            float bw = std::max(20.0f, M.width(cnt, CUI_FONT_MEDIUM, 11) + 10);
            addRect(cache.frame, cui_rect{cx - bw * 0.5f, cy - 34, bw, 20}, CUI_CORNERS(10),
                    pal.accent);
            addText(cache.frame, cx - M.width(cnt, CUI_FONT_MEDIUM, 11) * 0.5f, cy - 31, cnt,
                    CUI_FONT_MEDIUM, 11, pal.onAccent);
        }
        if (clicked && !clickConsumed && (mx - cx) * (mx - cx) + (my - cy) * (my - cy) <= 22 * 22) {
            clickConsumed = true;
            if (!state.jump.returnStack.empty()) {
                // Back to where a reply-quote jump started.
                int64_t back = state.jump.returnStack.back();
                state.jump.returnStack.pop_back();
                hl::requestJump(state.jump, back, now);
            } else if (!chat.historyAtEnd) {
                action.pageDirection = 3;
                action.page = hl::PageRequest{0, 0, 50};
                view.anchor = hl::ScrollAnchor{};
                view.anchor.stickToBottom = true;
                view.scrollTop = 0;
                return;
            } else {
                scrollTop = std::max(0.0f, total - listViewport);
                userScrolled = true;
            }
        }
    }

    // ---- pagination
    int64_t oldestId = 0, newestId = 0;
    for (const data::Message &m : chat.messages)
        if (m.id > 0) {
            if (oldestId == 0) oldestId = m.id;
            newestId = m.id;
        }
    if (view.olderSerial != -1 &&
        (chat.historyPageSerial != view.olderSerial || now - view.olderAt > 10))
        view.olderSerial = -1;
    if (view.newerSerial != -1 &&
        (chat.historyPageSerial != view.newerSerial || now - view.newerAt > 10))
        view.newerSerial = -1;
    if (action.pageDirection == -1 && chat.historyLoaded && oldestId != 0 &&
        view.olderSerial == -1 &&
        hl::wantOlder(scrollTop, kPageThreshold, chat.historyAtStart)) {
        action.pageDirection = 0;
        action.page = hl::olderPage(oldestId);
        view.olderSerial = chat.historyPageSerial;
        view.olderAt = now;
    } else if (action.pageDirection == -1 && chat.historyLoaded && newestId != 0 &&
               view.newerSerial == -1 &&
               hl::wantNewer(scrollTop, listViewport, total, kPageThreshold,
                             chat.historyAtEnd)) {
        action.pageDirection = 1;
        action.page = hl::newerPage(newestId);
        view.newerSerial = chat.historyPageSerial;
        view.newerAt = now;
    }

    // CUI redraws on input only: keep frames coming while a jump, a
    // page or a re-measure is still settling.
    if (state.jump.target != 0 || action.pageDirection >= 0 || jumped ||
        userScrolled || view.olderSerial != -1 || view.newerSerial != -1)
        cui_request_redraw(ui);

    // ---- keep the anchor for the next frame
    view.scrollTop = scrollTop;
    // All visible rows are measured now, so "at the bottom" is real.
    if (userScrolled || !view.anchor.stickToBottom || chat.messages.empty())
        view.anchor = hl::captureAnchor(view.list, scrollTop, listViewport);
    else
        view.anchor.stickToBottom = true;
    // An explicit scroll to the bottom re-sticks; stuck + new message
    // keeps following.
    if (!chat.historyAtEnd) view.anchor.stickToBottom = false;

    // Translate the draw list for the short-history offset already
    // applied (yBase) — nothing else to do; rows were placed with it.

    // ---- context menu (anchored on the canvas, opens at the pointer)
    if (view.menuMessageId != 0) {
        if (const data::Message *mm = findMessageInWindow(chat, view.menuMessageId)) {
            telim::menu::Menu menu =
                telim::menu::messageContextMenu(*mm, mm->mine, hl::canCopyLink(chat));
            // A CUI context menu is at least as wide as its anchor (the
            // whole canvas). It must anchor on the canvas on the frame
            // the right click opens it; on later frames a 220px probe
            // becomes the anchor, so the menu keeps the Fluid width.
            if (view.menuFrames++ > 0 && !rightClicked)
                cui_canvas(ui, "history-menu-width", CUI_PX(kContextMenuWidth),
                           CUI_PX(0), nullptr, nullptr, 0);
            int chosen = telim::menu::drawContextMenu(ui, "history-msg-menu", menu);
            if (chosen != 0) {
                action.contextMenuMessageId = mm->id;
                action.menuAction = chosen;
                if (chosen == static_cast<int>(telim::menu::MenuAction::kReply)) {
                    action.replyToId = mm->id;
                    state.replyToId = mm->id;
                } else if (chosen == static_cast<int>(telim::menu::MenuAction::kSelect)) {
                    hl::selectionClick(state.selection, messageOrder, mm->id, false);
                }
            }
        }
    }
}

// ---------------------------------------------------------------- pinned strip
namespace {
struct PinPaint {
    char title[32];
    char text[160];
    bool dark;
    bool hoverPin;
    bool hoverList;
    bool showList;
    int count;   // pins (segments on the accent edge)
    int index;   // shown pin, 0 = newest
    cui_texture pinTex;  // pack "pin" icon (0 = glyph fallback)
};
void paintPinned(cui_ctx *ui, cui_rect r, void *user) {
    PinPaint *p = static_cast<PinPaint *>(user);
    const fluid::FluidPalette &fp = fluid::fluid_palette(p->dark);
    cui_draw_rect(ui, r, CUI_CORNERS(0), rgb(fp.surface));
    cui_draw_rect(ui, cui_rect{r.x, r.y + r.h - 1, r.w, 1}, CUI_CORNERS(0), rgb(fp.line));
    // Accent edge; with several pins it splits into up to four
    // segments, the shown pin's segment solid (newest at the bottom).
    float ex = r.x + 18, ey = r.y + 12, eh = r.h - 24;
    int segs = std::min(std::max(p->count, 1), 4);
    if (segs <= 1) {
        cui_draw_rect(ui, cui_rect{ex, ey, 3, eh}, CUI_CORNERS(1.5f), rgb(fp.accent));
    } else {
        float gap = 2, sh = (eh - gap * (segs - 1)) / segs;
        // Window of four around the shown pin.
        int first = std::clamp(p->index - 1, 0, std::max(0, p->count - segs));
        for (int i = 0; i < segs; i++) {
            int pin = first + i;  // 0 newest
            float sy = ey + eh - (i + 1) * sh - i * gap;
            cui_color c = pin == p->index ? rgb(fp.accent) : cui_alpha(rgb(fp.accent), 0.3f);
            cui_draw_rect(ui, cui_rect{ex, sy, 3, sh}, CUI_CORNERS(1.5f), c);
        }
    }
    cui_draw_text(ui, CUI_FONT_MEDIUM, 13, cui_vec2{r.x + 30, r.y + 10}, rgb(fp.accent),
                  p->title, (int)std::strlen(p->title));
    cui_draw_text(ui, CUI_FONT_BODY, 13, cui_vec2{r.x + 30, r.y + 28}, rgb(fp.secondary),
                  p->text, (int)std::strlen(p->text));
    cui_rect pin{r.x + r.w - 48, r.y + 6, 40, 40};
    if (p->hoverPin)
        cui_draw_rect(ui, pin, CUI_CORNERS(10), rgb(fp.hover));
    if (p->showList) {
        cui_rect lr{r.x + r.w - 92, r.y + 6, 40, 40};
        if (p->hoverList) cui_draw_rect(ui, lr, CUI_CORNERS(10), rgb(fp.hover));
        cui_draw_icon(ui, CUI_ICON_LIST, lr, 18, rgb(fp.muted));
    }
    // The design's pin glyph comes from the icon pack; CUI has no pin
    // icon, so the map pin is only the fallback.
    if (p->pinTex)
        cui_draw_image(ui, p->pinTex,
                       cui_rect{pin.x + 11, pin.y + 11, 18, 18},
                       cui_rect{0, 0, 1, 1}, CUI_CORNERS(0), rgb(fp.muted));
    else
        cui_draw_icon(ui, CUI_ICON_MAP_PIN, pin, 18, rgb(fp.muted));
}
}  // namespace

void drawPinnedStrip(cui_ctx *ui, HistoryState &state, HistoryAction *action) {
    if (state.pinnedMessageId == 0 || state.pinnedText.empty() ||
        state.pinnedBarDismissed)
        return;
    PinPaint p{};
    std::snprintf(p.title, sizeof p.title, "%s", pinnedTitle(state).c_str());
    p.count = std::max(1, (int)state.pinnedIds.size());
    p.index = state.pinnedIds.empty() ? 0 : state.pinnedIndex;
    p.showList = action && state.pinnedIds.size() > 1;
    std::string t = state.pinnedText;
    for (char &ch : t)
        if (ch == '\n') ch = ' ';
    Measure M{ui};
    cui_rect prev = cui_get_rect(ui, cui_make_id(ui, "history-pinned"));
    float maxW = std::max(80.0f, prev.w - 30 - (p.showList ? 108 : 64));
    t = ellipsize(M, t, CUI_FONT_BODY, 13, maxW);
    std::snprintf(p.text, sizeof p.text, "%s", t.c_str());
    p.dark = telim::fluid_assets::dark_theme(ui);
    p.pinTex = telim::fluid_assets::icon_texture(ui, "pin", p.dark);
    cui_vec2 mp = cui_mouse_pos(ui);
    cui_rect pin{prev.x + prev.w - 48, prev.y + 6, 40, 40};
    cui_rect list{prev.x + prev.w - 92, prev.y + 6, 40, 40};
    p.hoverPin = inRect(pin, mp.x, mp.y);
    p.hoverList = p.showList && inRect(list, mp.x, mp.y);
    cui_canvas_result res = cui_canvas(ui, "history-pinned", CUI_FILL, CUI_PX(53),
                                       paintPinned, &p, sizeof p);
    if (res.clicked) {
        if (p.hoverPin) {
            if (action && state.canPin)
                action->unpinBarMessageId = state.pinnedMessageId;
            else
                state.pinnedBarDismissed = true;
        } else if (p.hoverList) {
            action->openPinnedList = true;
        } else {
            hl::requestJump(state.jump, state.pinnedMessageId, cui_time(ui));
            pinnedCycleNext(state);
        }
    }
}

}  // namespace telim::history
