// Telim Fluid widgets — see widgets.h.
#include "widgets.h"

#include <cstdio>
#include <string>

#include <cui/cui_icons.h>

#include "theme.h"
#include "ui/fluid_assets.h"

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

}  // namespace

namespace {

// Rail icon slot: the 22px pack icon (DESIGN_SYSTEM.md "rail 22") on a
// 40px target, with the unread badge pinned to the icon's top-right
// corner (fluid-light.png: the "11" on the Chats bubble). STACK: the
// icon button owns hover/press/tooltip; the badge layer is a
// non-interactive box aligned to the end/top, so clicks reach the
// button underneath.
bool railIcon(cui_ctx *ui, const char *packIcon, const char *cuiFallback,
              const char *tooltip, int badge, bool active) {
    cui_box st{};
    st.dir = CUI_STACK;
    st.width = CUI_PX(48);
    st.height = CUI_PX(36);
    st.align = CUI_ALIGN_CENTER;
    st.justify = CUI_JUSTIFY_CENTER;
    cui_box_begin(ui, &st);
    cui_button_opts bo{};
    bo.tooltip = tooltip;
    bo.selected = active;
    if (active) bo.color = CUI_COLOR_ACCENT;
    bool clicked = telim::fluid_assets::icon_button(
        ui, packIcon, cuiFallback, telim::fluid_assets::dark_theme(ui), &bo,
        22);
    if (badge > 0) {
        cui_box layer{};
        layer.width = CUI_FILL;
        layer.height = CUI_FILL;
        layer.align = CUI_ALIGN_END;
        layer.justify = CUI_JUSTIFY_START;
        cui_column_begin(ui, &layer);
        char buf[16];
        if (badge > 99)
            std::snprintf(buf, sizeof buf, "99+");
        else
            std::snprintf(buf, sizeof buf, "%d", badge);
        cui_badge_opts bgo{};
        bgo.tone = CUI_TONE_ACCENT;
        bgo.solid = true;
        bgo.size = CUI_SIZE_SM;
        cui_badge_ex(ui, buf, &bgo);
        cui_box_end(ui);
    }
    cui_box_end(ui);
    return clicked;
}

}  // namespace

bool fluid_rail_item(cui_ctx *ui, const char *packIcon, const char *cuiFallback,
                     const char *label, int badge, bool active, float railW) {
    bool clicked = false;
    bool showLabel = railW >= 76;
    float itemW = railW - 16;  // 60 at the 76px rail (spec 60x57)
    cui_box row{};
    row.dir = CUI_ROW;
    row.width = CUI_FILL;
    row.height = CUI_PX(57);
    row.align = CUI_ALIGN_CENTER;
    cui_row_begin(ui, &row);

    // 3px edge indicator (accent when active, transparent otherwise).
    cui_box bar{};
    bar.width = CUI_PX(3);
    bar.height = CUI_PX(40);
    bar.radius = 2;
    bar.bg = active ? CUI_COLOR_ACCENT : CUI_RGBA(0x00000000);
    cui_box_begin(ui, &bar);
    cui_box_end(ui);
    cui_spacer(ui);

    cui_box item{};
    item.width = CUI_PX(itemW);
    item.height = CUI_PX(57);
    item.gap = 0;
    item.radius = 12;
    item.bg = active ? CUI_COLOR_ACCENT_SUBTLE : CUI_RGBA(0x00000000);
    item.align = CUI_ALIGN_CENTER;
    item.justify = CUI_JUSTIFY_CENTER;
    cui_column_begin(ui, &item);
    if (railIcon(ui, packIcon, cuiFallback, label, badge, active))
        clicked = true;
    if (showLabel)
        textCentered(ui, label, active ? CUI_FONT_MEDIUM : CUI_FONT_BODY, 10,
                     active ? CUI_COLOR_ACCENT : CUI_COLOR_TEXT_SECONDARY);
    cui_box_end(ui);  // item
    cui_spacer(ui);
    cui_gap(ui, 3);   // mirror the indicator so the item stays centred
    cui_box_end(ui);  // row
    return clicked;
}

bool fluid_rail_button(cui_ctx *ui, const char *packIcon,
                       const char *cuiFallback, const char *label,
                       float railW) {
    bool showLabel = railW >= 76;
    cui_box item{};
    item.width = CUI_FILL;
    item.height = CUI_PX(showLabel ? 57 : 44);
    item.align = CUI_ALIGN_CENTER;
    item.justify = CUI_JUSTIFY_CENTER;
    cui_column_begin(ui, &item);
    bool clicked = railIcon(ui, packIcon, cuiFallback, label, 0, false);
    if (showLabel)
        textCentered(ui, label, CUI_FONT_BODY, 10, CUI_COLOR_TEXT_SECONDARY);
    cui_box_end(ui);
    return clicked;
}

