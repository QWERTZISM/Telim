// Telim — stickers, emoji and GIFs: the picker popover and the sticker
// set box (batch 8). See stickers_view.h.

#include "ui/stickers_view.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <chrono>
#include <ctime>

#include "ui/fluid/theme.h"
#include "ui/fluid/widgets.h"
#include "ui/fluid_assets.h"

namespace telim::stickers {

namespace {

enum OpKind {
    kInstalled = 1, kRecent, kFavourites, kTrending, kSet, kSearchStickers, kSearchSets,
    kChangeSet, kFavourite, kSavedGifs, kSaveGif, kResolveBot, kGifQuery, kSearchEmoji,
    kCustomEmoji, kDownload, kSetByName, kAddRecent,
};

constexpr const char *kPopoverId = "sticker-picker";
constexpr float kPopoverWidth = 384;
constexpr float kPad = 12;
constexpr float kInner = kPopoverWidth - 2 * kPad;  // 360
constexpr int kEmojiCols = 9;
constexpr float kEmojiCell = 38;   // 9 * 38 + 8 * 2 = 358
constexpr int kStickerCols = 5;
constexpr float kStickerCell = 66; // 5 * 66 + 4 * 7.5 = 360
constexpr float kGridGap = 2;
constexpr float kBodyHeight = 300;
constexpr double kSearchDebounce = 0.4;

uint32_t mockColor(int32_t fileId) {
    static const uint32_t c[] = {0x2163E8, 0xF5A623, 0x16865C, 0xC52E48, 0x8E5CF7, 0x13A6C9};
    return c[(unsigned)fileId % 6];
}

int64_t send(View &v, ApiWrap &api, const Json &req, View::Op op) {
    int64_t extra = api.client().send(req);
    if (extra) v.ops[extra] = std::move(op);
    return extra;
}
View::Op op(int kind) {
    View::Op o;
    o.kind = kind;
    return o;
}

std::string pathFor(View &v, int32_t fileId, const std::string &known) {
    if (!known.empty()) return known;
    auto it = v.paths.find(fileId);
    return it == v.paths.end() ? std::string() : it->second;
}
void wantFile(View &v, ApiWrap &api, int32_t fileId, bool mock) {
    if (mock || fileId == 0 || v.downloads.count(fileId) || v.paths.count(fileId)) return;
    v.downloads.insert(fileId);
    View::Op o = op(kDownload);
    o.fileId = fileId;
    send(v, api, downloadRequest(fileId, 8), o);
}

// ---- cell painting
struct CellPaint {
    cui_texture tex;
    const char *emoji;  // frame memory
    const char *badge;  // frame memory or null ("GIF", "TGS")
    const char *label;  // frame memory or null (GIF tile title)
    bool hover, focus, dark, selected, tile;
    float emojiScale;
};
void paintCell(cui_ctx *ui, cui_rect r, void *user) {
    const CellPaint *p = (const CellPaint *)user;
    const ::fluid::FluidPalette &pal = ::fluid::fluid_palette(p->dark);
    cui_corners rad = CUI_CORNERS(10);
    if (p->tile) cui_draw_rect(ui, r, rad, ::fluid::fluid_rgb(pal.field));
    if (p->selected) cui_draw_rect(ui, r, rad, ::fluid::fluid_rgb(pal.selected));
    else if (p->hover) cui_draw_rect(ui, r, rad, ::fluid::fluid_rgb(pal.hover));
    float inset = p->tile ? 0 : 4;
    cui_rect in = {r.x + inset, r.y + inset, r.w - 2 * inset, r.h - 2 * inset};
    if (p->tex) {
        float s = std::min(in.w, in.h);
        cui_rect sq = p->tile ? in : cui_rect{in.x + (in.w - s) / 2, in.y + (in.h - s) / 2, s, s};
        cui_draw_image(ui, p->tex, sq, cui_rect{0, 0, 1, 1}, p->tile ? rad : CUI_CORNERS(0),
                       CUI_RGBA(0xFFFFFFFF));
    } else if (p->emoji && p->emoji[0]) {
        float s = std::min(in.w, in.h) * p->emojiScale;
        cui_rect er = {r.x + (r.w - s) / 2, r.y + (r.h - s) / 2 - (p->label ? 8 : 0), s, s};
        int n = (int)std::strlen(p->emoji);
        if (cui_emoji_supported(ui, p->emoji, n)) {
            cui_draw_emoji(ui, p->emoji, n, er);
        } else {
            // No colour-emoji font on this system: a neutral placeholder.
            cui_draw_circle(ui, cui_vec2{er.x + er.w / 2, er.y + er.h / 2}, er.w * 0.42f,
                            ::fluid::fluid_rgb(p->dark ? pal.hover : pal.line));
        }
    }
    if (p->label && p->label[0]) {
        cui_draw_text(ui, CUI_FONT_BODY, 12, cui_vec2{r.x + 8, r.y + r.h - 20},
                      ::fluid::fluid_rgb(pal.secondary), p->label, (int)std::strlen(p->label));
    }
    if (p->badge && p->badge[0]) {
        cui_text_metrics m = cui_measure_text(ui, CUI_FONT_MEDIUM, 10, p->badge, -1);
        cui_rect b = {r.x + r.w - m.width - 14, r.y + 6, m.width + 8, 16};
        cui_draw_rect(ui, b, CUI_CORNERS(8), CUI_RGBA(0x00000073));
        cui_draw_text(ui, CUI_FONT_MEDIUM, 10, cui_vec2{b.x + 4, b.y + 2},
                      CUI_RGBA(0xFFFFFFFF), p->badge, (int)std::strlen(p->badge));
    }
    if (p->focus) {
        cui_draw_rect_border(ui, r, rad, CUI_RGBA(0x00000000), ::fluid::fluid_rgb(pal.focus), 2);
    }
}

// The canvas has to be submitted with its paint data in the same call;
// this wrapper measures hover from the previous frame's rect.
cui_canvas_result drawCell(cui_ctx *ui, View &v, const std::string &id, float w, float h,
                           CellPaint p, int index) {
    p.focus = index >= 0 && index == v.focus;
    p.dark = v.dark;
    cui_vec2 m = cui_mouse_pos(ui);
    auto &lastRects = v.cellRects;
    if (lastRects.size() > 4000) lastRects.clear();
    auto it = lastRects.find(id);
    if (it != lastRects.end()) {
        const cui_rect &lr = it->second;
        p.hover = m.x >= lr.x && m.y >= lr.y && m.x < lr.x + lr.w && m.y < lr.y + lr.h;
    }
    cui_canvas_result r = cui_canvas(ui, id.c_str(), CUI_PX(w), CUI_PX(h), paintCell, &p, sizeof p);
    lastRects[id] = r.rect;
    return r;
}

void sectionHeader(cui_ctx *ui, View &v, const std::string &title, const std::string &right,
                   bool *rightClicked) {
    const ::fluid::FluidPalette &pal = ::fluid::fluid_palette(v.dark);
    cui_box row{};
    row.dir = CUI_ROW;
    row.width = CUI_FILL;
    row.height = CUI_PX(28);
    row.align = CUI_ALIGN_CENTER;
    row.pad_x = 2;
    cui_row_begin(ui, &row);
    cui_text_opts to{};
    to.font = CUI_FONT_MEDIUM;
    to.size = 13;
    to.color = ::fluid::fluid_rgb(pal.secondary);
    to.nowrap = true;
    cui_text_ex(ui, title.c_str(), &to);
    cui_spacer(ui);
    if (!right.empty() && rightClicked) {
        cui_button_opts bo{};
        bo.variant = CUI_BUTTON_GHOST;
        bo.size = CUI_SIZE_SM;
        *rightClicked = cui_button_ex(ui, right.c_str(), &bo);
    }
    cui_box_end(ui);
}

void emptyLabel(cui_ctx *ui, const char *text) {
    cui_box b{};
    b.width = CUI_FILL;
    b.height = CUI_PX(120);
    b.align = CUI_ALIGN_CENTER;
    b.justify = CUI_JUSTIFY_CENTER;
    cui_column_begin(ui, &b);
    cui_muted(ui, text);
    cui_box_end(ui);
}

void pick(View &v, Choice c, bool close, cui_ctx *ui) {
    v.choices.push_back(std::move(c));
    if (close) cui_popover_close(ui, kPopoverId);
}

// Keyboard: arrows move the focus ring over the grid, Enter picks.
// Returns true when Enter was pressed on a focused cell.
bool gridKeys(cui_ctx *ui, View &v, int cols) {
    if (v.gridCount <= 0) return false;
    int dx = 0, dy = 0;
    if (cui_key_pressed(ui, CUI_KEY_RIGHT)) dx = 1;
    if (cui_key_pressed(ui, CUI_KEY_LEFT)) dx = -1;
    if (cui_key_pressed(ui, CUI_KEY_DOWN)) dy = 1;
    if (cui_key_pressed(ui, CUI_KEY_UP)) dy = -1;
    if (dx || dy) v.focus = moveFocus(v.focus, v.gridCount, cols, dx, dy);
    return v.focus >= 0 && cui_key_pressed(ui, CUI_KEY_ENTER);
}

// ---- the three tabs ------------------------------------------------------
void drawEmojiTab(cui_ctx *ui, View &v, ApiWrap &api, bool mock) {
    const auto &cats = emojiCategories();
    std::string query = v.search;
    // Category strip + skin tone.
    {
        cui_box row{};
        row.dir = CUI_ROW;
        row.width = CUI_FILL;
        row.gap = 2;
        row.align = CUI_ALIGN_CENTER;
        cui_row_begin(ui, &row);
        for (int i = 0; i < (int)cats.size(); i++) {
            CellPaint p{};
            p.emoji = cats[i].icon;
            p.selected = query.empty() && v.emojiCategory == i;
            p.emojiScale = 0.84f;
            cui_canvas_result r = drawCell(ui, v, "ecat" + std::to_string(i), 34, 32, p, -1);
            if (r.clicked) {
                v.emojiCategory = i;
                v.search[0] = 0;
                v.focus = -1;
                cui_scroll_to(ui, "picker-body", 0);
            }
        }
        cui_spacer(ui);
        CellPaint tp{};
        tp.emoji = skinToneSwatch(v.skinTone);
        tp.emojiScale = 0.84f;
        cui_canvas_result tr = drawCell(ui, v, "etone", 34, 32, tp, -1);
        if (tr.clicked) cui_popover_toggle(ui, "skin-tone");
        cui_popover_opts po{};
        po.placement = CUI_PLACE_BOTTOM_END;
        po.pad = 6;
        if (cui_popover_begin(ui, "skin-tone", &po)) {
            cui_box tr2{};
            tr2.dir = CUI_ROW;
            tr2.gap = 2;
            cui_row_begin(ui, &tr2);
            for (int t = 0; t <= 5; t++) {
                CellPaint sp{};
                sp.emoji = skinToneSwatch(t);
                sp.selected = v.skinTone == t;
                sp.emojiScale = 0.84f;
                if (drawCell(ui, v, "tone" + std::to_string(t), 34, 34, sp, -1).clicked) {
                    v.skinTone = t;
                    cui_popover_close(ui, "skin-tone");
                }
            }
            cui_box_end(ui);
            cui_popover_end(ui);
        }
        cui_box_end(ui);
    }
    cui_gap(ui, 4);

    // Live keyword search (debounced in drawPopover; answers in serverEmoji).
    (void)api;
    (void)mock;
    struct Group {
        std::string title;
        std::vector<std::string> emoji;
    };
    std::vector<Group> groups;
    if (!query.empty()) {
        Group g;
        g.title = "Search results";
        g.emoji = searchEmoji(query, v.serverEmojiQuery == query ? v.serverEmoji
                                                                 : std::vector<std::string>{});
        groups.push_back(g);
    } else {
        if (!v.recentEmoji.list.empty() && v.emojiCategory == 0)
            groups.push_back({"Recently used", v.recentEmoji.list});
        const EmojiCategory &c = cats[std::max(0, std::min((int)cats.size() - 1, v.emojiCategory))];
        groups.push_back({c.name, c.emoji});
    }

    cui_scroll_opts sc{};
    sc.id = "picker-body";
    sc.width = CUI_FILL;
    sc.height = CUI_PX(kBodyHeight);
    cui_scroll_begin(ui, &sc);
    int index = 0;
    bool enter = gridKeys(ui, v, kEmojiCols);
    int total = 0;
    for (const Group &g : groups) total += (int)g.emoji.size();
    if (total == 0) emptyLabel(ui, "No emoji found");
    for (const Group &g : groups) {
        if (g.emoji.empty()) continue;
        sectionHeader(ui, v, g.title, "", nullptr);
        for (size_t i = 0; i < g.emoji.size(); i += kEmojiCols) {
            cui_box row{};
            row.dir = CUI_ROW;
            row.gap = kGridGap;
            cui_row_begin(ui, &row);
            for (size_t j = i; j < std::min(g.emoji.size(), i + kEmojiCols); j++, index++) {
                std::string e = withSkinTone(g.emoji[j], v.skinTone);
                CellPaint p{};
                p.emoji = cui_frame_strdup(ui, e.c_str());
                p.emojiScale = 0.72f;
                cui_canvas_result r =
                    drawCell(ui, v, "em" + std::to_string(index), kEmojiCell, kEmojiCell, p, index);
                if (r.clicked || (enter && index == v.focus)) {
                    Choice c;
                    c.kind = Choice::Kind::Emoji;
                    c.emoji = e;
                    v.recentEmoji.note(e);
                    pick(v, c, false, ui);
                }
            }
            cui_box_end(ui);
        }
    }
    v.gridCount = index;
    v.gridCols = kEmojiCols;
    cui_scroll_end(ui);
}

bool stickerCell(cui_ctx *ui, View &v, ApiWrap &api, const Sticker &s, const std::string &id,
                 int index, bool enter, bool mock, float size, int64_t *openSet) {
    CellPaint p{};
    p.tex = stickerTexture(ui, v, s, 96, mock, true);
    std::string em = mockEmojiFor(s);
    p.emoji = cui_frame_strdup(ui, em.c_str());
    p.emojiScale = 0.7f;
    cui_canvas_result r = drawCell(ui, v, id, size, size, p, index);
    bool chosen = r.clicked || (enter && index == v.focus);
    std::string cm = "cm-" + id;
    if (cui_context_menu_begin(ui, cm.c_str())) {
        cui_menu_item_opts mo{};
        mo.icon = CUI_ICON_STAR;
        bool fav = isFavourite(v.store, s.fileId);
        if (cui_menu_item_ex(ui, fav ? "Remove from Favourites" : "Add to Favourites", &mo)) {
            View::Op o = op(kFavourite);
            o.fileId = s.fileId;
            o.flag = !fav;
            toggleFavourite(v.store, s.fileId, !fav);  // optimistic; reverted on error
            if (!mock) send(v, api, favouriteRequest(s.fileId, !fav), o);
            v.toast = fav ? "Removed from Favourites" : "Added to Favourites";
        }
        cui_menu_item_opts so{};
        so.icon = CUI_ICON_GRID_3X3;
        if (s.setId && cui_menu_item_ex(ui, "View sticker set", &so) && openSet) *openSet = s.setId;
        cui_context_menu_end(ui);
    }
    return chosen;
}

void stickerRows(cui_ctx *ui, View &v, ApiWrap &api, const std::vector<const Sticker *> &list,
                 const std::string &prefix, int &index, bool enter, bool mock, int64_t *openSet,
                 bool closeOnPick, int cols, float size) {
    for (size_t i = 0; i < list.size(); i += cols) {
        cui_box row{};
        row.dir = CUI_ROW;
        row.gap = (kInner - cols * size) / (cols - 1);
        if (row.gap < 2) row.gap = 2;
        cui_row_begin(ui, &row);
        for (size_t j = i; j < std::min(list.size(), i + cols); j++, index++) {
            const Sticker &s = *list[j];
            if (stickerCell(ui, v, api, s, prefix + std::to_string(j), index, enter, mock, size,
                            openSet)) {
                Choice c;
                c.kind = Choice::Kind::Sticker;
                c.sticker = s;
                pick(v, c, closeOnPick, ui);
            }
        }
        cui_box_end(ui);
    }
}

void changeSet(View &v, ApiWrap &api, int64_t setId, SetAction a, bool mock) {
    bool installed = a == SetAction::Add || a == SetAction::Unarchive || a == SetAction::Archive;
    bool archived = a == SetAction::Archive;
    if (a == SetAction::Remove) installed = false;
    if (a == SetAction::Archive) installed = true;
    const char *done = a == SetAction::Add ? "Stickers added"
                       : a == SetAction::Remove ? "Stickers removed"
                       : a == SetAction::Archive ? "Stickers archived"
                                                 : "Stickers unarchived";
    if (mock) {
        applyChange(v.store, setId, installed && !archived, archived);
        v.store.sets[setId].installed = installed && !archived;
        v.toast = done;
        return;
    }
    View::Op o = op(kChangeSet);
    o.id = setId;
    o.flag = installed;
    o.ids = {archived ? 1 : 0};
    o.text = done;
    v.boxBusy = true;
    send(v, api, changeSetRequest(setId, installed, archived), o);
}

void drawStickersTab(cui_ctx *ui, View &v, ApiWrap &api, bool mock) {
    std::string query = v.search;
    std::vector<StickerSection> sections = stickerSections(v.store, query);
    // Section strip: jump to a section.
    float y = 0;
    std::vector<float> offsets;
    for (const StickerSection &s : sections) {
        offsets.push_back(y);
        int rows = ((int)s.stickers.size() + kStickerCols - 1) / kStickerCols;
        y += 28 + kGridGap + rows * (kStickerCell + kGridGap);
    }
    float trendingY = y;
    if (query.empty()) {
        // One row of section buttons (clipped; Telegram scrolls it, CUI's
        // horizontal scroll drops the emoji glyphs, so this clips).
        cui_box row{};
        row.dir = CUI_ROW;
        row.gap = 2;
        row.width = CUI_FILL;
        row.height = CUI_PX(36);
        row.clip = true;
        row.align = CUI_ALIGN_CENTER;
        cui_row_begin(ui, &row);
        for (size_t i = 0; i < sections.size(); i++) {
            const StickerSection &s = sections[i];
            CellPaint p{};
            p.emojiScale = 0.84f;
            if (s.kind == Section::Recent) p.emoji = "🕒";
            else if (s.kind == Section::Favourites) p.emoji = "⭐";
            else if (!s.stickers.empty()) {
                p.tex = stickerTexture(ui, v, *s.stickers[0], 96, mock, false);
                std::string em = mockEmojiFor(*s.stickers[0]);
                p.emoji = cui_frame_strdup(ui, em.c_str());
            }
            if (drawCell(ui, v, "strip" + std::to_string(i), 34, 34, p, -1).clicked)
                cui_scroll_to(ui, "picker-body", offsets[i]);
        }
        CellPaint tp{};
        tp.emoji = "🔥";
        tp.emojiScale = 0.84f;
        if (drawCell(ui, v, "strip-trending", 34, 34, tp, -1).clicked)
            cui_scroll_to(ui, "picker-body", trendingY);
        cui_box_end(ui);
    }

    cui_scroll_opts sc{};
    sc.id = "picker-body";
    sc.width = CUI_FILL;
    sc.height = CUI_PX(kBodyHeight - (query.empty() ? 36 : 0));
    sc.gap = kGridGap;
    cui_scroll_begin(ui, &sc);
    bool enter = gridKeys(ui, v, kStickerCols);
    int index = 0;
    int64_t openSet = 0;
    if (sections.empty()) {
        if (!query.empty())
            emptyLabel(ui, v.store.searchLoading ? "Searching stickers…" : "No stickers found");
        else if (!mock && !v.store.trendingLoaded && v.store.installed.empty())
            emptyLabel(ui, "Loading stickers…");
    }
    for (size_t si = 0; si < sections.size(); si++) {
        const StickerSection &s = sections[si];
        bool view = false;
        std::string right;
        if (s.kind == Section::Set) right = "View";
        sectionHeader(ui, v, s.title, right, &view);
        if (view) openSet = s.setId;
        stickerRows(ui, v, api, s.stickers, "s" + std::to_string(si) + "-", index, enter, mock,
                    &openSet, true, kStickerCols, kStickerCell);
    }
    v.gridCount = index;
    v.gridCols = kStickerCols;
    // Trending sets (no search): title, count, Add, a row of covers.
    if (query.empty() && !v.store.trending.empty()) {
        sectionHeader(ui, v, "Trending stickers", "", nullptr);
        for (int64_t id : v.store.trending) {
            auto it = v.store.sets.find(id);
            if (it == v.store.sets.end()) continue;
            const Set &set = it->second;
            cui_box row{};
            row.dir = CUI_ROW;
            row.width = CUI_FILL;
            row.align = CUI_ALIGN_CENTER;
            row.pad_x = 2;
            cui_row_begin(ui, &row);
            cui_box col{};
            col.gap = 0;
            cui_column_begin(ui, &col);
            cui_text_opts to{};
            to.font = CUI_FONT_MEDIUM;
            to.size = 14;
            to.nowrap = true;
            cui_text_ex(ui, set.title.c_str(), &to);
            cui_text_opts mo{};
            mo.size = 12;
            mo.color = ::fluid::fluid_rgb(::fluid::fluid_palette(v.dark).muted);
            std::string sub = countLabel(set.count());
            if (set.archived) sub += " · archived";
            cui_text_ex(ui, sub.c_str(), &mo);
            cui_box_end(ui);
            cui_spacer(ui);
            cui_push_id(ui, std::to_string(id).c_str());
            cui_button_opts bo{};
            bo.size = CUI_SIZE_SM;
            if (set.installed && !set.archived) {
                bo.variant = CUI_BUTTON_SECONDARY;
                bo.disabled = true;
                cui_button_ex(ui, "Added", &bo);
            } else {
                bo.variant = CUI_BUTTON_PRIMARY;
                if (cui_button_ex(ui, "Add", &bo))
                    changeSet(v, api, id, set.archived ? SetAction::Unarchive : SetAction::Add, mock);
            }
            cui_pop_id(ui);
            cui_box_end(ui);
            std::vector<const Sticker *> covers;
            const std::vector<Sticker> &src = set.covers.empty() ? set.stickers : set.covers;
            for (size_t k = 0; k < src.size() && k < (size_t)kStickerCols; k++) covers.push_back(&src[k]);
            cui_box crow{};
            crow.dir = CUI_ROW;
            crow.gap = (kInner - kStickerCols * kStickerCell) / (kStickerCols - 1);
            cui_row_begin(ui, &crow);
            for (size_t k = 0; k < covers.size(); k++) {
                CellPaint p{};
                p.tex = stickerTexture(ui, v, *covers[k], 96, mock, false);
                std::string em = mockEmojiFor(*covers[k]);
                p.emoji = cui_frame_strdup(ui, em.c_str());
                p.emojiScale = 0.7f;
                if (drawCell(ui, v, "tr" + std::to_string(id) + "-" + std::to_string(k),
                             kStickerCell, kStickerCell, p, -1).clicked)
                    openSet = id;
            }
            cui_box_end(ui);
        }
    }
    cui_scroll_end(ui);
    if (openSet) openSetBox(v, openSet, api, mock);
}

cui_texture thumbTexture(cui_ctx *ui, View &v, ApiWrap &api, int32_t fileId,
                         const std::string &known, bool mock) {
    if (!ui || fileId == 0 || mock) return 0;
    Drawable &d = v.drawables[fileId];
    d.lastUsed = v.tick;
    if (d.tex || d.failed) return d.tex;
    std::string path = pathFor(v, fileId, known);
    if (path.empty()) {
        wantFile(v, api, fileId, mock);
        return 0;
    }
    media::Image img;
    if (!media::decodeImageFile(path, img) || !img.valid()) {
        d.failed = true;
        return 0;
    }
    d.tex = cui_image_create(ui, img.w, img.h, img.rgba.data());
    d.size = img.w;
    return d.tex;
}

void gifTiles(cui_ctx *ui, View &v, ApiWrap &api, const std::vector<GifResult> *results,
              const std::vector<Animation> *saved, const std::string &prefix, int &index,
              bool enter, bool mock) {
    size_t n = results ? results->size() : saved->size();
    const float w = (kInner - 6) / 2, h = 120;
    for (size_t i = 0; i < n; i += 2) {
        cui_box row{};
        row.dir = CUI_ROW;
        row.gap = 6;
        cui_row_begin(ui, &row);
        for (size_t j = i; j < std::min(n, i + 2); j++, index++) {
            const Animation &a = results ? (*results)[j].animation : (*saved)[j];
            std::string title = results ? (*results)[j].title : a.fileName;
            CellPaint p{};
            p.tile = true;
            p.tex = thumbTexture(ui, v, api, a.thumbFileId, a.thumbPath, mock);
            p.badge = "GIF";
            if (!p.tex) {
                p.emoji = "🎞";
                p.emojiScale = 0.32f;
                p.label = cui_frame_strdup(ui, title.c_str());
            }
            std::string id = prefix + std::to_string(j);
            cui_canvas_result r = drawCell(ui, v, id, w, h, p, index);
            if (r.clicked || (enter && index == v.focus)) {
                Choice c;
                c.animation = a;
                if (results) {
                    c.kind = Choice::Kind::InlineGif;
                    c.resultId = (*results)[j].id;
                    c.queryId = v.gif.queryId;
                } else {
                    c.kind = Choice::Kind::SavedGif;
                }
                pick(v, c, true, ui);
            }
            std::string cm = "cm-" + id;
            if (cui_context_menu_begin(ui, cm.c_str())) {
                bool isSaved = isSavedGif(v.savedGifs, a.fileId);
                cui_menu_item_opts mo{};
                mo.icon = isSaved ? CUI_ICON_TRASH_2 : CUI_ICON_BOOKMARK;
                mo.danger = isSaved;
                if (cui_menu_item_ex(ui, isSaved ? "Remove from saved GIFs" : "Save GIF", &mo)) {
                    View::Op o = op(kSaveGif);
                    o.fileId = a.fileId;
                    o.flag = !isSaved;
                    if (isSaved) {
                        v.savedGifs.erase(std::remove_if(v.savedGifs.begin(), v.savedGifs.end(),
                                                         [&](const Animation &x) {
                                                             return x.fileId == a.fileId;
                                                         }),
                                          v.savedGifs.end());
                    } else {
                        v.savedGifs.insert(v.savedGifs.begin(), a);
                    }
                    if (!mock) send(v, api, savedAnimationRequest(a.fileId, !isSaved), o);
                    v.toast = isSaved ? "GIF removed" : "GIF saved";
                }
                cui_context_menu_end(ui);
            }
        }
        cui_box_end(ui);
    }
}

void drawGifsTab(cui_ctx *ui, View &v, ApiWrap &api, bool mock) {
    std::string query = v.search;
    cui_scroll_opts sc{};
    sc.id = "picker-body";
    sc.width = CUI_FILL;
    sc.height = CUI_PX(kBodyHeight);
    sc.gap = 6;
    cui_scroll_begin(ui, &sc);
    bool enter = gridKeys(ui, v, 2);
    int index = 0;
    if (query.empty() && !v.savedGifs.empty()) {
        sectionHeader(ui, v, "Saved GIFs", "", nullptr);
        gifTiles(ui, v, api, nullptr, &v.savedGifs, "sg", index, enter, mock);
    }
    bool resultsForQuery = v.gif.query == query;
    if (resultsForQuery && !v.gif.results.empty()) {
        std::string title = query.empty() ? "Trending GIFs" : "Results";
        if (mock) title += " (offline sample)";
        sectionHeader(ui, v, title, "", nullptr);
        gifTiles(ui, v, api, &v.gif.results, nullptr, "gr", index, enter, mock);
        if (!mock && !v.gif.nextOffset.empty() && !v.gif.loading) {
            cui_button_opts bo{};
            bo.variant = CUI_BUTTON_GHOST;
            if (cui_button_ex(ui, "Load more", &bo) && v.gif.botUserId) {
                View::Op o = op(kGifQuery);
                o.text = query;
                o.flag = true;
                v.gif.loading = true;
                send(v, api, gifQueryRequest(v.gif.botUserId, 0, query, v.gif.nextOffset), o);
            }
        }
    } else if (!v.gif.error.empty()) {
        emptyLabel(ui, v.gif.error.c_str());
    } else if (v.gif.loading || v.gif.botResolving) {
        emptyLabel(ui, "Searching GIFs…");
    } else if (!query.empty() && resultsForQuery) {
        emptyLabel(ui, "No GIFs found");
    } else if (index == 0) {
        emptyLabel(ui, query.empty() ? "Search GIFs" : "Searching GIFs…");
    }
    v.gridCount = index;
    v.gridCols = 2;
    cui_scroll_end(ui);
}

void issueSearch(View &v, ApiWrap &api, bool mock, int64_t chatId) {
    std::string q = v.search;
    std::string key = std::to_string((int)v.tab) + ":" + q;
    if (key == v.searchSent) return;
    if (v.clock - v.searchChangedAt < kSearchDebounce && !q.empty()) return;
    if (v.tab == Tab::Gifs && !mock && v.gif.botUserId == 0) return;  // after the bot resolves
    v.searchSent = key;
    if (v.tab == Tab::Emoji) {
        if (q.empty() || mock) return;
        View::Op o = op(kSearchEmoji);
        o.text = q;
        send(v, api, searchEmojisRequest(q), o);
    } else if (v.tab == Tab::Stickers) {
        if (q.empty()) {
            v.store.searchStickers.clear();
            v.store.searchSets.clear();
            v.store.searchQuery.clear();
            return;
        }
        if (mock) {
            // Offline: stickers whose emoji is the query, sets by title.
            v.store.searchQuery = q;
            v.store.searchStickers.clear();
            v.store.searchSets.clear();
            for (const auto &kv : v.store.sets)
                for (const Sticker &s : kv.second.stickers)
                    if (s.emoji == q) v.store.searchStickers.push_back(s.fileId);
            for (const auto &kv : v.store.sets) {
                std::string t = kv.second.title;
                std::string a = t, b = q;
                for (char &c : a) c = (char)std::tolower((unsigned char)c);
                for (char &c : b) c = (char)std::tolower((unsigned char)c);
                if (a.find(b) != std::string::npos) v.store.searchSets.push_back(kv.first);
            }
            return;
        }
        v.store.searchLoading = true;
        View::Op o = op(kSearchStickers);
        o.text = q;
        send(v, api, searchStickersRequest(q, 50), o);
        View::Op o2 = op(kSearchSets);
        o2.text = q;
        send(v, api, searchSetsRequest(q), o2);
    } else {
        if (mock) {
            v.gif.query = q;
            v.gif.results = mockGifResults(q);
            v.gif.queryId = 1;
            return;
        }
        View::Op o = op(kGifQuery);
        o.text = q;
        v.gif.loading = true;
        send(v, api, gifQueryRequest(v.gif.botUserId, chatId, q, ""), o);
    }
}

void evictDrawables(cui_ctx *ui, View &v) {
    while (v.drawables.size() > kDrawableCap) {
        auto oldest = v.drawables.begin();
        for (auto it = v.drawables.begin(); it != v.drawables.end(); ++it)
            if (it->second.lastUsed < oldest->second.lastUsed) oldest = it;
        if (oldest->second.lastUsed == v.tick) break;  // all in use this frame
        if (ui && oldest->second.tex) cui_image_destroy(ui, oldest->second.tex);
        v.frames.dropFile(oldest->first);
        v.drawables.erase(oldest);
    }
}

}  // namespace

// ---------------------------------------------------------------- public
cui_texture stickerTexture(cui_ctx *ui, View &v, const Sticker &s, int size, bool mock,
                           bool animate) {
    if (!ui || s.fileId == 0) return 0;
    Drawable &d = v.drawables[s.fileId];
    d.lastUsed = v.tick;
    if (d.failed) return 0;
    if (!d.tex) {
        media::Image first;
        if (mock) {
            if (s.format != Format::Tgs || !media::lottieAvailable()) {
                d.failed = true;  // no file offline: the emoji fallback
                return 0;
            }
            d.lottie = std::make_unique<media::LottieAnimation>();
            if (!d.lottie->loadJson(mockLottieJson(mockColor(s.fileId)),
                                    "telim-mock-" + std::to_string(s.fileId)) ||
                !d.lottie->render(0, size, first)) {
                d.lottie.reset();
                d.failed = true;
                return 0;
            }
            d.animated = true;
            d.frames = d.lottie->frameCount();
            d.fps = d.lottie->frameRate();
        } else {
            std::string path = pathFor(v, s.fileId, s.localPath);
            if (path.empty()) return 0;  // the caller asked for the download
            if (s.format == Format::Tgs) {
                d.lottie = std::make_unique<media::LottieAnimation>();
                if (!d.lottie->loadFile(path) || !d.lottie->render(0, size, first)) {
                    d.lottie.reset();
                    d.failed = true;  // includes builds without rlottie
                    return 0;
                }
                d.animated = true;
                d.frames = d.lottie->frameCount();
                d.fps = d.lottie->frameRate();
            } else if (s.format == Format::Webm) {
                std::vector<media::Image> frames;
                double fps = 0;
                if (!media::decodeVideoSticker(path, size, 180, frames, fps)) {
                    d.failed = true;
                    return 0;
                }
                first = frames[0];
                d.animated = frames.size() > 1;
                d.frames = (int)frames.size();
                d.fps = fps;
                d.videoPath = path;
                for (int i = 0; i < (int)frames.size(); i++)
                    v.frames.put(FrameKey{s.fileId, i, size}, std::move(frames[i].rgba));
            } else {
                if (!media::decodeStillSticker(path, size, first)) {
                    d.failed = true;
                    return 0;
                }
            }
        }
        d.tex = cui_image_create(ui, first.w, first.h, first.rgba.data());
        d.size = size;
        d.shownFrame = 0;
        evictDrawables(ui, v);
        return v.drawables.count(s.fileId) ? v.drawables[s.fileId].tex : 0;
    }
    if (d.animated && animate && d.frames > 1) {
        v.anyAnimated = true;
        int f = frameAt(v.clock, d.fps, d.frames);
        if (f != d.shownFrame) {
            FrameKey key{s.fileId, f, d.size};
            const std::vector<uint8_t> *px = v.frames.get(key);
            if (!px) {
                if (d.lottie) {
                    media::Image img;
                    if (d.lottie->render(f, d.size, img)) {
                        v.frames.put(key, std::move(img.rgba));
                        px = v.frames.get(key);
                    }
                } else if (!d.videoPath.empty()) {
                    std::vector<media::Image> frames;
                    double fps = 0;
                    if (media::decodeVideoSticker(d.videoPath, d.size, 180, frames, fps))
                        for (int i = 0; i < (int)frames.size(); i++)
                            v.frames.put(FrameKey{s.fileId, i, d.size}, std::move(frames[i].rgba));
                    px = v.frames.get(key);
                }
            }
            if (px && px->size() == (size_t)d.size * d.size * 4) {
                cui_image_update(ui, d.tex, 0, 0, d.size, d.size, px->data(), d.size * 4);
                d.shownFrame = f;
            }
        }
    }
    return d.tex;
}

void ensureLoaded(View &v, data::Session &session, ApiWrap &api, bool mock) {
    if (mock) {
        if (!v.mockSeeded) {
            v.mockSeeded = true;
            v.store = mockStore();
            v.savedGifs = mockSavedGifs();
            v.recentEmoji.note("👍");
            v.recentEmoji.note("😂");
            v.recentEmoji.note("❤");
            v.recentEmoji.note("🔥");
            v.recentEmoji.note("😊");
            // The mock chat's custom emoji: a sticker of the animated set.
            Json st = Json::makeObj();
            st.set("@type", Json::makeStr("sticker"));
            st.set("id", Json::makeInt(900205));
            st.set("set_id", Json::makeInt(7002));
            st.set("emoji", Json::makeStr("🎈"));
            Json fmt = Json::makeObj();
            fmt.set("@type", Json::makeStr("stickerFormatTgs"));
            st.set("format", fmt);
            Json ft = Json::makeObj();
            ft.set("@type", Json::makeStr("stickerFullTypeCustomEmoji"));
            ft.set("custom_emoji_id", Json::makeInt(kMockCustomEmojiId));
            st.set("full_type", ft);
            Json list = Json::makeObj();
            Json arr = Json::makeArr();
            arr.push(st);
            list.set("stickers", arr);
            v.customEmoji.apply({kMockCustomEmojiId}, list);
        }
        return;
    }
    if (!v.storeRequested) {
        v.storeRequested = true;
        send(v, api, installedSetsRequest(), op(kInstalled));
        send(v, api, recentRequest(), op(kRecent));
        send(v, api, favouritesRequest(), op(kFavourites));
    }
    if (v.store.needRecent) {
        v.store.needRecent = false;
        send(v, api, recentRequest(), op(kRecent));
    }
    if (v.store.needFavourites) {
        v.store.needFavourites = false;
        send(v, api, favouritesRequest(), op(kFavourites));
    }
    if (v.store.needInstalled) {
        v.store.needInstalled = false;
        send(v, api, installedSetsRequest(), op(kInstalled));
    }
    // Full sets for the installed list (covers only until then), capped.
    int asked = 0;
    for (int64_t id : v.store.installed) {
        auto it = v.store.sets.find(id);
        if (it != v.store.sets.end() && it->second.full) continue;
        if (v.setRequested.count(id)) continue;
        if (asked++ >= 8) break;  // a few per frame
        v.setRequested.insert(id);
        View::Op o = op(kSet);
        o.id = id;
        send(v, api, setRequest(id), o);
    }
    if (v.tab == Tab::Stickers && !v.trendingRequested) {
        v.trendingRequested = true;
        send(v, api, trendingRequest(0, 20), op(kTrending));
    }
    if (v.tab == Tab::Gifs) {
        if (!v.savedRequested) {
            v.savedRequested = true;
            send(v, api, savedAnimationsRequest(), op(kSavedGifs));
        }
        if (v.gif.botUserId == 0 && !v.gif.botResolving && v.gif.error.empty()) {
            std::string name = session.optionString("animation_search_bot_username", "");
            if (!name.empty()) v.gif.botUsername = name;
            v.gif.botResolving = true;
            send(v, api, resolveBotRequest(v.gif.botUsername), op(kResolveBot));
        }
    }
}

bool applyFrame(View &v, const Json &frame) {
    const std::string type = frame.tdType();
    // ---- observed updates (never consumed)
    if (applyUpdate(v.store, frame)) return false;
    if (type == "updateSavedAnimations") {
        std::vector<int32_t> ids;
        if (const Json *a = frame.find("animation_ids"); a && a->isArray())
            for (const Json &x : a->arr) ids.push_back((int32_t)x.asInt());
        std::vector<Animation> kept;
        bool missing = false;
        for (int32_t id : ids) {
            auto it = std::find_if(v.savedGifs.begin(), v.savedGifs.end(),
                                   [&](const Animation &a) { return a.fileId == id; });
            if (it == v.savedGifs.end()) missing = true;
            else kept.push_back(*it);
        }
        v.savedGifs = kept;
        if (missing) v.savedRequested = false;  // ensureLoaded refetches
        return false;
    }
    if (type == "updateFile") {
        if (const Json *f = frame.find("file")) {
            int32_t id = (int32_t)(f->find("id") ? f->find("id")->asInt() : 0);
            const Json *local = f->find("local");
            if (id && local && local->find("is_downloading_completed") &&
                local->find("is_downloading_completed")->asBool() && v.downloads.count(id)) {
                v.paths[id] = local->find("path") ? local->find("path")->asString() : "";
                auto d = v.drawables.find(id);
                if (d != v.drawables.end() && !d->second.tex) v.drawables.erase(d);
            }
        }
        return false;
    }
    // ---- answers to our requests
    const Json *ex = frame.find("@extra");
    if (!ex) return false;
    auto it = v.ops.find(ex->asInt());
    if (it == v.ops.end()) return false;
    View::Op o = it->second;
    v.ops.erase(it);
    const bool err = type == "error";
    const std::string msg = err && frame.find("message") ? frame.find("message")->asString() : "";
    switch (o.kind) {
        case kInstalled:
            if (!err) v.store.installed = applySetInfos(v.store, frame);
            break;
        case kRecent:
            if (!err) v.store.recent = applyStickers(v.store, frame);
            break;
        case kFavourites:
            if (!err) v.store.favourites = applyStickers(v.store, frame);
            break;
        case kTrending:
            if (!err) applyTrending(v.store, frame, false);
            else v.store.trendingLoaded = true;
            break;
        case kSet:
        case kSetByName:
            if (!err) {
                const Set &s = applySet(v.store, frame);
                if (o.kind == kSetByName) v.boxSet = s.id;
            } else if (v.boxOpen && (v.boxSet == o.id || o.kind == kSetByName)) {
                v.boxError = "This sticker set couldn't be loaded";
            }
            break;
        case kSearchStickers:
            v.store.searchLoading = false;
            v.store.searchQuery = o.text;
            v.store.searchStickers = err ? std::vector<int32_t>{} : applyStickers(v.store, frame);
            break;
        case kSearchSets:
            if (!err) v.store.searchSets = applySetInfos(v.store, frame);
            break;
        case kChangeSet:
            v.boxBusy = false;
            if (err) {
                v.toast = "Couldn't change the sticker set: " + msg;
            } else {
                bool archived = !o.ids.empty() && o.ids[0] != 0;
                applyChange(v.store, o.id, o.flag && !archived, archived);
                v.toast = o.text;
            }
            break;
        case kFavourite:
            if (err) {
                toggleFavourite(v.store, o.fileId, !o.flag);  // revert
                v.toast = "Couldn't update Favourites: " + msg;
            }
            break;
        case kSavedGifs:
            if (!err) v.savedGifs = parseAnimations(frame);
            break;
        case kSaveGif:
            if (err) {
                v.toast = "Couldn't update saved GIFs: " + msg;
                v.savedRequested = false;  // reload the true list
            }
            break;
        case kResolveBot:
            v.gif.botResolving = false;
            if (!err) v.gif.botUserId = botUserIdFromChat(frame);
            if (err || v.gif.botUserId == 0)
                v.gif.error = "GIF search is unavailable (@" + v.gif.botUsername + ")";
            break;
        case kGifQuery:
            if (err) {
                v.gif.loading = false;
                v.gif.query = o.text;
                v.gif.results.clear();
                v.gif.error = "GIF search failed: " + msg;
            } else {
                applyGifResults(v.gif, o.text, frame, o.flag);
            }
            break;
        case kSearchEmoji:
            if (!err) {
                v.serverEmoji = parseEmojiKeywords(frame);
                v.serverEmojiQuery = o.text;
            }
            break;
        case kCustomEmoji:
            if (err) v.customEmoji.fail(o.ids);
            else v.customEmoji.apply(o.ids, frame);
            break;
        case kDownload:
            if (!err && type == "file") {
                const Json *local = frame.find("local");
                if (local && local->find("is_downloading_completed") &&
                    local->find("is_downloading_completed")->asBool())
                    v.paths[o.fileId] = local->find("path") ? local->find("path")->asString() : "";
            }
            break;
        default:
            break;
    }
    return true;
}

void openSetBox(View &v, int64_t setId, ApiWrap &api, bool mock) {
    v.boxOpen = true;
    v.boxSet = setId;
    v.boxName.clear();
    v.boxError.clear();
    v.boxBusy = false;
    auto it = v.store.sets.find(setId);
    if (mock || (it != v.store.sets.end() && it->second.full)) return;
    View::Op o = op(kSet);
    o.id = setId;
    v.setRequested.insert(setId);
    send(v, api, setRequest(setId), o);
}

void drawPopover(cui_ctx *ui, View &v, data::Session &session, ApiWrap &api, int64_t chatId,
                 bool mock, bool toggled) {
    v.dark = telim::fluid_assets::dark_theme(ui);
    if (toggled) cui_popover_toggle(ui, kPopoverId);
    if (v.boxOpen) {
        // The set box is modal: the panel closes under it (as Telegram's).
        cui_popover_close(ui, kPopoverId);
        v.openRequest = false;
    }
    if (v.openRequest) {
        cui_popover_open(ui, kPopoverId);
        v.openRequest = false;
    }
    cui_popover_opts po{};
    po.placement = CUI_PLACE_TOP_END;
    po.width = kPopoverWidth;
    po.pad = kPad;
    po.gap = 8;
    bool isOpen = cui_popover_begin(ui, kPopoverId, &po);
    if (!isOpen) {
        v.open = false;
        return;
    }
    if (!v.open) v.focus = -1;
    v.open = true;
    ensureLoaded(v, session, api, mock);

    // Tabs (Fluid: compact, active tint, focus indicator from CUI).
    const char *tabs[] = {tabLabel(Tab::Emoji), tabLabel(Tab::Stickers), tabLabel(Tab::Gifs)};
    int ti = (int)v.tab;
    cui_tabs_opts to{};
    to.variant = CUI_TABS_PILL;
    to.full_width = true;
    if (cui_tabs_ex(ui, "picker-tabs", tabs, 3, &ti, &to) && ti != (int)v.tab) {
        v.tab = (Tab)ti;
        v.search[0] = 0;
        v.focus = -1;
        v.searchSent.clear();
        ensureLoaded(v, session, api, mock);
    }
    cui_gap(ui, 8);
    const char *ph = v.tab == Tab::Emoji ? "Search emoji"
                     : v.tab == Tab::Stickers ? "Search stickers"
                                              : "Search GIFs";
    ::fluid::fluid_search_field(ui, "picker-search", v.search, sizeof v.search, ph, nullptr, false);
    if (v.lastSearch != v.search) {
        v.lastSearch = v.search;
        v.searchChangedAt = v.clock;
        v.focus = -1;
    }
    issueSearch(v, api, mock, chatId);
    cui_gap(ui, 6);
    if (v.tab == Tab::Emoji) drawEmojiTab(ui, v, api, mock);
    else if (v.tab == Tab::Stickers) drawStickersTab(ui, v, api, mock);
    else drawGifsTab(ui, v, api, mock);
    cui_popover_end(ui);
    if (v.anyAnimated || !v.ops.empty()) cui_request_redraw(ui);
}

void drawSetBox(cui_ctx *ui, View &v, data::Session &session, ApiWrap &api, bool mock) {
    (void)session;
    if (!v.boxOpen) return;
    v.dark = telim::fluid_assets::dark_theme(ui);
    auto it = v.store.sets.find(v.boxSet);
    const Set *set = it == v.store.sets.end() ? nullptr : &it->second;
    std::string title = set && !set->title.empty() ? set->title : "Sticker set";
    std::string desc;
    if (set) {
        desc = countLabel(set->count(), set->type == "stickerTypeCustomEmoji");
        if (set->archived) desc += " · archived";
        else if (set->installed) desc += " · added";
        if (set->official) desc += " · official";
    }
    cui_dialog_opts d{};
    d.width = 440;
    d.description = desc.empty() ? nullptr : desc.c_str();
    if (!cui_dialog_begin(ui, title.c_str(), &v.boxOpen, &d)) return;
    if (!v.boxError.empty()) {
        cui_muted(ui, v.boxError.c_str());
    } else if (!set || !set->full) {
        emptyLabel(ui, "Loading stickers…");
        cui_request_redraw(ui);
    } else {
        cui_scroll_opts sc{};
        sc.id = "setbox-body";
        sc.width = CUI_FILL;
        sc.height = CUI_PX(std::min(360.0f, (float)((set->stickers.size() + 4) / 5) * 78.0f + 8));
        sc.gap = 6;
        cui_scroll_begin(ui, &sc);
        std::vector<const Sticker *> list;
        for (const Sticker &s : set->stickers) list.push_back(&s);
        int index = 0;
        int focusSave = v.focus;
        v.focus = -1;  // the box has no keyboard grid of its own
        const int cols = 5;
        for (size_t i = 0; i < list.size(); i += cols) {
            cui_box row{};
            row.dir = CUI_ROW;
            row.gap = 6;
            cui_row_begin(ui, &row);
            for (size_t j = i; j < std::min(list.size(), i + cols); j++, index++) {
                if (stickerCell(ui, v, api, *list[j], "box" + std::to_string(j), -1, false, mock,
                                72, nullptr)) {
                    Choice c;
                    c.kind = Choice::Kind::Sticker;
                    c.sticker = *list[j];
                    v.choices.push_back(c);
                    v.boxOpen = false;
                    cui_popover_close(ui, kPopoverId);
                }
            }
            cui_box_end(ui);
        }
        v.focus = focusSave;
        cui_scroll_end(ui);
    }
    cui_dialog_footer_begin(ui);
    if (set) {
        for (SetAction a : setActions(*set)) {
            cui_button_opts bo{};
            bo.variant = a == SetAction::Add || a == SetAction::Unarchive ? CUI_BUTTON_PRIMARY
                         : a == SetAction::Remove                          ? CUI_BUTTON_DANGER
                                                                           : CUI_BUTTON_SECONDARY;
            bo.disabled = v.boxBusy;
            if (cui_button_ex(ui, setActionLabel(a), &bo)) {
                changeSet(v, api, set->id, a, mock);
                if (a == SetAction::Remove || a == SetAction::Archive) v.boxOpen = false;
            }
        }
    }
    cui_button_opts co{};
    co.variant = CUI_BUTTON_GHOST;
    if (cui_button_ex(ui, "Close", &co)) v.boxOpen = false;
    cui_dialog_footer_end(ui);
    cui_dialog_end(ui);
    if (v.anyAnimated) cui_request_redraw(ui);
}

Json requestFor(const Choice &c, int64_t chatId, int64_t replyTo) {
    switch (c.kind) {
        case Choice::Kind::Sticker: return sendStickerRequest(chatId, c.sticker, replyTo);
        case Choice::Kind::SavedGif: return sendAnimationRequest(chatId, c.animation, replyTo);
        case Choice::Kind::InlineGif:
            return sendGifResultRequest(chatId, c.queryId, c.resultId, replyTo);
        default: return Json();
    }
}

void sendChoices(cui_ctx *ui, View &v, data::Session &session, ApiWrap &api, int64_t chatId,
                 int64_t replyTo, bool mock) {
    std::vector<Choice> list;
    list.swap(v.choices);
    for (const Choice &c : list) {
        if (c.kind == Choice::Kind::Emoji || chatId == 0) continue;
        std::string echo = c.kind == Choice::Kind::Sticker
                               ? (c.sticker.emoji.empty() ? "[Sticker]" : c.sticker.emoji)
                               : "GIF";
        if (c.kind == Choice::Kind::Sticker) noteRecent(v.store, c.sticker.fileId);
        if (!mock) {
            api.sendPrepared(chatId, requestFor(c, chatId, replyTo), echo);
            if (c.kind == Choice::Kind::Sticker && c.sticker.setId != 0) {
                View::Op o = op(kAddRecent);
                send(v, api, addRecentRequest(c.sticker.fileId), o);
            }
            continue;
        }
        data::Message m;
        m.id = 0;
        if (const data::Chat *ch = session.chat(chatId))
            for (const data::Message &x : ch->messages) m.id = std::max(m.id, x.id);
        m.id += 1;
        m.chatId = chatId;
        m.mine = true;
        m.date = (int64_t)std::time(nullptr);
        m.status = data::Message::Status::Sent;
        m.replyToId = replyTo;
        if (c.kind == Choice::Kind::Sticker) {
            m.media.kind = "sticker";
            m.media.fileId = c.sticker.fileId;
            m.media.width = 512;
            m.media.height = 512;
            m.media.stickerEmoji = c.sticker.emoji;
            m.media.isAnimatedSticker = c.sticker.format == Format::Tgs;
            m.media.isVideoSticker = c.sticker.format == Format::Webm;
        } else {
            m.media.kind = "animation";
            m.media.fileId = c.animation.fileId;
            m.media.width = c.animation.width;
            m.media.height = c.animation.height;
            m.media.fileName = c.animation.fileName;
        }
        session.addMessage(chatId, m);
        if (ui) v.toast = c.kind == Choice::Kind::Sticker ? "Sticker sent (offline)" : "GIF sent (offline)";
    }
}

void requestCustomEmoji(View &v, const std::vector<int64_t> &ids, ApiWrap &api, bool mock) {
    for (int64_t id : ids) v.customEmoji.want(id);
    if (mock) return;  // offline: the alt text is drawn
    std::vector<int64_t> batch = v.customEmoji.takeBatch();
    if (batch.empty()) return;
    View::Op o = op(kCustomEmoji);
    o.ids = batch;
    send(v, api, customEmojiRequest(batch), o);
}

cui_texture customEmojiTexture(cui_ctx *ui, View &v, ApiWrap &api, int64_t customEmojiId,
                               bool mock) {
    if (customEmojiId == 0) return 0;
    const Sticker *s = v.customEmoji.get(customEmojiId);
    if (!s) {
        v.customEmoji.want(customEmojiId);
        return 0;
    }
    Sticker copy = *s;
    if (!mock && pathFor(v, copy.fileId, copy.localPath).empty()) {
        wantFile(v, api, copy.fileId, mock);
        return 0;
    }
    return stickerTexture(ui, v, copy, 48, mock, true);
}

void beginFrame(View &v) {
    static const auto t0 = std::chrono::steady_clock::now();
    v.clock = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    v.tick++;
    v.anyAnimated = false;
}

void applyDebug(View &v, const std::string &what, ApiWrap &api) {
    v.openRequest = true;
    if (what == "emoji") v.tab = Tab::Emoji;
    else if (what == "stickers") v.tab = Tab::Stickers;
    else if (what == "gifs") v.tab = Tab::Gifs;
    else if (what == "search") {
        v.tab = Tab::Stickers;
        std::snprintf(v.search, sizeof v.search, "%s", "cat");
    } else if (what == "set") {
        v.tab = Tab::Stickers;
        if (!v.mockSeeded) ensureLoaded(v, api.session(), api, true);
        openSetBox(v, 7003, api, true);
    }
}

}  // namespace telim::stickers
