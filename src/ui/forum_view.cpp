// Telim — forum topics and Saved Messages topics, screens (batch 7).
// See forum_view.h.
#include "forum_view.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include <cui/cui_icons.h>

#include "ui/fluid/theme.h"
#include "ui/fluid/widgets.h"
#include "ui/menu.h"

namespace telim::forum {

namespace {

int64_t nowSec() { return (int64_t)std::time(nullptr); }

void text(cui_ctx *ui, const std::string &s, float size, cui_color color,
          cui_font font = CUI_FONT_BODY, bool fill = true) {
    cui_text_opts o{};
    o.font = font;
    o.size = size;
    o.color = color;
    o.nowrap = true;
    if (fill) o.width = CUI_FILL;
    cui_text_ex(ui, s.c_str(), &o);
}

std::string errorText(const Json &frame, const char *fallback) {
    if (const Json *m = frame.find("message"); m && m->isString() && !m->asString().empty())
        return m->asString();
    return fallback;
}

int64_t extraOf(const Json &frame) {
    const Json *e = frame.find("@extra");
    return e ? e->asInt() : 0;
}

void op(View &v, ApiWrap &api, const Json &req, const std::string &label, int64_t chatId = 0,
        int32_t topicId = 0, int kind = 0) {
    View::Op o;
    o.label = label;
    o.chatId = chatId;
    o.topicId = topicId;
    o.kind = kind;
    v.ops[api.client().send(req)] = o;
}

// The coloured topic circle with its letter (the custom emoji is drawn
// as the letter: the CUI font has no custom-emoji renderer).
void topicIcon(cui_ctx *ui, const Topic &t, float size) {
    cui_box c{};
    c.width = CUI_PX(size);
    c.height = CUI_PX(size);
    c.radius = size / 2;
    c.align = CUI_ALIGN_CENTER;
    c.justify = CUI_JUSTIFY_CENTER;
    c.bg = t.isGeneral ? CUI_COLOR_SURFACE : CUI_RGB(t.color);
    if (t.isGeneral) c.border = 1;
    cui_column_begin(ui, &c);
    if (t.isGeneral) {
        cui_icon(ui, CUI_ICON_HASH, size * 0.5f, CUI_COLOR_TEXT_SECONDARY);
    } else {
        cui_text_opts o{};
        o.font = CUI_FONT_MEDIUM;
        o.size = size * 0.42f;
        o.color = CUI_RGB(0xFFFFFF);
        o.nowrap = true;
        cui_text_ex(ui, iconLetter(t.name, false).c_str(), &o);
    }
    cui_box_end(ui);
}

void unreadBadge(cui_ctx *ui, int n, bool accent) {
    if (n <= 0) return;
    cui_badge_opts b{};
    b.tone = accent ? CUI_TONE_ACCENT : CUI_TONE_NEUTRAL;
    b.solid = accent;
    b.size = CUI_SIZE_SM;
    cui_badge_ex(ui, std::to_string(n).c_str(), &b);
}

// Header (66px like the chat header): avatar, title, subtitle, actions.
void headerBegin(cui_ctx *ui) {
    cui_box hdr{};
    hdr.dir = CUI_ROW;
    hdr.gap = 10;
    hdr.pad_x = 16;
    hdr.height = CUI_PX(66);
    hdr.width = CUI_FILL;
    hdr.align = CUI_ALIGN_CENTER;
    hdr.bg = CUI_COLOR_SURFACE;
    cui_row_begin(ui, &hdr);
}

void headerTitle(cui_ctx *ui, const std::string &title, const std::string &sub) {
    cui_box tc{};
    tc.width = CUI_FILL;
    tc.gap = 2;
    cui_column_begin(ui, &tc);
    text(ui, title, 15, CUI_COLOR_FOREGROUND, CUI_FONT_MEDIUM);
    text(ui, sub, 12, CUI_COLOR_TEXT_SECONDARY);
    cui_box_end(ui);
}

bool iconButton(cui_ctx *ui, const char *icon, const char *tip, bool selected = false) {
    cui_button_opts b{};
    b.variant = CUI_BUTTON_GHOST;
    b.tooltip = tip;
    b.selected = selected;
    return cui_icon_button_ex(ui, icon, &b);
}

void centeredNote(cui_ctx *ui, const std::string &s) {
    cui_box b{};
    b.width = CUI_FILL;
    b.pad_y = 24;
    b.align = CUI_ALIGN_CENTER;
    cui_column_begin(ui, &b);
    cui_text_opts o{};
    o.size = 13;
    o.color = CUI_COLOR_TEXT_SECONDARY;
    o.align = CUI_TEXT_CENTER;
    cui_text_ex(ui, s.c_str(), &o);
    cui_box_end(ui);
}

TopicList *listOf(View &v, int64_t chatId) {
    auto it = v.lists.find(chatId);
    return it == v.lists.end() ? nullptr : &it->second;
}

// ---- mutations (mock applies locally; live sends and lets the updates
// change the list, the answer only reports errors)
void setPinnedOrder(View &v, int64_t chatId, const std::vector<int32_t> &ids, ApiWrap &api,
                    bool mock) {
    TopicList *l = listOf(v, chatId);
    if (!l) return;
    applyPinnedOrder(*l, ids);
    if (!mock) op(v, api, setPinnedRequest(chatId, ids), "reorder pinned topics", chatId);
}

void runTopicAction(View &v, TopicAction a, int64_t chatId, int32_t id,
                    sections::State &st, data::Session &session, ApiWrap &api, bool mock) {
    TopicList *l = listOf(v, chatId);
    if (!l) return;
    Topic *t = findTopic(*l, id);
    if (!t) return;
    switch (a) {
        case TopicAction::Open: {
            if (const data::Chat *c = session.chat(chatId))
                openTopic(st, v, *c, id, session, api, mock);
            break;
        }
        case TopicAction::Pin:
        case TopicAction::Unpin: {
            bool pin = a == TopicAction::Pin;
            if (mock) {
                std::vector<int32_t> ids = pinnedIds(*l);
                if (pin) ids.insert(ids.begin(), id);
                else ids.erase(std::remove(ids.begin(), ids.end(), id), ids.end());
                applyPinnedOrder(*l, ids);
            } else {
                op(v, api, togglePinnedRequest(chatId, id, pin),
                   pin ? "pin the topic" : "unpin the topic", chatId, id);
            }
            v.toast = pin ? "Topic pinned" : "Topic unpinned";
            break;
        }
        case TopicAction::MoveUp:
        case TopicAction::MoveDown:
            setPinnedOrder(v, chatId, movePinned(*l, id, a == TopicAction::MoveUp ? -1 : 1), api,
                           mock);
            break;
        case TopicAction::Edit: openEditBox(v, chatId, id); break;
        case TopicAction::Close:
        case TopicAction::Reopen: {
            bool close = a == TopicAction::Close;
            if (mock) t->isClosed = close;
            else op(v, api, toggleClosedRequest(chatId, id, close),
                    close ? "close the topic" : "reopen the topic", chatId, id);
            v.toast = close ? "Topic closed" : "Topic reopened";
            break;
        }
        case TopicAction::HideGeneral:
        case TopicAction::ShowGeneral: {
            bool hide = a == TopicAction::HideGeneral;
            if (mock) t->isHidden = hide;
            else op(v, api, toggleGeneralHiddenRequest(chatId, hide),
                    hide ? "hide General" : "show General", chatId, id);
            v.toast = hide ? "General hidden" : "General shown";
            break;
        }
        case TopicAction::Delete:
            v.confirmOpen = true;
            v.confirmChat = chatId;
            v.confirmTopic = id;
            v.confirmSaved = 0;
            break;
        case TopicAction::None: break;
    }
}

menu::Menu buildMenu(const std::vector<MenuRow> &rows) {
    menu::Menu m;
    for (const MenuRow &r : rows) {
        menu::MenuItem it;
        it.label = r.label;
        it.action = (int)r.action;
        it.destructive = r.danger;
        switch (r.action) {
            case TopicAction::Open: it.icon = CUI_ICON_MESSAGE_SQUARE; break;
            case TopicAction::Pin:
            case TopicAction::Unpin: it.icon = CUI_ICON_MAP_PIN; it.packIcon = "pin"; break;
            case TopicAction::Edit: it.icon = CUI_ICON_PENCIL; break;
            case TopicAction::Close: it.icon = CUI_ICON_LOCK; break;
            case TopicAction::Reopen: it.icon = CUI_ICON_UNLOCK; break;
            case TopicAction::HideGeneral: it.icon = CUI_ICON_EYE_OFF; break;
            case TopicAction::Delete: it.icon = CUI_ICON_TRASH_2; break;
            default: break;
        }
        m.items.push_back(it);
    }
    return m;
}

}  // namespace

// ------------------------------------------------------------- routing
bool showsTopics(const data::Chat &chat) { return chat.isForum; }

bool isSavedChat(const data::Chat &chat, const data::Session &session) {
    return chat.kind == "Saved" || (session.myUserId() != 0 && chat.id == session.myUserId());
}

bool showsSavedTopics(const View &v, const data::Chat &chat, const data::Session &session) {
    return isSavedChat(chat, session) && !v.viewAsMessages;
}

std::vector<int64_t> mockSenders(const data::Session &session, int64_t chatId) {
    std::vector<int64_t> senders;
    for (const auto &m : session.members(chatId))
        if (m.userId != session.myUserId() && m.name != "You") senders.push_back(m.userId);
    if (senders.empty()) senders = {101, 102, 103, 104};
    return senders;
}

void ensureTopics(View &v, const data::Chat &chat, data::Session &session, ApiWrap &api,
                  bool mock) {
    TopicList &l = v.lists[chat.id];
    l.chatId = chat.id;
    if (mock) {
        if (!l.loaded) l = mockTopics(chat.id, nowSec(), session, mockSenders(session, chat.id));
        return;
    }
    if (l.loading || (l.loaded && l.atEnd)) return;
    if (!l.loaded && l.error.empty()) {
        l.loading = true;
        v.pageExtra[chat.id] = api.client().send(topicsRequest(chat.id, "", 0, 0, 0));
    }
}

void ensureSaved(View &v, const data::Chat &chat, data::Session &session, ApiWrap &api,
                 bool mock) {
    if (mock) {
        if (!v.mockSeeded) {
            v.mock = mockSaved(chat.id, nowSec(), session);
            v.saved = v.mock.list;
            v.tags = v.mock.tags;
            v.mockSeeded = true;
        }
        return;
    }
    if (v.savedRequested) return;
    v.savedRequested = true;
    v.saved.loading = true;
    // Topics arrive as updateSavedMessagesTopic; the answer is Ok.
    op(v, api, loadSavedTopicsRequest(100), "load Saved Messages chats", chat.id, 0, 2);
    v.tagsExtra = api.client().send(tagsRequest(0));
}

void openTopic(sections::State &st, View &v, const data::Chat &chat, int32_t topicId,
               data::Session &session, ApiWrap &api, bool mock) {
    (void)api;
    TopicList *l = listOf(v, chat.id);
    const Topic *tp = l ? findTopic(*l, topicId) : nullptr;
    if (!tp) return;
    sections::Thread &t = st.thread;
    t = sections::Thread{};
    t.open = true;
    t.chatId = chat.id;
    t.sourceChatId = chat.id;
    // General takes no topic id on send (messages outside a topic).
    t.forumTopicId = tp->isGeneral ? 0 : tp->id;
    t.title = tp->name;
    t.subtitle = chat.title;
    t.closed = tp->isClosed;
    Rights r = rightsFor(chat);
    t.canSendClosed = canEdit(r, *tp);
    if (tp->isGeneral) {
        // General's history is the chat's own messages outside topics.
        t.forumTopicId = 0;
    }
    if (mock) {
        std::vector<int64_t> senders = mockSenders(session, chat.id);
        t.messages = mockTopicMessages(chat.id, *tp, nowSec(), senders);
        // The last message is the one the row previews: same sender.
        if (!t.messages.empty() && !tp->lastMine && !tp->lastSender.empty())
            for (int64_t id : senders)
                if (const data::Peer *p = session.peer(id);
                    p && p->name.rfind(tp->lastSender, 0) == 0)
                    t.messages.back().senderId = id;
        t.atStart = true;
    } else {
        t.loading = true;
        if (tp->isGeneral) t.forumTopicId = tp->id;  // pages with getForumTopicHistory(1)
    }
    if (Topic *mt = l ? findTopic(*l, topicId) : nullptr) mt->unread = 0;
}

void openSaved(sections::State &st, View &v, const data::Chat &chat, int64_t savedTopicId,
               int tagIndex, data::Session &session, ApiWrap &api, bool mock) {
    (void)session;
    (void)api;
    sections::Thread &t = st.thread;
    t = sections::Thread{};
    t.open = true;
    t.chatId = chat.id;
    t.sourceChatId = chat.id;
    t.savedMode = true;
    t.savedTopicId = savedTopicId;
    t.readOnly = true;
    const SavedTopic *s = savedTopicId ? findSaved(v.saved, savedTopicId) : nullptr;
    const Tag *tag = tagIndex >= 0 && tagIndex < (int)v.tags.size() ? &v.tags[(size_t)tagIndex]
                                                                     : nullptr;
    if (tag) t.savedTag = tagReaction(*tag);
    t.title = s ? s->title : (tag ? tagChip(*tag) : std::string("Saved Messages"));
    t.subtitle = tag && s ? tagChip(*tag) : std::string("Saved Messages");
    if (mock) {
        if (tag) t.messages = mockTagged(v.mock, *tag, savedTopicId);
        else if (auto it = v.mock.messages.find(savedTopicId); it != v.mock.messages.end())
            t.messages = it->second;
        t.atStart = true;
    } else {
        t.loading = true;
    }
}

void openCreateBox(View &v, int64_t chatId) {
    v.boxOpen = true;
    v.boxEdit = false;
    v.boxChat = chatId;
    v.boxTopic = 0;
    v.boxName[0] = 0;
    v.boxColor = 0;
    v.boxEmoji[0] = 0;
    v.boxError.clear();
    v.boxBusy = false;
}

void openEditBox(View &v, int64_t chatId, int32_t topicId) {
    TopicList *l = listOf(v, chatId);
    const Topic *t = l ? findTopic(*l, topicId) : nullptr;
    if (!t) return;
    v.boxOpen = true;
    v.boxEdit = true;
    v.boxChat = chatId;
    v.boxTopic = topicId;
    std::snprintf(v.boxName, sizeof v.boxName, "%s", t->name.c_str());
    v.boxColor = colorIndex(t->color);
    if (t->customEmojiId) std::snprintf(v.boxEmoji, sizeof v.boxEmoji, "%lld", (long long)t->customEmojiId);
    else v.boxEmoji[0] = 0;
    v.boxError.clear();
    v.boxBusy = false;
}

bool applyFrame(View &v, data::Session &session, const Json &frame) {
    const std::string type = frame.tdType();
    // ---- observed updates (never consumed)
    if (type == "updateForumTopicInfo" || type == "updateForumTopic" ||
        type == "updateNewMessage") {
        for (auto &kv : v.lists)
            if (kv.second.loaded) applyUpdate(kv.second, frame, session);
        return false;
    }
    if (type == "updateSavedMessagesTopic") {
        if (const Json *t = frame.find("topic")) applySavedTopic(v.saved, *t, session);
        v.saved.loading = false;
        return false;
    }
    if (type == "updateSavedMessagesTags") {
        const Json *id = frame.find("saved_messages_topic_id");
        if ((!id || id->asInt() == 0))
            if (const Json *tags = frame.find("tags")) v.tags = parseTags(*tags);
        return false;
    }
    if (type == "updateSupergroup") {
        // A chat that stops being a forum drops its list.
        if (const Json *sg = frame.find("supergroup"))
            if (const Json *f = sg->find("is_forum"); f && !f->asBool()) {
                int64_t sid = sg->find("id") ? sg->find("id")->asInt() : 0;
                for (const data::Chat &c : session.chats())
                    if (c.supergroupId == sid) v.lists.erase(c.id);
            }
        return false;
    }
    // ---- answers to our requests
    int64_t extra = extraOf(frame);
    if (extra == 0) return false;
    for (auto it = v.pageExtra.begin(); it != v.pageExtra.end(); ++it) {
        if (it->second != extra) continue;
        TopicList &l = v.lists[it->first];
        l.loading = false;
        if (type == "error") l.error = errorText(frame, "Couldn't load the topics.");
        else mergePage(l, frame, session);
        v.pageExtra.erase(it);
        return true;
    }
    if (extra == v.tagsExtra) {
        v.tagsExtra = 0;
        if (type != "error") v.tags = parseTags(frame);
        return true;
    }
    auto oit = v.ops.find(extra);
    if (oit == v.ops.end()) return false;
    View::Op o = oit->second;
    v.ops.erase(oit);
    if (type == "error") {
        v.toast = "Couldn't " + o.label + ": " + errorText(frame, "unknown error");
        if (o.kind == 1) {
            v.boxBusy = false;
            v.boxError = errorText(frame, "Couldn't create the topic.");
        }
        if (o.kind == 2) v.saved.loading = false;
        return true;
    }
    if (o.kind == 1) {
        // createForumTopic answers forumTopicInfo: add it at once.
        if (TopicList *l = listOf(v, o.chatId)) {
            Topic t;
            t.chatId = o.chatId;
            applyInfo(t, frame);
            t.order = nowSec();
            if (!findTopic(*l, t.id)) {
                l->topics.push_back(t);
                l->total++;
            }
            sortTopics(*l);
        }
        v.boxOpen = false;
        v.boxBusy = false;
        v.toast = "Topic created";
    } else if (o.kind == 3) {
        v.boxOpen = false;
        v.boxBusy = false;
        v.toast = "Topic saved";
    } else if (o.kind == 2) {
        v.saved.loaded = true;
        v.saved.loading = false;
    }
    return true;
}

// ------------------------------------------------------------- topics
Action drawTopics(cui_ctx *ui, View &v, const data::Chat &chat, data::Session &session,
                  ApiWrap &api, bool mock, bool dark, bool canManage) {
    Action act;
    ensureTopics(v, chat, session, api, mock);
    TopicList &l = v.lists[chat.id];
    const Rights r = rightsFor(chat);
    const fluid::FluidPalette &pal = fluid::fluid_palette(dark);
    (void)pal;

    headerBegin(ui);
    if (v.singlePane && iconButton(ui, CUI_ICON_CHEVRON_LEFT, "Back to chats")) act.back = true;
    cui_avatar_opts ao{};
    ao.size = 40;
    cui_avatar_ex(ui, chat.title.c_str(), &ao);
    headerTitle(ui, chat.title,
                l.loaded ? topicsCountLabel(l.total > 0 ? l.total : (int)l.topics.size())
                         : std::string("Loading topics…"));
    if (r.create && iconButton(ui, CUI_ICON_PLUS, "New topic")) openCreateBox(v, chat.id);
    if (canManage && iconButton(ui, CUI_ICON_SETTINGS, "Manage group")) act.manage = true;
    cui_box_end(ui);
    cui_separator(ui);

    // Search
    cui_box sb{};
    sb.width = CUI_FILL;
    sb.pad_x = 12;
    sb.pad_y = 8;
    cui_column_begin(ui, &sb);
    fluid::fluid_search_field(ui, "topic-search", v.search, sizeof v.search, "Search topics",
                              nullptr, false);
    cui_box_end(ui);

    if (!l.error.empty() && l.topics.empty()) {
        centeredNote(ui, "Couldn't load the topics: " + l.error);
        cui_box rb{};
        rb.width = CUI_FILL;
        rb.align = CUI_ALIGN_CENTER;
        cui_column_begin(ui, &rb);
        cui_button_opts bo{};
        bo.variant = CUI_BUTTON_SECONDARY;
        if (cui_button_ex(ui, "Retry", &bo)) l.error.clear();
        cui_box_end(ui);
        return act;
    }
    if (!l.loaded) {
        cui_box b{};
        b.width = CUI_FILL;
        b.pad = 24;
        b.align = CUI_ALIGN_CENTER;
        cui_column_begin(ui, &b);
        cui_spinner_opts so{};
        cui_spinner_ex(ui, 22, &so);
        cui_box_end(ui);
        return act;
    }
    std::vector<const Topic *> rows = visibleTopics(l, v.search, r.manage);
    cui_scroll_opts so{};
    so.id = "topic-list";
    so.width = CUI_FILL;
    so.height = CUI_FILL;
    so.pad = 6;
    cui_scroll_begin(ui, &so);
    if (rows.empty())
        centeredNote(ui, v.search[0] ? "No topics match your search."
                                     : (r.create ? "No topics yet. Create the first one."
                                                 : "No topics yet."));
    const int64_t now = nowSec();
    for (const Topic *tp : rows) {
        const Topic &t = *tp;
        std::string rid = "topic-row-" + std::to_string(t.id);
        fluid::FluidRowHit hit = fluid::fluid_flat_row_begin(ui, rid.c_str(), 64, false, 0);
        topicIcon(ui, t, 40);
        cui_box c2{};
        c2.width = CUI_FILL;
        c2.gap = 3;
        cui_column_begin(ui, &c2);
        cui_box r1{};
        r1.dir = CUI_ROW;
        r1.width = CUI_FILL;
        r1.gap = 5;
        r1.align = CUI_ALIGN_CENTER;
        cui_row_begin(ui, &r1);
        {
            cui_text_opts tt{};
            tt.font = CUI_FONT_MEDIUM;
            tt.size = 14;
            tt.color = t.isHidden ? CUI_COLOR_TEXT_MUTED : CUI_COLOR_FOREGROUND;
            tt.nowrap = true;
            cui_text_ex(ui, t.name.c_str(), &tt);
        }
        if (t.isClosed) cui_icon(ui, CUI_ICON_LOCK, 13, CUI_COLOR_TEXT_MUTED);
        if (t.isHidden) cui_icon(ui, CUI_ICON_EYE_OFF, 13, CUI_COLOR_TEXT_MUTED);
        cui_spacer(ui);
        text(ui, shortTime(t.lastDate, now), 12, CUI_COLOR_TEXT_MUTED, CUI_FONT_BODY, false);
        cui_box_end(ui);
        cui_box r2{};
        r2.dir = CUI_ROW;
        r2.width = CUI_FILL;
        r2.gap = 6;
        r2.align = CUI_ALIGN_CENTER;
        cui_row_begin(ui, &r2);
        text(ui, topicPreview(t), 13, CUI_COLOR_TEXT_SECONDARY);
        if (t.unreadMentions > 0) {
            cui_badge_opts b{};
            b.tone = CUI_TONE_ACCENT;
            b.solid = true;
            b.size = CUI_SIZE_SM;
            cui_badge_ex(ui, "@", &b);
        }
        if (t.unread > 0) unreadBadge(ui, t.unread, true);
        else if (t.isPinned) cui_icon(ui, CUI_ICON_MAP_PIN, 13, CUI_COLOR_TEXT_MUTED);
        cui_box_end(ui);
        cui_box_end(ui);  // c2
        fluid::fluid_flat_row_end(ui);
        if (hit.clicked) act.openTopic = t.id;
        if (hit.rightClicked) {
            v.menuChat = chat.id;
            v.menuTopic = t.id;
            v.menuPending = true;
        }
        if (v.menuChat == chat.id && v.menuTopic == t.id) {
            std::string mid = "topic-menu-" + std::to_string(t.id);
            if (v.menuPending) {
                cui_popover_open(ui, mid.c_str());
                v.menuPending = false;
            }
            if (cui_popover_is_open(ui, mid.c_str())) {
                int chosen = menu::drawPopoverMenu(ui, mid.c_str(), buildMenu(topicMenu(l, t, r)));
                if (chosen != 0) {
                    cui_popover_close(ui, mid.c_str());
                    v.menuTopic = 0;
                    if ((TopicAction)chosen == TopicAction::Open) act.openTopic = t.id;
                    else {
                        // Run after the loop (the list may change).
                        v.pendingAction = chosen;
                        v.pendingTopic = t.id;
                    }
                }
            }
        }
    }
    // Older pages (live).
    if (!mock && l.loaded && !l.atEnd && !l.loading && !v.search[0]) {
        cui_box mb{};
        mb.width = CUI_FILL;
        mb.align = CUI_ALIGN_CENTER;
        mb.pad = 8;
        cui_column_begin(ui, &mb);
        cui_button_opts bo{};
        bo.variant = CUI_BUTTON_GHOST;
        if (cui_button_ex(ui, "Show more topics", &bo)) {
            l.loading = true;
            v.pageExtra[chat.id] = api.client().send(nextPageRequest(l));
        }
        cui_box_end(ui);
    }
    cui_scroll_end(ui);
    return act;
}

// -------------------------------------------------------------- saved
Action drawSaved(cui_ctx *ui, View &v, const data::Chat &chat, data::Session &session,
                 ApiWrap &api, bool mock, bool dark) {
    (void)dark;
    Action act;
    ensureSaved(v, chat, session, api, mock);
    headerBegin(ui);
    if (v.singlePane && iconButton(ui, CUI_ICON_CHEVRON_LEFT, "Back to chats")) act.back = true;
    cui_avatar_opts ao{};
    ao.size = 40;
    cui_avatar_ex(ui, chat.title.c_str(), &ao);
    std::string sub = v.saved.topics.size() == 1 ? std::string("1 chat")
                                                 : std::to_string(v.saved.topics.size()) + " chats";
    headerTitle(ui, chat.title, sub);
    cui_button_opts vb{};
    vb.variant = CUI_BUTTON_GHOST;
    vb.size = CUI_SIZE_SM;
    vb.icon = CUI_ICON_LIST;
    if (cui_button_ex(ui, "View as messages", &vb)) v.viewAsMessages = true;
    cui_box_end(ui);
    cui_separator(ui);

    // Tag bar: a chip per tag (click filters across Saved Messages,
    // right-click renames).
    if (!v.tags.empty()) {
        cui_box tb{};
        tb.dir = CUI_ROW;
        tb.width = CUI_FILL;
        tb.gap = 6;
        tb.pad_x = 12;
        tb.pad_y = 8;
        tb.wrap = true;
        tb.align = CUI_ALIGN_CENTER;
        cui_row_begin(ui, &tb);
        cui_icon(ui, CUI_ICON_TAG, 14, CUI_COLOR_TEXT_MUTED);
        for (size_t i = 0; i < v.tags.size(); i++) {
            bool sel = false;
            cui_chip_opts co{};
            std::string label = tagChip(v.tags[i]) + "###tag" + std::to_string(i);
            if (cui_chip_ex(ui, label.c_str(), &sel, &co)) act.openTag = (int)i;
            std::string cm = "tag-menu-" + std::to_string(i);
            if (cui_context_menu_begin(ui, cm.c_str())) {
                cui_menu_item_opts mo{};
                mo.icon = CUI_ICON_PENCIL;
                if (cui_menu_item_ex(ui, v.tags[i].label.empty() ? "Add label" : "Edit label", &mo)) {
                    v.tagEditOpen = true;
                    v.tagEditIndex = (int)i;
                    std::snprintf(v.tagBuf, sizeof v.tagBuf, "%s", v.tags[i].label.c_str());
                }
                cui_menu_item_opts so{};
                so.icon = CUI_ICON_SEARCH;
                if (cui_menu_item_ex(ui, "Show tagged messages", &so)) act.openTag = (int)i;
                cui_context_menu_end(ui);
            }
        }
        cui_box_end(ui);
        cui_separator(ui);
    }

    cui_scroll_opts so{};
    so.id = "saved-topics";
    so.width = CUI_FILL;
    so.height = CUI_FILL;
    so.pad = 6;
    cui_scroll_begin(ui, &so);
    if (v.saved.topics.empty())
        centeredNote(ui, v.saved.loading ? "Loading…"
                                         : "Messages you save or forward here are grouped by "
                                           "the chat they came from.");
    const int64_t now = nowSec();
    for (const SavedTopic &t : v.saved.topics) {
        std::string rid = "saved-row-" + std::to_string(t.id);
        fluid::FluidRowHit hit = fluid::fluid_flat_row_begin(ui, rid.c_str(), 64, false, 0);
        if (t.kind == SavedKind::MyNotes) {
            cui_box c{};
            c.width = CUI_PX(40);
            c.height = CUI_PX(40);
            c.radius = 20;
            c.align = CUI_ALIGN_CENTER;
            c.justify = CUI_JUSTIFY_CENTER;
            c.bg = CUI_COLOR_ACCENT;
            cui_column_begin(ui, &c);
            cui_icon(ui, CUI_ICON_BOOKMARK, 20, CUI_RGB(0xFFFFFF));
            cui_box_end(ui);
        } else {
            cui_avatar_opts a{};
            a.size = 40;
            cui_avatar_ex(ui, t.title.c_str(), &a);
        }
        cui_box c2{};
        c2.width = CUI_FILL;
        c2.gap = 3;
        cui_column_begin(ui, &c2);
        cui_box r1{};
        r1.dir = CUI_ROW;
        r1.width = CUI_FILL;
        r1.gap = 5;
        r1.align = CUI_ALIGN_CENTER;
        cui_row_begin(ui, &r1);
        {
            cui_text_opts tt{};
            tt.font = CUI_FONT_MEDIUM;
            tt.size = 14;
            tt.color = CUI_COLOR_FOREGROUND;
            tt.nowrap = true;
            cui_text_ex(ui, t.title.c_str(), &tt);
        }
        cui_spacer(ui);
        text(ui, shortTime(t.lastDate, now), 12, CUI_COLOR_TEXT_MUTED, CUI_FONT_BODY, false);
        cui_box_end(ui);
        cui_box r2{};
        r2.dir = CUI_ROW;
        r2.width = CUI_FILL;
        r2.gap = 6;
        r2.align = CUI_ALIGN_CENTER;
        cui_row_begin(ui, &r2);
        text(ui, savedPreview(t), 13, CUI_COLOR_TEXT_SECONDARY);
        if (t.isPinned) cui_icon(ui, CUI_ICON_MAP_PIN, 13, CUI_COLOR_TEXT_MUTED);
        cui_box_end(ui);
        cui_box_end(ui);
        fluid::fluid_flat_row_end(ui);
        if (hit.clicked) act.openSaved = t.id;
        if (hit.rightClicked) {
            v.savedMenu = t.id;
            v.savedMenuPending = true;
        }
        if (v.savedMenu == t.id) {
            std::string mid = "saved-menu-" + std::to_string(t.id);
            if (v.savedMenuPending) {
                cui_popover_open(ui, mid.c_str());
                v.savedMenuPending = false;
            }
            if (cui_popover_is_open(ui, mid.c_str())) {
                menu::Menu m;
                menu::MenuItem open;
                open.label = "Open";
                open.icon = CUI_ICON_MESSAGE_SQUARE;
                open.action = 1;
                m.items.push_back(open);
                menu::MenuItem pin;
                pin.label = t.isPinned ? "Unpin" : "Pin";
                pin.icon = CUI_ICON_MAP_PIN;
                pin.packIcon = "pin";
                pin.action = 2;
                m.items.push_back(pin);
                menu::MenuItem del;
                del.label = "Delete chat…";
                del.icon = CUI_ICON_TRASH_2;
                del.destructive = true;
                del.action = 3;
                m.items.push_back(del);
                int chosen = menu::drawPopoverMenu(ui, mid.c_str(), m);
                if (chosen != 0) {
                    cui_popover_close(ui, mid.c_str());
                    v.savedMenu = 0;
                    if (chosen == 1) {
                        act.openSaved = t.id;
                    } else if (chosen == 2) {
                        bool pinNow = !t.isPinned;
                        if (mock) {
                            if (!togglePinnedSaved(v.saved, t.id))
                                v.toast = "You can pin up to " + std::to_string(kPinnedSavedMax) +
                                          " chats.";
                            else v.toast = pinNow ? "Pinned" : "Unpinned";
                        } else {
                            op(v, api, toggleSavedPinnedRequest(t.id, pinNow),
                               pinNow ? "pin the chat" : "unpin the chat");
                            v.toast = pinNow ? "Pinned" : "Unpinned";
                        }
                        break;  // the list changed
                    } else if (chosen == 3) {
                        v.confirmOpen = true;
                        v.confirmSaved = t.id;
                        v.confirmTopic = 0;
                        v.confirmChat = chat.id;
                    }
                }
            }
        }
    }
    cui_scroll_end(ui);
    return act;
}

// ------------------------------------------------------------ overlays
void drawOverlays(cui_ctx *ui, View &v, sections::State &st, data::Session &session,
                  ApiWrap &api, bool mock) {
    // A topic menu choice recorded during the list draw.
    if (v.pendingAction != 0) {
        TopicAction a = (TopicAction)v.pendingAction;
        v.pendingAction = 0;
        runTopicAction(v, a, v.menuChat, v.pendingTopic, st, session, api, mock);
    }
    // ---- create / edit box
    if (v.boxOpen) {
        cui_dialog_opts d{};
        d.width = 420;
        d.description = v.boxEdit ? "Rename the topic or change its emoji."
                                  : "Topics keep conversations on one subject together.";
        const char *title = v.boxEdit ? "Edit topic###forum-box" : "New topic###forum-box";
        if (cui_dialog_begin(ui, title, &v.boxOpen, &d)) {
            TopicList *l = listOf(v, v.boxChat);
            const Topic *editing = (v.boxEdit && l) ? findTopic(*l, v.boxTopic) : nullptr;
            const bool general = editing && editing->isGeneral;
            // Preview
            Topic preview;
            preview.name = v.boxName[0] ? v.boxName : "Topic";
            preview.color = v.boxEdit && editing ? editing->color
                                                 : iconColors()[(size_t)v.boxColor % iconColors().size()];
            preview.isGeneral = general;
            cui_box pr{};
            pr.dir = CUI_ROW;
            pr.gap = 12;
            pr.align = CUI_ALIGN_CENTER;
            pr.width = CUI_FILL;
            cui_row_begin(ui, &pr);
            topicIcon(ui, preview, 44);
            cui_input_opts io{};
            io.label = "Topic name";
            io.placeholder = "What do you want to discuss?";
            io.width = CUI_FILL;
            io.autofocus = true;
            cui_input_ex(ui, "forum-box-name", v.boxName, sizeof v.boxName, &io);
            cui_box_end(ui);
            if (!general) {
                if (!v.boxEdit) {
                    text(ui, "Icon colour", 12, CUI_COLOR_TEXT_SECONDARY);
                    cui_box cr{};
                    cr.dir = CUI_ROW;
                    cr.gap = 10;
                    cui_row_begin(ui, &cr);
                    const auto &cols = iconColors();
                    for (size_t i = 0; i < cols.size(); i++) {
                        cui_button_opts cb{};
                        cb.variant = CUI_BUTTON_GHOST;
                        cb.color = CUI_RGB(cols[i]);
                        cb.selected = (int)i == v.boxColor;
                        std::string tip = "Colour " + std::to_string(i + 1);
                        cb.tooltip = tip.c_str();
                        cui_push_id_int(ui, (int)i);
                        if (cui_icon_button_ex(ui, (int)i == v.boxColor ? CUI_ICON_CIRCLE_CHECK
                                                                        : CUI_ICON_CIRCLE,
                                               &cb))
                            v.boxColor = (int)i;
                        cui_pop_id(ui);
                    }
                    cui_box_end(ui);
                } else {
                    cui_text_opts no{};
                    no.size = 12;
                    no.color = CUI_COLOR_TEXT_MUTED;
                    no.width = CUI_FILL;
                    cui_text_ex(ui,
                                "The colour is set when a topic is created; only its emoji "
                                "can change.",
                                &no);
                }
                cui_input_opts eo{};
                eo.label = "Custom emoji id (optional)";
                eo.placeholder = "e.g. 5434144690511290129";
                eo.width = CUI_FILL;
                cui_input_ex(ui, "forum-box-emoji", v.boxEmoji, sizeof v.boxEmoji, &eo);
            }
            std::string err = nameError(v.boxName);
            if (!v.boxError.empty()) text(ui, v.boxError, 12, CUI_COLOR_DANGER);
            else if (v.boxName[0] && !err.empty()) text(ui, err, 12, CUI_COLOR_DANGER);
            cui_dialog_footer_begin(ui);
            cui_button_opts cancel{};
            cancel.variant = CUI_BUTTON_GHOST;
            if (cui_button_ex(ui, "Cancel", &cancel)) v.boxOpen = false;
            cui_button_opts ok{};
            ok.variant = CUI_BUTTON_PRIMARY;
            ok.disabled = !err.empty();
            ok.loading = v.boxBusy;
            if (cui_button_ex(ui, v.boxEdit ? "Save" : "Create", &ok)) {
                std::string name = cleanName(v.boxName);
                int64_t emoji = std::strtoll(v.boxEmoji, nullptr, 10);
                if (!v.boxEdit) {
                    uint32_t color = iconColors()[(size_t)v.boxColor % iconColors().size()];
                    if (mock) {
                        if (l) {
                            Topic t;
                            t.chatId = v.boxChat;
                            int32_t maxId = 1;
                            for (const Topic &x : l->topics) maxId = std::max(maxId, x.id);
                            t.id = maxId + 1;
                            t.name = name;
                            t.color = color;
                            t.customEmojiId = emoji;
                            t.isOutgoing = true;
                            t.creationDate = nowSec();
                            t.lastDate = t.creationDate;
                            t.order = t.creationDate;
                            l->topics.push_back(t);
                            l->total++;
                            sortTopics(*l);
                        }
                        v.boxOpen = false;
                        v.toast = "Topic created";
                    } else {
                        v.boxBusy = true;
                        v.boxError.clear();
                        op(v, api, createTopicRequest(v.boxChat, name, color, emoji),
                           "create the topic", v.boxChat, 0, 1);
                    }
                } else if (editing) {
                    bool editIcon = !general && emoji != editing->customEmojiId;
                    if (mock) {
                        if (Topic *t = findTopic(*l, v.boxTopic)) {
                            t->name = name;
                            if (editIcon) t->customEmojiId = emoji;
                        }
                        v.boxOpen = false;
                        v.toast = "Topic saved";
                    } else {
                        v.boxBusy = true;
                        op(v, api, editTopicRequest(v.boxChat, v.boxTopic, name, editIcon, emoji),
                           "save the topic", v.boxChat, v.boxTopic, 3);
                    }
                    if (st.thread.open && st.thread.chatId == v.boxChat &&
                        (st.thread.forumTopicId == v.boxTopic || (general && st.thread.forumTopicId == 0)))
                        st.thread.title = name;
                }
            }
            cui_dialog_footer_end(ui);
            cui_dialog_end(ui);
        }
    }
    // ---- delete confirmation (topic or Saved Messages chat)
    if (v.confirmOpen) {
        ConfirmText ct;
        std::string name;
        if (v.confirmSaved) {
            const SavedTopic *s = findSaved(v.saved, v.confirmSaved);
            name = s ? s->title : std::string("this chat");
            ct = deleteSavedConfirm(name);
        } else {
            TopicList *l = listOf(v, v.confirmChat);
            const Topic *t = l ? findTopic(*l, v.confirmTopic) : nullptr;
            name = t ? t->name : std::string("this topic");
            ct = deleteTopicConfirm(name);
        }
        cui_dialog_opts d{};
        d.width = 400;
        d.description = ct.body.c_str();
        std::string title = ct.title + "###forum-confirm";
        if (cui_dialog_begin(ui, title.c_str(), &v.confirmOpen, &d)) {
            cui_dialog_footer_begin(ui);
            cui_button_opts cancel{};
            cancel.variant = CUI_BUTTON_GHOST;
            if (cui_button_ex(ui, "Cancel", &cancel)) v.confirmOpen = false;
            cui_button_opts del{};
            del.variant = CUI_BUTTON_DANGER;
            if (cui_button_ex(ui, ct.action.c_str(), &del)) {
                if (v.confirmSaved) {
                    if (mock) {
                        removeSaved(v.saved, v.confirmSaved);
                        v.mock.messages.erase(v.confirmSaved);
                    } else {
                        op(v, api, deleteSavedHistoryRequest(v.confirmSaved), "delete the chat");
                    }
                    if (st.thread.open && st.thread.savedTopicId == v.confirmSaved)
                        sections::closeThread(st);
                    v.toast = "Chat deleted";
                } else {
                    if (mock) {
                        if (TopicList *l = listOf(v, v.confirmChat)) {
                            l->topics.erase(std::remove_if(l->topics.begin(), l->topics.end(),
                                                           [&](const Topic &t) {
                                                               return t.id == v.confirmTopic;
                                                           }),
                                            l->topics.end());
                            l->pinnedOrder.erase(std::remove(l->pinnedOrder.begin(),
                                                             l->pinnedOrder.end(), v.confirmTopic),
                                                 l->pinnedOrder.end());
                            l->total = std::max(0, l->total - 1);
                        }
                    } else {
                        op(v, api, deleteTopicRequest(v.confirmChat, v.confirmTopic),
                           "delete the topic", v.confirmChat, v.confirmTopic);
                        if (TopicList *l = listOf(v, v.confirmChat)) {
                            l->topics.erase(std::remove_if(l->topics.begin(), l->topics.end(),
                                                           [&](const Topic &t) {
                                                               return t.id == v.confirmTopic;
                                                           }),
                                            l->topics.end());
                            l->total = std::max(0, l->total - 1);
                        }
                    }
                    if (st.thread.open && st.thread.chatId == v.confirmChat &&
                        st.thread.forumTopicId == v.confirmTopic)
                        sections::closeThread(st);
                    v.toast = "Topic deleted";
                }
                v.confirmOpen = false;
            }
            cui_dialog_footer_end(ui);
            cui_dialog_end(ui);
        }
    }
    // ---- tag label box
    if (v.tagEditOpen && v.tagEditIndex >= 0 && v.tagEditIndex < (int)v.tags.size()) {
        Tag &tag = v.tags[(size_t)v.tagEditIndex];
        cui_dialog_opts d{};
        d.width = 380;
        d.description = "A label helps you find tagged messages. Up to 12 characters.";
        std::string title = "Tag " + (tag.emoji.empty() ? std::string("label") : tag.emoji) +
                            "###forum-tag";
        if (cui_dialog_begin(ui, title.c_str(), &v.tagEditOpen, &d)) {
            cui_input_opts io{};
            io.label = "Label";
            io.placeholder = "e.g. Ideas";
            io.width = CUI_FILL;
            io.autofocus = true;
            cui_input_ex(ui, "forum-tag-label", v.tagBuf, sizeof v.tagBuf, &io);
            std::string err = tagLabelError(v.tagBuf);
            if (!err.empty()) text(ui, err, 12, CUI_COLOR_DANGER);
            cui_dialog_footer_begin(ui);
            cui_button_opts cancel{};
            cancel.variant = CUI_BUTTON_GHOST;
            if (cui_button_ex(ui, "Cancel", &cancel)) v.tagEditOpen = false;
            cui_button_opts ok{};
            ok.variant = CUI_BUTTON_PRIMARY;
            ok.disabled = !err.empty();
            if (cui_button_ex(ui, "Save", &ok)) {
                if (!mock) op(v, api, setTagLabelRequest(tag, v.tagBuf), "rename the tag");
                tag.label = cleanName(v.tagBuf);
                v.toast = "Tag saved";
                v.tagEditOpen = false;
            }
            cui_dialog_footer_end(ui);
            cui_dialog_end(ui);
        }
    }
}

void syncThread(View &v, sections::State &st) {
    sections::Thread &t = st.thread;
    if (!t.open || t.savedMode) return;
    TopicList *l = listOf(v, t.chatId);
    if (!l) return;
    for (Topic &tp : l->topics) {
        bool match = tp.isGeneral ? (t.forumTopicId == 0 || t.forumTopicId == tp.id) && t.title == tp.name
                                  : tp.id == t.forumTopicId;
        if (!match) continue;
        t.closed = tp.isClosed;
        if (!t.messages.empty()) {
            const data::Message &m = t.messages.back();
            if (m.id != tp.lastMessageId && m.date >= tp.lastDate) {
                tp.lastMessageId = m.id;
                tp.lastDate = m.date;
                tp.lastText = m.text;
                tp.lastMine = m.mine;
            }
        }
        return;
    }
}

}  // namespace telim::forum