int fluid_tab_bar(cui_ctx *ui, const char *const *tabs, int count, int active) {
    int clicked = -1;
    cui_box row{};
    row.dir = CUI_ROW;
    row.width = CUI_FILL;
    row.height = CUI_PX(32);
    row.gap = 4;
    cui_row_begin(ui, &row);
    for (int i = 0; i < count; i++) {
        cui_button_opts bo{};
        bo.variant = CUI_BUTTON_GHOST;
        bo.size = CUI_SIZE_SM;
        bo.selected = (i == active);
        if (cui_button_ex(ui, tabs[i], &bo)) clicked = i;
    }
    cui_box_end(ui);
    return clicked;
}

void fluid_section_label(cui_ctx *ui, const char *label) {
    cui_box row{};
    row.dir = CUI_ROW;
    row.width = CUI_FILL;
    row.pad_x = 12;
    row.pad_y = 6;
    cui_row_begin(ui, &row);
    text(ui, label, CUI_FONT_MEDIUM, 11, CUI_COLOR_TEXT_MUTED, true, CUI_FILL);
    cui_box_end(ui);
}

bool fluid_chat_row(cui_ctx *ui, const char *name, const char *last,
                    const char *time, int unread, const char *status,
                    bool selected, bool compact) {
    float rowH = compact ? 56 : 68;
    float avatarSize = compact ? 36 : 44;
    // Flat row (no card): the id is the row's content, so identical
    // rows share hover state and nothing else.
    std::string id = std::string("fluid-chat-row|") + (name ? name : "") +
                     "|" + (last ? last : "") + "|" + (time ? time : "");
    FluidRowHit hit = fluid_flat_row_begin(ui, id.c_str(), rowH, selected, 0);
    cui_avatar_opts ao{};
    ao.size = avatarSize;
    ao.status = status && std::string(status) == "online" ? "online" : nullptr;
    cui_avatar_ex(ui, name, &ao);
    cui_box c2{};
    c2.width = CUI_FILL;
    c2.gap = 3;
    cui_column_begin(ui, &c2);
    cui_box r2{};
    r2.dir = CUI_ROW;
    r2.width = CUI_FILL;
    r2.gap = 8;
    cui_row_begin(ui, &r2);
    text(ui, name, CUI_FONT_MEDIUM, 14,
         CUI_COLOR_FOREGROUND, true, CUI_FILL);
    text(ui, time, CUI_FONT_BODY, 12, CUI_COLOR_TEXT_MUTED, true, CUI_FIT);
    cui_box_end(ui);
    cui_box r3{};
    r3.dir = CUI_ROW;
    r3.width = CUI_FILL;
    r3.gap = 8;
    r3.align = CUI_ALIGN_CENTER;
    cui_row_begin(ui, &r3);
    text(ui, last, CUI_FONT_BODY, 13, CUI_COLOR_TEXT_SECONDARY, true, CUI_FILL);
    if (unread > 0) {
        char badge[16];
        std::snprintf(badge, sizeof badge, "%d", unread);
        cui_badge_opts bo{};
        bo.tone = CUI_TONE_ACCENT;
        bo.solid = true;
        bo.size = CUI_SIZE_SM;
        cui_badge_ex(ui, badge, &bo);
    }
    cui_box_end(ui);
    cui_box_end(ui);  // c2
    fluid_flat_row_end(ui);
    return hit.clicked;
}

