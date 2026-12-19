// Telim Fluid inspector — see screens.h.
#include "screens.h"
#include "ui/i18n.h"

#include <algorithm>
#include <cstring>
#include <string>

#include <cui/cui_icons.h>

#include "theme.h"
#include "ui/fluid_assets.h"
#include "widgets.h"

namespace fluid {

namespace {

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

void textCentered(cui_ctx *ui, const char *s, cui_font font, float size,
                  cui_color color) {
    cui_text_opts o{};
    o.font = font;
    o.size = size;
    o.color = color;
    o.nowrap = true;
    o.width = CUI_FILL;
    o.align = CUI_TEXT_CENTER;
    cui_text_ex(ui, s, &o);
}

const char *panelTitle(const char *kind) {
    // Batch 11: titles from the string table.
    if (std::strcmp(kind, "Group") == 0) return telim::i18n::trc("telim_group_info");
    if (std::strcmp(kind, "Channel") == 0) return telim::i18n::trc("telim_channel_info");
    if (std::strcmp(kind, "Bot") == 0) return telim::i18n::trc("telim_bot_info");
    if (std::strcmp(kind, "Saved") == 0) return telim::i18n::trc("lng_saved_messages");
    return telim::i18n::trc("telim_chat_info");
}

// Raster pack icon (pre-coloured per theme), CUI glyph fallback.
void packIcon(cui_ctx *ui, const char *pack, const char *glyph, float px,
              cui_color glyphColor) {
    bool dark = telim::fluid_assets::dark_theme(ui);
    cui_texture t = telim::fluid_assets::icon_texture(ui, pack, dark);
    if (t) {
        cui_image_opts io{};
        io.width = CUI_PX(px);
        io.height = CUI_PX(px);
        cui_image_ex(ui, t, &io);
    } else {
        cui_icon(ui, glyph, px, glyphColor);
    }
}

// Section header: title left, optional "View all" link right.
bool sectionHeader(cui_ctx *ui, const char *title, bool viewAll,
                   const char *id) {
    cui_box r{};
    r.dir = CUI_ROW;
    r.width = CUI_FILL;
    r.align = CUI_ALIGN_CENTER;
    cui_row_begin(ui, &r);
    text(ui, title, CUI_FONT_MEDIUM, 14, CUI_COLOR_FOREGROUND, true, CUI_FILL);
    bool clicked = false;
    if (viewAll) {
        cui_push_id(ui, id);
        cui_button_opts bo{};
        bo.variant = CUI_BUTTON_LINK;
        bo.size = CUI_SIZE_SM;
        clicked = cui_button_ex(ui, telim::i18n::trc("telim_view_all"), &bo);
        cui_pop_id(ui);
    }
    cui_box_end(ui);
    return clicked;
}

}  // namespace

bool fluid_draw_inspector(cui_ctx *ui, FluidInspectorData &data, int &tab) {
    data.clickedSharedMediaId = 0;
    data.clickedTile = -1;
    data.clickedViewAllMembers = false;
    data.clickedMemberUserId = 0;
    data.clickedViewAllMedia = false;
    data.clickedDanger = -1;
    data.clickedMute = false;
    data.clickedCall = false;
    data.clickedMore = false;
    data.clickedManage = false;
    data.clickedInfoPane = 0;
    bool close = false;
    const bool dark = telim::fluid_assets::dark_theme(ui);

    // Panel header: title + More (full panes) + close.
    cui_box hdr{};
    hdr.dir = CUI_ROW;
    hdr.width = CUI_FILL;
    hdr.height = CUI_PX(66);
    hdr.pad_x = 16;
    hdr.gap = 4;
    hdr.align = CUI_ALIGN_CENTER;
    cui_row_begin(ui, &hdr);
    text(ui, panelTitle(data.kind), CUI_FONT_MEDIUM, 16, CUI_COLOR_FOREGROUND,
         true, CUI_FILL);
    if (data.hasChat) {
        cui_menu_opts mo{};
        mo.icon_only = true;
        mo.variant = CUI_BUTTON_GHOST;
        mo.icon = CUI_ICON_ELLIPSIS;
        if (cui_menu_begin(ui, "More", &mo)) {
            // The full panes (info.md §7.1 tab presentation) live here
            // so the panel itself stays the Fluid layout.
            const char *panes[] = {"Members", "Stories", "Gifts",
                                   "Statistics", "Join requests", "Downloads"};
            for (int i = 0; i < 6; i++)
                if (cui_menu_item_ex(ui, panes[i], nullptr))
                    data.clickedInfoPane = i + 1;
            cui_menu_end(ui);
        }
    }
    cui_button_opts bo{};
    bo.tooltip = "Close panel";
    if (telim::fluid_assets::icon_button(ui, "close", CUI_ICON_X, dark, &bo))
        close = true;
    cui_box_end(ui);
    cui_separator(ui);

    if (!data.hasChat) {
        // Pack illustration + pack title; the site's own description
        // is kept as an override. No language accessor reaches this
        // inspector, so the English pack strings are used.
        (void)telim::fluid_assets::empty_state(
            ui, "no-chat", dark, false, CUI_ICON_MESSAGE_SQUARE, nullptr,
            "Select a chat to see its details here.");
        return close;
    }

    // The panel scrolls on its own (DESIGN_SYSTEM: "panel scroll
    // separate from history").
    cui_scroll_opts sc{};
    sc.id = "inspector-scroll";
    sc.width = CUI_FILL;
    sc.height = data.scrollHeight > 0 ? CUI_PX(data.scrollHeight) : CUI_FILL;
    sc.gap = 0;
    cui_scroll_begin(ui, &sc);

    // ---- Profile: 76px avatar, title, status, quick tiles.
    {
        cui_box prof{};
        prof.width = CUI_FILL;
        prof.gap = 6;
        prof.pad_x = 16;
        prof.pad_top = 22;
        prof.pad_bottom = 18;
        prof.align = CUI_ALIGN_CENTER;
        cui_column_begin(ui, &prof);
        cui_avatar_opts ao{};
        ao.size = 76;
        ao.status = data.status && std::strcmp(data.status, "online") == 0
                        ? "online" : nullptr;
        cui_avatar_ex(ui, data.avatarName, &ao);
        cui_gap(ui, 4);
        textCentered(ui, data.title, CUI_FONT_MEDIUM, 18, CUI_COLOR_FOREGROUND);
        if (data.status && data.status[0] != '\0')
            textCentered(ui, data.status, CUI_FONT_BODY, 13,
                         CUI_COLOR_TEXT_SECONDARY);
        if (data.username && data.username[0] != '\0') {
            std::string at = std::string("@") + data.username;
            textCentered(ui, at.c_str(), CUI_FONT_BODY, 13, CUI_COLOR_ACCENT);
        }
        if (data.details && data.details[0] != '\0') {
            cui_text_opts o{};
            o.size = 13;
            o.color = CUI_COLOR_TEXT_SECONDARY;
            o.width = CUI_FILL;
            o.align = CUI_TEXT_CENTER;
            cui_text_ex(ui, data.details, &o);
        }
        if (!data.tiles.empty()) {
            cui_gap(ui, 10);
            cui_box row{};
            row.dir = CUI_ROW;
            row.width = CUI_FILL;
            row.gap = 8;
            cui_row_begin(ui, &row);
            for (size_t i = 0; i < data.tiles.size(); i++) {
                int t = data.tiles[i];
                const char *label = t == 0 ? (data.isMuted ? "Unmute" : "Mute")
                                    : t == 1 ? "Add"
                                    : t == 2 ? "Call"
                                             : "Search";
                const char *pack = t == 0 ? (data.isMuted ? "bell-off" : "bell")
                                   : t == 1 ? "user-add"
                                   : t == 2 ? "phone"
                                            : "search";
                const char *glyph = t == 0 ? CUI_ICON_BELL
                                    : t == 1 ? CUI_ICON_USER_PLUS
                                    : t == 2 ? CUI_ICON_PHONE
                                             : CUI_ICON_SEARCH;
                std::string id = std::string("inspector-tile-") + label;
                cui_card_opts co{};
                co.id = id.c_str();
                co.hoverable = true;
                co.muted = true;
                co.width = CUI_FILL;
                co.height = CUI_PX(58);
                co.pad = 6;
                co.gap = 4;
                co.align = CUI_ALIGN_CENTER;
                if (cui_card_begin(ui, &co)) data.clickedTile = t;
                packIcon(ui, pack, glyph, 20, CUI_COLOR_FOREGROUND);
                textCentered(ui, label, CUI_FONT_BODY, 12, CUI_COLOR_FOREGROUND);
                cui_card_end(ui);
            }
            cui_box_end(ui);
        }
        cui_box_end(ui);  // prof
    }
    cui_separator(ui);

    // ---- Members (groups/channels): first rows inline, View all.
    if (data.inlineMembers && !data.inlineMembers->empty()) {
        cui_box sec{};
        sec.width = CUI_FILL;
        sec.gap = 2;
        sec.pad_x = 16;
        sec.pad_y = 14;
        cui_column_begin(ui, &sec);
        if (sectionHeader(ui, "Members", true, "members-view-all"))
            data.clickedViewAllMembers = true;
        const auto &ms = *data.inlineMembers;
        for (size_t i = 0; i < ms.size(); i++) {
            const telim::data::Member &m = ms[i];
            std::string mname = m.name.empty()
                                    ? "User " + std::to_string(m.userId)
                                    : m.name;
            std::string rid = "inspector-member-" + std::to_string(m.userId);
            // Batch 5: plain Fluid rows (flat, 12 radius hover), not
            // boxed cards.
            if (fluid_flat_row_begin(ui, rid.c_str(), 48, false, 0).clicked)
                data.clickedMemberUserId = m.userId;
            cui_avatar_opts ao{};
            ao.size = 34;
            ao.status = m.status == "online" ? "online" : nullptr;
            cui_avatar_ex(ui, mname.c_str(), &ao);
            cui_box tc{};
            tc.width = CUI_FILL;
            tc.gap = 1;
            cui_column_begin(ui, &tc);
            text(ui, mname.c_str(), CUI_FONT_MEDIUM, 13, CUI_COLOR_FOREGROUND,
                 true, CUI_FILL);
            std::string st = m.status.empty() ? "last seen recently" : m.status;
            if (st == "online") st = "Online";
            text(ui, st.c_str(), CUI_FONT_BODY, 12, CUI_COLOR_TEXT_SECONDARY,
                 true, CUI_FILL);
            cui_box_end(ui);
            if (i < data.memberBadges.size() && !data.memberBadges[i].empty())
                text(ui, data.memberBadges[i].c_str(), CUI_FONT_BODY, 11,
                     CUI_COLOR_ACCENT, true, CUI_FIT);
            fluid_flat_row_end(ui);
        }
        cui_box_end(ui);
        cui_separator(ui);
    }

    // ---- Shared media: tabs, 3-column grid (first 6), View all.
    {
        cui_box sec{};
        sec.width = CUI_FILL;
        sec.gap = 8;
        sec.pad_x = 16;
        sec.pad_y = 14;
        cui_column_begin(ui, &sec);
        bool has = data.sharedMedia && !data.sharedMedia->empty();
        if (sectionHeader(ui, telim::i18n::trc("telim_shared_media"), has, "media-view-all"))
            data.clickedViewAllMedia = true;
        const char *tabs[4] = {"Media", "Files", "Links", "Voice"};
        cui_segmented_ex(ui, "inspector-media-tabs", tabs, 4, &tab, nullptr);
        if (data.sharedMediaLoading) {
            cui_spinner_opts so{};
            cui_spinner_ex(ui, 20, &so);
            text(ui, "Loading shared media…", CUI_FONT_BODY, 12,
                 CUI_COLOR_TEXT_SECONDARY, true, CUI_FILL);
        } else if (!data.sharedMediaError.empty() && !has) {
            text(ui, "Couldn't load shared media.", CUI_FONT_BODY, 12,
                 CUI_COLOR_TEXT_SECONDARY, true, CUI_FILL);
            text(ui, data.sharedMediaError.c_str(), CUI_FONT_BODY, 12,
                 CUI_COLOR_TEXT_SECONDARY, true, CUI_FILL);
            text(ui, "Switch tab or chat to retry.", CUI_FONT_BODY, 12,
                 CUI_COLOR_TEXT_SECONDARY, true, CUI_FILL);
        } else if (has && tab == 0) {
            const auto &entries = *data.sharedMedia;
            size_t n = std::min<size_t>(entries.size(), 6);
            for (size_t i = 0; i < n; i += 3) {
                cui_box row{};
                row.dir = CUI_ROW;
                row.width = CUI_FILL;
                row.gap = 6;
                cui_row_begin(ui, &row);
                for (size_t j = i; j < i + 3; j++) {
                    if (j >= n) {
                        cui_box filler{};
                        filler.width = CUI_FILL;
                        filler.height = CUI_PX(86);
                        cui_box_begin(ui, &filler);
                        cui_box_end(ui);
                        continue;
                    }
                    const FluidInspectorData::SharedMediaEntry &e = entries[j];
                    std::string cardId = "shared-thumb-" + std::to_string(e.messageId);
                    cui_card_opts co{};
                    co.id = cardId.c_str();
                    co.hoverable = true;
                    co.muted = true;
                    co.width = CUI_FILL;
                    co.height = CUI_PX(86);
                    co.pad = 0.01f;
                    co.align = CUI_ALIGN_CENTER;
                    if (cui_card_begin(ui, &co))
                        data.clickedSharedMediaId = e.messageId;
                    if (e.thumb) {
                        cui_image_opts io{};
                        io.width = CUI_FILL;
                        io.height = CUI_FILL;
                        io.radius = 8;
                        cui_image_ex(ui, e.thumb, &io);
                    } else {
                        packIcon(ui, e.kind == "video" ? "video" : "image",
                                 e.kind == "video" ? CUI_ICON_VIDEO : CUI_ICON_IMAGE,
                                 20, CUI_COLOR_TEXT_SECONDARY);
                    }
                    cui_card_end(ui);
                }
                cui_box_end(ui);
            }
        } else if (has) {
            // Files / links / voice: compact rows (first 4).
            const auto &entries = *data.sharedMedia;
            size_t n = std::min<size_t>(entries.size(), 4);
            for (size_t i = 0; i < n; i++) {
                const FluidInspectorData::SharedMediaEntry &e = entries[i];
                std::string cardId = "shared-row-" + std::to_string(e.messageId);
                cui_card_opts co{};
                co.id = cardId.c_str();
                co.hoverable = true;
                co.muted = true;
                co.width = CUI_FILL;
                co.dir = CUI_ROW;
                co.gap = 10;
                co.align = CUI_ALIGN_CENTER;
                co.pad = 8;
                if (cui_card_begin(ui, &co)) data.clickedSharedMediaId = e.messageId;
                packIcon(ui, tab == 1 ? "file" : tab == 2 ? "link" : "microphone",
                         tab == 1 ? CUI_ICON_FILE : tab == 2 ? CUI_ICON_LINK
                                                             : CUI_ICON_MIC,
                         18, CUI_COLOR_ACCENT);
                std::string title = e.title.empty() ? e.kind : e.title;
                text(ui, title.c_str(), CUI_FONT_BODY, 13, CUI_COLOR_FOREGROUND,
                     true, CUI_FILL);
                cui_card_end(ui);
            }
        } else {
            const char *emptyDesc = nullptr;
            switch (tab) {
                case 1: emptyDesc = "No shared files in this chat."; break;
                case 2: emptyDesc = "No shared links in this chat."; break;
                case 3: emptyDesc = "No voice messages in this chat."; break;
                default: emptyDesc = "No shared media in this chat."; break;
            }
            // Compact empty state: the panel is narrow, an illustration
            // would push the dangerous actions out of view.
            cui_box eb{};
            eb.width = CUI_FILL;
            eb.pad_y = 14;
            eb.gap = 6;
            eb.align = CUI_ALIGN_CENTER;
            cui_column_begin(ui, &eb);
            packIcon(ui, tab == 1 ? "file" : tab == 2 ? "link"
                                : tab == 3 ? "microphone" : "image",
                     CUI_ICON_IMAGE, 22, CUI_COLOR_TEXT_SECONDARY);
            textCentered(ui, emptyDesc, CUI_FONT_BODY, 12, CUI_COLOR_TEXT_SECONDARY);
            cui_box_end(ui);
        }
        cui_box_end(ui);
    }

    // ---- Dangerous actions, grouped at the bottom.
    if (!data.dangerLabels.empty()) {
        cui_separator(ui);
        cui_box sec{};
        sec.width = CUI_FILL;
        sec.gap = 2;
        sec.pad_x = 10;
        sec.pad_y = 10;
        cui_column_begin(ui, &sec);
        for (size_t i = 0; i < data.dangerLabels.size(); i++) {
            std::string id = "inspector-danger-" + std::to_string(i);
            cui_card_opts co{};
            co.id = id.c_str();
            co.hoverable = true;
            co.muted = false;
            co.width = CUI_FILL;
            co.dir = CUI_ROW;
            co.gap = 12;
            co.align = CUI_ALIGN_CENTER;
            co.pad_x = 8;
            co.pad_y = 8;
            if (cui_card_begin(ui, &co)) data.clickedDanger = (int)i;
            const char *pack = i < data.dangerIcons.size()
                                   ? data.dangerIcons[i].c_str() : "warning";
            // Pack icons are pre-coloured neutral; the danger ink is
            // the label (and the glyph fallback).
            packIcon(ui, pack, CUI_ICON_TRASH_2, 18, CUI_COLOR_DANGER);
            text(ui, data.dangerLabels[i].c_str(), CUI_FONT_MEDIUM, 13,
                 CUI_COLOR_DANGER, true, CUI_FILL);
            cui_card_end(ui);
        }
        cui_box_end(ui);
    }

    cui_scroll_end(ui);
    return close;
}

}  // namespace fluid