FluidRowHit fluid_flat_row_begin(cui_ctx *ui, const char *id, float height,
                                 bool selected, cui_id clipId) {
    FluidRowHit hit;
    cui_id rid = cui_make_id(ui, id);
    cui_rect r = cui_get_rect(ui, rid);  // last frame's layout
    cui_vec2 mp = cui_mouse_pos(ui);
    auto contains = [&](const cui_rect &rc) {
        return rc.w > 0 && rc.h > 0 && mp.x >= rc.x && mp.x < rc.x + rc.w &&
               mp.y >= rc.y && mp.y < rc.y + rc.h;
    };
    bool inside = contains(r);
    if (inside && clipId) inside = contains(cui_get_rect(ui, clipId));
    // Anything interactive under the mouse (a popup row, a dialog
    // scrim, a button) owns the click; the row only takes free space.
    hit.hovered = inside && !cui_wants_mouse(ui);
    hit.clicked = hit.hovered && cui_mouse_clicked(ui, CUI_MOUSE_LEFT);
    hit.rightClicked = hit.hovered && cui_mouse_clicked(ui, CUI_MOUSE_RIGHT);
    if (hit.hovered) cui_set_cursor(ui, CUI_CURSOR_HAND);
    cui_box row{};
    row.id = id;
    row.dir = CUI_ROW;
    row.width = CUI_FILL;
    row.height = CUI_PX(height);
    row.radius = 12;
    row.pad_x = 10;
    row.gap = 12;
    row.align = CUI_ALIGN_CENTER;
    row.bg = selected       ? CUI_COLOR_ACCENT_SUBTLE
             : hit.hovered ? CUI_COLOR_HOVER
                           : CUI_RGBA(0x00000000);
    cui_box_begin(ui, &row);
    return hit;
}

void fluid_flat_row_end(cui_ctx *ui) { cui_box_end(ui); }

int fluid_scroll_tabs(cui_ctx *ui, const char *id, const char *const *tabs,
                      int count, int active) {
    int clicked = -1;
    cui_box row{};
    row.id = id;
    row.dir = CUI_ROW;
    row.width = CUI_FILL;
    row.height = CUI_PX(34);  // 30px tabs + room for the overlay scrollbar
    row.gap = 4;
    row.align = CUI_ALIGN_CENTER;
    row.scroll_x = true;
    cui_box_begin(ui, &row);
    for (int i = 0; i < count; i++) {
        cui_button_opts bo{};
        bo.variant = CUI_BUTTON_GHOST;
        bo.size = CUI_SIZE_SM;
        bo.selected = (i == active);
        if (i == active) bo.color = CUI_COLOR_ACCENT;
        cui_push_id_int(ui, i);
        if (cui_button_ex(ui, tabs[i], &bo)) clicked = i;
        cui_pop_id(ui);
    }
    cui_box_end(ui);
    return clicked;
}

int fluid_search_field(cui_ctx *ui, const char *id, char *buf, size_t cap,
                       const char *placeholder, const char *shortcutHint,
                       bool autofocus) {
    cui_box st{};
    st.dir = CUI_STACK;
    st.width = CUI_FILL;
    cui_box_begin(ui, &st);
    cui_input_opts so{};
    so.placeholder = placeholder;
    so.size = CUI_SIZE_MD;
    so.autofocus = autofocus;
    so.width = CUI_FILL;
    int flags = cui_search_ex(ui, id, buf, cap, &so);
    // The keycap overlays the empty field's right edge (where the clear
    // button appears once there is text). Plain non-interactive nodes:
    // clicks still focus the field underneath.
    if (shortcutHint && buf[0] == '\0') {
        cui_box hint{};
        hint.dir = CUI_ROW;
        hint.width = CUI_FILL;
        hint.height = CUI_FILL;
        hint.align = CUI_ALIGN_CENTER;
        hint.justify = CUI_JUSTIFY_END;
        hint.pad_right = 10;
        cui_row_begin(ui, &hint);
        cui_kbd(ui, shortcutHint);
        cui_box_end(ui);
    }
    cui_box_end(ui);
    return flags;
}

void fluid_status_footer(cui_ctx *ui, const char *label, bool ok,
                         const char *right) {
    cui_box row{};
    row.dir = CUI_ROW;
    row.width = CUI_FILL;
    row.height = CUI_PX(28);
    row.gap = 6;
    row.pad_x = 4;
    row.align = CUI_ALIGN_CENTER;
    cui_row_begin(ui, &row);
    cui_box dot{};
    dot.width = CUI_PX(7);
    dot.height = CUI_PX(7);
    dot.radius = 4;
    dot.bg = ok ? CUI_COLOR_SUCCESS : CUI_COLOR_WARNING;
    cui_box_begin(ui, &dot);
    cui_box_end(ui);
    text(ui, label, CUI_FONT_BODY, 12, CUI_COLOR_TEXT_SECONDARY, true, CUI_FILL);
    if (right && *right)
        text(ui, right, CUI_FONT_BODY, 12, CUI_COLOR_TEXT_MUTED, true, CUI_FIT);
    cui_box_end(ui);
}

}  // namespace fluid
