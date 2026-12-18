// Telim — scheduled messages, pinned list, reply threads (batch 5).
// See sections.h.
#include "sections.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>

#include <cui/cui_icons.h>

#include "ui/fluid/theme.h"
#include "ui/history_view.h"

namespace telim::sections {

namespace {

Json obj(const char *type) {
    Json j = Json::makeObj();
    j.set("@type", Json::makeStr(type));
    return j;
}

Json formatted(const std::string &text) {
    Json f = obj("formattedText");
    f.set("text", Json::makeStr(text));
    f.set("entities", Json::makeArr());
    return f;
}

struct tm localOf(int64_t t) {
    time_t tt = (time_t)t;
    struct tm out {};
    localtime_r(&tt, &out);
    return out;
}

long dayNumber(int64_t t) {
    struct tm l = localOf(t);
    // Days since epoch in local time (good enough for "today/tomorrow").
    struct tm mid = l;
    mid.tm_hour = 12;
    mid.tm_min = 0;
    mid.tm_sec = 0;
    return (long)(mktime(&mid) / 86400);
}

std::string hhmm(int64_t t) {
    struct tm l = localOf(t);
    char b[8];
    std::snprintf(b, sizeof b, "%02d:%02d", l.tm_hour, l.tm_min);
    return b;
}

const char *kMonths[] = {"January", "February", "March", "April", "May", "June",
                         "July", "August", "September", "October", "November",
                         "December"};
const char *kDays[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};

void text(cui_ctx *ui, const std::string &s, float size, cui_color color,
          cui_font font = CUI_FONT_BODY, bool nowrap = true) {
    cui_text_opts o{};
    o.font = font;
    o.size = size;
    o.color = color;
    o.nowrap = nowrap;
    o.width = CUI_FILL;
    cui_text_ex(ui, s.c_str(), &o);
}

bool hasId(const std::vector<data::Message> &v, int64_t id) {
    for (const auto &m : v)
        if (m.id == id) return true;
    return false;
}

int64_t extraOf(const Json &frame) {
    const Json *e = frame.find("@extra");
    return e ? e->asInt() : 0;
}

}  // namespace

// ------------------------------------------------------------ requests
Json scheduledMessagesRequest(int64_t chatId) {
    Json r = obj("getChatScheduledMessages");
    r.set("chat_id", Json::makeInt(chatId));
    return r;
}

Json sendNowRequest(int64_t chatId, int64_t messageId) {
    Json r = obj("editMessageSchedulingState");
    r.set("chat_id", Json::makeInt(chatId));
    r.set("message_id", Json::makeInt(messageId));
    r.set("scheduling_state", Json());
    return r;
}

Json rescheduleRequest(int64_t chatId, int64_t messageId, int32_t date,
                       bool whenOnline) {
    Json r = obj("editMessageSchedulingState");
    r.set("chat_id", Json::makeInt(chatId));
    r.set("message_id", Json::makeInt(messageId));
    if (whenOnline) {
        r.set("scheduling_state", obj("messageSchedulingStateSendWhenOnline"));
    } else {
        Json s = obj("messageSchedulingStateSendAtDate");
        s.set("send_date", Json::makeInt(date));
        s.set("repeat_period", Json::makeInt(0));
        r.set("scheduling_state", std::move(s));
    }
    return r;
}

Json deleteMessagesRequest(int64_t chatId, const std::vector<int64_t> &ids) {
    Json r = obj("deleteMessages");
    r.set("chat_id", Json::makeInt(chatId));
    Json a = Json::makeArr();
    for (int64_t id : ids) a.push(Json::makeInt(id));
    r.set("message_ids", std::move(a));
    r.set("revoke", Json::makeBool(true));
    return r;
}

Json editTextRequest(int64_t chatId, int64_t messageId, const std::string &t) {
    Json r = obj("editMessageText");
    r.set("chat_id", Json::makeInt(chatId));
    r.set("message_id", Json::makeInt(messageId));
    r.set("reply_markup", Json());
    Json c = obj("inputMessageText");
    c.set("text", formatted(t));
    c.set("link_preview_options", Json());
    c.set("clear_draft", Json::makeBool(false));
    r.set("input_message_content", std::move(c));
    return r;
}

Json pinnedListRequest(int64_t chatId, int64_t fromMessageId, int limit) {
    Json r = obj("searchChatMessages");
    r.set("chat_id", Json::makeInt(chatId));
    r.set("topic_id", Json());
    r.set("query", Json::makeStr(""));
    r.set("sender_id", Json());
    r.set("from_message_id", Json::makeInt(fromMessageId));
    r.set("offset", Json::makeInt(0));
    r.set("limit", Json::makeInt(limit));
    r.set("filter", obj("searchMessagesFilterPinned"));
    return r;
}

Json unpinRequest(int64_t chatId, int64_t messageId) {
    Json r = obj("unpinChatMessage");
    r.set("chat_id", Json::makeInt(chatId));
    r.set("message_id", Json::makeInt(messageId));
    return r;
}

Json unpinAllRequest(int64_t chatId) {
    Json r = obj("unpinAllChatMessages");
    r.set("chat_id", Json::makeInt(chatId));
    return r;
}

Json messageThreadRequest(int64_t chatId, int64_t messageId) {
    Json r = obj("getMessageThread");
    r.set("chat_id", Json::makeInt(chatId));
    r.set("message_id", Json::makeInt(messageId));
    return r;
}

Json threadHistoryRequest(int64_t chatId, int64_t messageId,
                          int64_t fromMessageId, int limit) {
    Json r = obj("getMessageThreadHistory");
    r.set("chat_id", Json::makeInt(chatId));
    r.set("message_id", Json::makeInt(messageId));
    r.set("from_message_id", Json::makeInt(fromMessageId));
    r.set("offset", Json::makeInt(0));
    r.set("limit", Json::makeInt(limit));
    return r;
}

Json forumTopicHistoryRequest(int64_t chatId, int32_t forumTopicId,
                              int64_t fromMessageId, int limit) {
    Json r = obj("getForumTopicHistory");
    r.set("chat_id", Json::makeInt(chatId));
    r.set("forum_topic_id", Json::makeInt(forumTopicId));
    r.set("from_message_id", Json::makeInt(fromMessageId));
    r.set("offset", Json::makeInt(0));
    r.set("limit", Json::makeInt(limit));
    return r;
}

Json savedTopicHistoryRequest(int64_t savedTopicId, int64_t fromMessageId, int limit) {
    Json r = obj("getSavedMessagesTopicHistory");
    r.set("saved_messages_topic_id", Json::makeInt(savedTopicId));
    r.set("from_message_id", Json::makeInt(fromMessageId));
    r.set("offset", Json::makeInt(0));
    r.set("limit", Json::makeInt(limit));
    return r;
}

Json searchSavedRequest(int64_t savedTopicId, const Json &tag, const std::string &query,
                        int64_t fromMessageId, int limit) {
    Json r = obj("searchSavedMessages");
    r.set("saved_messages_topic_id", Json::makeInt(savedTopicId));
    r.set("tag", tag);
    r.set("query", Json::makeStr(query));
    r.set("from_message_id", Json::makeInt(fromMessageId));
    r.set("offset", Json::makeInt(0));
    r.set("limit", Json::makeInt(limit));
    return r;
}

Json threadPageRequest(const Thread &t, int64_t fromMessageId, int limit) {
    if (t.savedMode) {
        if (t.savedTag.isObject())
            return searchSavedRequest(t.savedTopicId, t.savedTag, "", fromMessageId, limit);
        return savedTopicHistoryRequest(t.savedTopicId, fromMessageId, limit);
    }
    if (t.forumTopicId != 0)
        return forumTopicHistoryRequest(t.chatId, t.forumTopicId, fromMessageId, limit);
    return threadHistoryRequest(t.sourceChatId, t.sourceMessageId, fromMessageId, limit);
}

// --------------------------------------------------------- scheduled
std::string scheduledWhen(const data::Message &m, int64_t now) {
    if (m.sendWhenOnline) return "When online";
    if (m.scheduleDate <= 0) return "Scheduled";
    long d = dayNumber(m.scheduleDate), today = dayNumber(now);
    std::string t = hhmm(m.scheduleDate);
    if (d == today) return "Today at " + t;
    if (d == today + 1) return "Tomorrow at " + t;
    struct tm l = localOf(m.scheduleDate);
    char b[64];
    std::snprintf(b, sizeof b, "%s, %d %.3s at %s", kDays[l.tm_wday], l.tm_mday,
                  kMonths[l.tm_mon], t.c_str());
    return b;
}

std::string scheduledDayLabel(const data::Message &m, int64_t now) {
    if (m.sendWhenOnline) return "When online";
    long d = dayNumber(m.scheduleDate), today = dayNumber(now);
    if (d == today) return "Today";
    if (d == today + 1) return "Tomorrow";
    struct tm l = localOf(m.scheduleDate);
    struct tm n = localOf(now);
    char b[48];
    if (l.tm_year == n.tm_year)
        std::snprintf(b, sizeof b, "%d %s", l.tm_mday, kMonths[l.tm_mon]);
    else
        std::snprintf(b, sizeof b, "%d %s %d", l.tm_mday, kMonths[l.tm_mon],
                      l.tm_year + 1900);
    return b;
}

std::string previewText(const data::Message &m) {
    std::string t;
    if (m.poll.valid) t = (m.poll.quiz ? "Quiz: " : "Poll: ") + m.poll.question;
    else if (m.checklist.valid) t = "Checklist: " + m.checklist.title;
    else if (m.hasMedia()) {
        std::string k = m.media.kind;
        std::string label = k == "photo" ? "Photo" : k == "video" ? "Video"
                          : k == "voice" ? "Voice message" : k == "audio" ? "Audio"
                          : k == "sticker" ? "Sticker" : k == "animation" ? "GIF"
                          : "File";
        t = m.media.caption.empty() ? label : label + ", " + m.media.caption;
    } else {
        t = m.text;
    }
    for (char &c : t)
        if (c == '\n' || c == '\r') c = ' ';
    return t;
}

// ------------------------------------------------------------- thread
std::string threadTitle(const Thread &t) {
    if (!t.title.empty()) return t.title;
    std::string base = t.comments ? "Comments" : "Replies";
    if (t.replyCount <= 0) return base;
    return base + " · " + std::to_string(t.replyCount);
}

void applyThreadInfo(Thread &t, data::Session &session, const Json &info) {
    t.chatId = info.find("chat_id") ? info.find("chat_id")->asInt() : t.chatId;
    t.threadId = info.find("message_thread_id") ? info.find("message_thread_id")->asInt()
                                                 : t.threadId;
    if (const Json *ri = info.find("reply_info"); ri && ri->isObject())
        if (const Json *rc = ri->find("reply_count")) t.replyCount = (int)rc->asInt();
    // `messages`: the root message(s) of the thread, newest first; the
    // oldest one is the thread root (the channel post's copy in the
    // discussion group).
    if (const Json *ms = info.find("messages"); ms && ms->isArray() && !ms->arr.empty()) {
        data::Message root = session.parseMessage(ms->arr.back());
        if (root.id != 0) {
            t.root = root;
            t.hasRoot = true;
        }
    }
    t.error.clear();
}

void applyThreadHistory(Thread &t, data::Session &session, const Json &messages) {
    const Json *arr = messages.isArray() ? &messages : messages.find("messages");
    int added = 0;
    if (arr && arr->isArray())
        for (const Json &j : arr->arr) {
            data::Message m = session.parseMessage(j);
            if (m.id == 0 || (t.hasRoot && m.id == t.root.id) || m.id == t.threadId)
                continue;
            if (hasId(t.messages, m.id)) continue;
            t.messages.push_back(m);
            added++;
        }
    std::sort(t.messages.begin(), t.messages.end(),
              [](const data::Message &a, const data::Message &b) { return a.id < b.id; });
    if (added == 0) t.atStart = true;
    t.loading = false;
}

bool observeThreadMessage(Thread &t, data::Session &session, const Json &message) {
    if (!t.open || t.chatId == 0) return false;
    const Json *cid = message.find("chat_id");
    if (!cid || cid->asInt() != t.chatId) return false;
    data::Message m = session.parseMessage(message);
    if (t.savedMode) {
        if (m.id == 0 || m.savedTopicId != t.savedTopicId || t.savedTag.isObject()) return false;
    } else if (t.forumTopicId != 0) {
        if (m.id == 0 || m.scheduled || m.forumTopicId != t.forumTopicId) return false;
    } else if (m.id == 0 || m.scheduled || m.threadId != t.threadId || m.id == t.threadId) {
        return false;
    }
    if (hasId(t.messages, m.id)) return false;
    t.messages.push_back(m);
    t.replyCount++;
    return true;
}

data::Chat threadChat(const Thread &t, const data::Session &session) {
    data::Chat c;
    c.id = t.chatId != 0 ? t.chatId : t.sourceChatId;
    c.kind = "Group";  // sender names + avatars on incoming bubbles
    if (const data::Chat *src = session.chat(t.chatId))
        c.title = src->title;
    if (t.hasRoot) c.messages.push_back(t.root);
    for (const auto &m : t.messages) c.messages.push_back(m);
    c.historyLoaded = true;
    c.historyAtStart = t.atStart;
    c.historyAtEnd = true;
    return c;
}

// --------------------------------------------------------------- state
void openScheduled(State &st, int64_t chatId, data::Session &session,
                   ApiWrap &api, bool mock) {
    st.scheduledOpen = true;
    st.scheduledChatId = chatId;
    st.scheduledError.clear();
    st.editId = 0;
    st.deleteId = 0;
    if (mock) {
        st.scheduledLoading = false;
        return;
    }
    (void)session;
    st.scheduledLoading = true;
    st.scheduledExtra = api.client().send(scheduledMessagesRequest(chatId));
}

void openPinned(State &st, int64_t chatId, data::Session &session,
                ApiWrap &api, bool mock) {
    st.pinnedOpen = true;
    st.pinnedChatId = chatId;
    st.pinnedError.clear();
    st.pinned.clear();
    if (mock) {
        if (const data::Chat *c = session.chat(chatId))
            for (auto it = c->messages.rbegin(); it != c->messages.rend(); ++it)
                if (it->isPinned) st.pinned.push_back(*it);
        st.pinnedLoading = false;
        return;
    }
    st.pinnedLoading = true;
    st.pinnedExtra = api.client().send(pinnedListRequest(chatId, 0, 100));
}

void openThread(State &st, int64_t chatId, int64_t messageId,
                data::Session &session, ApiWrap &api, bool mock) {
    Thread &t = st.thread;
    t = Thread{};
    t.open = true;
    t.sourceChatId = chatId;
    t.sourceMessageId = messageId;
    const data::Chat *c = session.chat(chatId);
    t.comments = c && c->kind == "Channel";
    const data::Message *src = nullptr;
    if (c)
        for (const auto &m : c->messages)
            if (m.id == messageId) src = &m;
    if (src) {
        t.root = *src;
        t.hasRoot = true;
        t.replyCount = src->replyCount;
    }
    t.view.threadRootId = messageId;
    if (mock) {
        t.chatId = chatId;
        t.threadId = messageId;
        std::vector<int64_t> senders;
        for (const auto &m : session.members(chatId))
            if (m.userId != session.myUserId() && m.name != "You") senders.push_back(m.userId);
        if (senders.empty()) senders = {101, 102, 103, 104};
        t.messages = mockThreadReplies(chatId, messageId, t.replyCount,
                                       src ? src->date : (int64_t)std::time(nullptr),
                                       senders);
        t.atStart = true;
        return;
    }
    t.loading = true;
    t.infoExtra = api.client().send(messageThreadRequest(chatId, messageId));
}

void closeThread(State &st) { st.thread = Thread{}; }

bool applyFrame(State &st, data::Session &session, const Json &frame) {
    const std::string type = frame.tdType();
    // ---- observed updates (never consumed)
    if (type == "updateNewMessage") {
        if (const Json *m = frame.find("message")) observeThreadMessage(st.thread, session, *m);
        return false;
    }
    if (type == "updateMessageSendSucceeded" && st.thread.open) {
        const Json *m = frame.find("message");
        const Json *old = frame.find("old_message_id");
        if (m && old) {
            data::Message nm = session.parseMessage(*m);
            for (auto &tm : st.thread.messages)
                if (tm.id == old->asInt()) tm = nm;
        }
        return false;
    }
    if (type == "updateDeleteMessages") {
        const Json *cid = frame.find("chat_id");
        const Json *ids = frame.find("message_ids");
        if (cid && ids && ids->isArray()) {
            for (const Json &i : ids->arr) {
                int64_t id = i.asInt();
                if (cid->asInt() == st.pinnedChatId)
                    st.pinned.erase(std::remove_if(st.pinned.begin(), st.pinned.end(),
                                                   [&](const data::Message &m) {
                                                       return m.id == id;
                                                   }),
                                    st.pinned.end());
                if (cid->asInt() == st.thread.chatId)
                    st.thread.messages.erase(
                        std::remove_if(st.thread.messages.begin(), st.thread.messages.end(),
                                       [&](const data::Message &m) { return m.id == id; }),
                        st.thread.messages.end());
            }
        }
        return false;
    }
    if (type == "updatePoll" && st.thread.open) {
        data::Message::Poll p;
        if (const Json *pj = frame.find("poll"); pj && data::parsePoll(*pj, p)) {
            for (auto &m : st.thread.messages)
                if (m.poll.valid && m.poll.id == p.id) m.poll = p;
            if (st.thread.root.poll.valid && st.thread.root.poll.id == p.id)
                st.thread.root.poll = p;
        }
        return false;
    }
    // ---- responses to our requests
    int64_t extra = extraOf(frame);
    if (extra == 0) return false;
    if (extra == st.scheduledExtra) {
        st.scheduledExtra = 0;
        st.scheduledLoading = false;
        if (type == "error") {
            const Json *m = frame.find("message");
            st.scheduledError = m ? m->asString() : "Couldn't load scheduled messages.";
        } else {
            session.setScheduledMessages(st.scheduledChatId, frame);
        }
        return true;
    }
    if (extra == st.pinnedExtra) {
        st.pinnedExtra = 0;
        st.pinnedLoading = false;
        if (type == "error") {
            const Json *m = frame.find("message");
            st.pinnedError = m ? m->asString() : "Couldn't load pinned messages.";
        } else if (const Json *ms = frame.find("messages"); ms && ms->isArray()) {
            for (const Json &j : ms->arr) {
                data::Message m = session.parseMessage(j);
                if (m.id != 0 && !hasId(st.pinned, m.id)) st.pinned.push_back(m);
            }
        }
        return true;
    }
    if (extra == st.thread.infoExtra) {
        st.thread.infoExtra = 0;
        if (type == "error") {
            const Json *m = frame.find("message");
            st.thread.error = m ? m->asString() : "Couldn't open the thread.";
            st.thread.loading = false;
        } else {
            applyThreadInfo(st.thread, session, frame);
            st.thread.view.threadRootId = st.thread.hasRoot ? st.thread.root.id : 0;
        }
        return true;
    }
    if (extra == st.thread.historyExtra) {
        st.thread.historyExtra = 0;
        if (type == "error") {
            const Json *m = frame.find("message");
            st.thread.error = m ? m->asString() : "Couldn't load replies.";
            st.thread.loading = false;
        } else {
            applyThreadHistory(st.thread, session, frame);
        }
        return true;
    }
    for (size_t i = 0; i < st.ops.size(); i++) {
        if (st.ops[i].first != extra) continue;
        std::string label = st.ops[i].second;
        st.ops.erase(st.ops.begin() + (long)i);
        if (type == "error") {
            const Json *m = frame.find("message");
            st.toast = "Couldn't " + label + (m ? ": " + m->asString() : std::string());
        } else if (label.rfind("send", 0) == 0 || label.rfind("reschedule", 0) == 0 ||
                   label.rfind("edit", 0) == 0 || label.rfind("delete", 0) == 0) {
            // The scheduled list changed on the server: reload it.
            if (st.scheduledOpen && st.scheduledExtra == 0) st.scheduledExtra = -1;
        }
        return true;
    }
    return false;
}

// ---------------------------------------------------------------- drawing
namespace {

void sendOp(State &st, ApiWrap &api, const Json &req, const std::string &label) {
    st.ops.emplace_back(api.client().send(req), label);
}

void iconButton(cui_ctx *ui, const char *icon, const char *tip, bool *clicked,
                bool danger = false) {
    cui_button_opts b{};
    b.variant = CUI_BUTTON_GHOST;
    b.size = CUI_SIZE_SM;
    b.tooltip = tip;
    if (danger) b.color = CUI_COLOR_DANGER;
    *clicked = cui_icon_button_ex(ui, icon, &b);
}

std::string senderName(const data::Session &session, const data::Message &m) {
    if (m.mine) return "You";
    const data::Peer *p = session.peer(m.senderId);
    return p && !p->name.empty() ? p->name : std::string("Message");
}

}  // namespace

Result drawSections(cui_ctx *ui, State &st, data::Session &session,
                    ApiWrap &api, bool mock) {
    Result res;
    const int64_t now = (int64_t)std::time(nullptr);
    // A reload asked for by a finished op.
    if (st.scheduledExtra == -1) {
        st.scheduledExtra = api.client().send(scheduledMessagesRequest(st.scheduledChatId));
    }

    // ------------------------------------------------- scheduled section
    if (st.scheduledOpen) {
        const data::Chat *chat = session.chat(st.scheduledChatId);
        const std::vector<data::Message> &list = session.scheduledMessages(st.scheduledChatId);
        cui_dialog_opts d{};
        d.width = 500;
        d.description = chat ? chat->title.c_str() : nullptr;
        std::string title = "Scheduled messages";
        if (!list.empty()) title += " · " + std::to_string(list.size());
        if (cui_dialog_begin(ui, title.c_str(), &st.scheduledOpen, &d)) {
            if (st.scheduledLoading && list.empty()) {
                cui_spinner_opts so{};
                cui_spinner_ex(ui, 20, &so);
            } else if (!st.scheduledError.empty() && list.empty()) {
                text(ui, "Couldn't load scheduled messages.", 14, CUI_COLOR_FOREGROUND);
                text(ui, st.scheduledError, 12, CUI_COLOR_TEXT_SECONDARY, CUI_FONT_BODY, false);
                cui_button_opts rb{};
                rb.variant = CUI_BUTTON_SECONDARY;
                if (cui_button_ex(ui, "Retry", &rb)) openScheduled(st, st.scheduledChatId, session, api, mock);
            } else if (list.empty()) {
                cui_empty_opts eo{};
                eo.icon = CUI_ICON_CLOCK;
                eo.description = "Schedule a message from the send options next to the "
                                 "message field.";
                cui_empty_state_ex(ui, "No scheduled messages", &eo);
            }
            cui_scroll_opts sc{};
            sc.id = "scheduled-list";
            sc.width = CUI_FILL;
            sc.height = CUI_PX(list.empty() ? 0 : std::min(380.0f, 34.0f + 74.0f * (float)list.size()));
            sc.gap = 2;
            cui_scroll_begin(ui, &sc);
            std::string lastDay;
            for (const data::Message &m : list) {
                std::string day = scheduledDayLabel(m, now);
                if (day != lastDay) {
                    cui_text_opts lo{};
                    lo.font = CUI_FONT_MEDIUM;
                    lo.size = 12;
                    lo.color = CUI_COLOR_TEXT_SECONDARY;
                    cui_text_ex(ui, day.c_str(), &lo);
                    lastDay = day;
                }
                cui_push_id_int(ui, (int)(m.id & 0x7fffffff));
                cui_box r{};
                r.dir = CUI_ROW;
                r.width = CUI_FILL;
                r.gap = 10;
                r.align = CUI_ALIGN_CENTER;
                r.pad_x = 4;
                r.pad_y = 6;
                cui_row_begin(ui, &r);
                cui_box col{};
                col.width = CUI_FILL;
                col.gap = 2;
                cui_column_begin(ui, &col);
                text(ui, m.sendWhenOnline ? std::string("When online") : hhmm(m.scheduleDate),
                     12, CUI_COLOR_ACCENT, CUI_FONT_MEDIUM);
                if (st.editId == m.id) {
                    cui_input_opts io{};
                    io.width = CUI_FILL;
                    io.height = 64;
                    cui_textarea_ex(ui, "scheduled-edit", st.editBuf, sizeof st.editBuf, &io);
                } else {
                    text(ui, previewText(m), 14, CUI_COLOR_FOREGROUND, CUI_FONT_BODY, false);
                }
                cui_box_end(ui);
                if (st.editId == m.id) {
                    cui_button_opts sb{};
                    sb.variant = CUI_BUTTON_PRIMARY;
                    sb.size = CUI_SIZE_SM;
                    if (cui_button_ex(ui, "Save", &sb)) {
                        std::string t = st.editBuf;
                        if (!t.empty()) {
                            if (mock) {
                                if (data::Message *sm = session.findScheduled(m.chatId, m.id))
                                    sm->text = t;
                            } else {
                                sendOp(st, api, editTextRequest(m.chatId, m.id, t), "edit the message");
                            }
                        }
                        st.editId = 0;
                    }
                    cui_button_opts cb{};
                    cb.variant = CUI_BUTTON_GHOST;
                    cb.size = CUI_SIZE_SM;
                    if (cui_button_ex(ui, "Cancel", &cb)) st.editId = 0;
                } else {
                    bool sendNow = false, resched = false, edit = false, del = false;
                    iconButton(ui, CUI_ICON_SEND, "Send now", &sendNow);
                    iconButton(ui, CUI_ICON_CLOCK, "Reschedule", &resched);
                    if (!m.hasMedia() && !m.poll.valid && !m.checklist.valid)
                        iconButton(ui, CUI_ICON_PENCIL, "Edit", &edit);
                    iconButton(ui, CUI_ICON_TRASH_2, "Delete", &del, true);
                    if (sendNow) {
                        if (mock) {
                            data::Message sent = m;
                            sent.scheduled = false;
                            sent.scheduleDate = 0;
                            sent.date = now;
                            int64_t cid = m.chatId, mid = m.id;
                            session.removeScheduled(cid, mid);
                            session.addMessage(cid, sent);
                            st.toast = "Message sent";
                            cui_box_end(ui);
                            cui_pop_id(ui);
                            break;  // the list changed under us
                        }
                        sendOp(st, api, sendNowRequest(m.chatId, m.id), "send the message");
                    }
                    if (resched) {
                        st.reschedule = completion::SchedulePickerState{};
                        st.reschedule.open = true;
                        st.reschedule.chatId = m.chatId;
                        st.reschedule.text = previewText(m);
                        st.rescheduleId = m.id;
                    }
                    if (edit) {
                        st.editId = m.id;
                        std::snprintf(st.editBuf, sizeof st.editBuf, "%s", m.text.c_str());
                    }
                    if (del) st.deleteId = m.id;
                }
                cui_box_end(ui);
                cui_pop_id(ui);
            }
            cui_scroll_end(ui);
            cui_dialog_end(ui);
        }
        // Reschedule picker (the completion tranche's schedule dialog).
        if (st.reschedule.open) {
            int64_t date = completion::drawSchedulePicker(ui, st.reschedule);
            if (date != 0 && st.rescheduleId != 0) {
                if (mock) {
                    if (data::Message *sm = session.findScheduled(st.scheduledChatId,
                                                                  st.rescheduleId)) {
                        data::Message copy = *sm;
                        copy.scheduleDate = (int32_t)date;
                        copy.sendWhenOnline = false;
                        session.upsertScheduled(copy);
                    }
                    st.toast = "Message rescheduled";
                } else {
                    sendOp(st, api,
                           rescheduleRequest(st.scheduledChatId, st.rescheduleId, (int32_t)date),
                           "reschedule the message");
                }
                st.rescheduleId = 0;
            }
        }
        // Delete confirmation.
        if (st.deleteId != 0) {
            bool open = true;
            cui_dialog_opts dd{};
            dd.width = 380;
            if (cui_dialog_begin(ui, "Delete scheduled message?", &open, &dd)) {
                text(ui, "It won't be sent and is removed for everyone.", 14,
                     CUI_COLOR_TEXT_SECONDARY, CUI_FONT_BODY, false);
                cui_dialog_footer_begin(ui);
                cui_button_opts cb{};
                cb.variant = CUI_BUTTON_GHOST;
                if (cui_button_ex(ui, "Cancel", &cb)) open = false;
                cui_button_opts ok{};
                ok.variant = CUI_BUTTON_DANGER;
                if (cui_button_ex(ui, "Delete", &ok)) {
                    if (mock)
                        session.removeScheduled(st.scheduledChatId, st.deleteId);
                    else
                        sendOp(st, api, deleteMessagesRequest(st.scheduledChatId, {st.deleteId}),
                               "delete the message");
                    open = false;
                }
                cui_dialog_footer_end(ui);
                cui_dialog_end(ui);
            }
            if (!open) st.deleteId = 0;
        }
    }

    // ---------------------------------------------------- pinned section
    if (st.pinnedOpen) {
        const data::Chat *chat = session.chat(st.pinnedChatId);
        const bool canPin = chat && history::canPinIn(*chat);
        cui_dialog_opts d{};
        d.width = 480;
        d.description = chat ? chat->title.c_str() : nullptr;
        std::string title = "Pinned messages";
        if (!st.pinned.empty()) title += " · " + std::to_string(st.pinned.size());
        if (cui_dialog_begin(ui, title.c_str(), &st.pinnedOpen, &d)) {
            if (st.pinnedLoading && st.pinned.empty()) {
                cui_spinner_opts so{};
                cui_spinner_ex(ui, 20, &so);
            } else if (!st.pinnedError.empty() && st.pinned.empty()) {
                text(ui, "Couldn't load pinned messages.", 14, CUI_COLOR_FOREGROUND);
                text(ui, st.pinnedError, 12, CUI_COLOR_TEXT_SECONDARY, CUI_FONT_BODY, false);
            } else if (st.pinned.empty()) {
                cui_empty_opts eo{};
                eo.icon = CUI_ICON_MAP_PIN;
                eo.description = "Pin a message from its menu to keep it at the top.";
                cui_empty_state_ex(ui, "No pinned messages", &eo);
            }
            cui_scroll_opts sc{};
            sc.id = "pinned-list";
            sc.width = CUI_FILL;
            sc.height = CUI_PX(st.pinned.empty() ? 0 : std::min(380.0f, 8.0f + 58.0f * (float)st.pinned.size()));
            sc.gap = 2;
            cui_scroll_begin(ui, &sc);
            int64_t unpinNow = 0;
            for (const data::Message &m : st.pinned) {
                cui_push_id_int(ui, (int)(m.id & 0x7fffffff));
                cui_box r{};
                r.dir = CUI_ROW;
                r.width = CUI_FILL;
                r.gap = 10;
                r.align = CUI_ALIGN_CENTER;
                r.pad_x = 4;
                r.pad_y = 6;
                cui_row_begin(ui, &r);
                std::string who = senderName(session, m);
                cui_avatar_opts ao{};
                ao.size = 32;
                cui_avatar_ex(ui, who.c_str(), &ao);
                cui_box col{};
                col.width = CUI_FILL;
                col.gap = 1;
                cui_column_begin(ui, &col);
                std::string head = who;
                if (m.date > 0) head += " · " + scheduledDayLabel(
                    [&] { data::Message x = m; x.scheduleDate = (int32_t)m.date; return x; }(),
                    now) + " " + hhmm(m.date);
                text(ui, head, 12, CUI_COLOR_TEXT_SECONDARY, CUI_FONT_MEDIUM);
                text(ui, previewText(m), 14, CUI_COLOR_FOREGROUND);
                cui_box_end(ui);
                bool go = false, un = false;
                iconButton(ui, CUI_ICON_ARROW_LEFT, "Show in chat", &go);
                if (canPin) iconButton(ui, CUI_ICON_X, "Unpin", &un);
                cui_box_end(ui);
                cui_pop_id(ui);
                if (go) {
                    res.jumpToMessageId = m.id;
                    st.pinnedOpen = false;
                }
                if (un) unpinNow = m.id;
            }
            cui_scroll_end(ui);
            if (unpinNow != 0) {
                if (mock) {
                    session.applyMessageIsPinned(st.pinnedChatId, unpinNow, false);
                } else {
                    sendOp(st, api, unpinRequest(st.pinnedChatId, unpinNow), "unpin the message");
                }
                st.pinned.erase(std::remove_if(st.pinned.begin(), st.pinned.end(),
                                               [&](const data::Message &m) {
                                                   return m.id == unpinNow;
                                               }),
                                st.pinned.end());
                res.unpinned.push_back(unpinNow);
            }
            cui_dialog_footer_begin(ui);
            if (canPin && !st.pinned.empty()) {
                cui_button_opts ub{};
                ub.variant = CUI_BUTTON_GHOST;
                ub.color = CUI_COLOR_DANGER;
                if (cui_button_ex(ui, "Unpin all", &ub)) st.unpinAllOpen = true;
            }
            cui_button_opts cb{};
            cb.variant = CUI_BUTTON_SECONDARY;
            if (cui_button_ex(ui, "Close", &cb)) st.pinnedOpen = false;
            cui_dialog_footer_end(ui);
            cui_dialog_end(ui);
        }
        if (st.unpinAllOpen) {
            cui_dialog_opts dd{};
            dd.width = 400;
            std::string t = "Unpin all " + std::to_string(st.pinned.size()) + " messages?";
            if (cui_dialog_begin(ui, t.c_str(), &st.unpinAllOpen, &dd)) {
                text(ui, "Every pinned message in this chat is unpinned for everyone.", 14,
                     CUI_COLOR_TEXT_SECONDARY, CUI_FONT_BODY, false);
                cui_dialog_footer_begin(ui);
                cui_button_opts cb{};
                cb.variant = CUI_BUTTON_GHOST;
                if (cui_button_ex(ui, "Cancel", &cb)) st.unpinAllOpen = false;
                cui_button_opts ok{};
                ok.variant = CUI_BUTTON_DANGER;
                if (cui_button_ex(ui, "Unpin all", &ok)) {
                    if (mock)
                        session.clearAllPinned(st.pinnedChatId);
                    else
                        sendOp(st, api, unpinAllRequest(st.pinnedChatId), "unpin all messages");
                    st.pinned.clear();
                    res.unpinnedAll = true;
                    st.unpinAllOpen = false;
                    st.pinnedOpen = false;
                }
                cui_dialog_footer_end(ui);
                cui_dialog_end(ui);
            }
        }
    }
    return res;
}

Result drawThread(cui_ctx *ui, State &st, data::Session &session, ApiWrap &api,
                  bool mock, bool dark) {
    Result res;
    Thread &t = st.thread;
    if (!t.open) return res;
    const fluid::FluidPalette &pal = fluid::fluid_palette(dark);
    // Live: first history page once the thread info is in.
    if (!mock && t.infoExtra == 0 && t.historyExtra == 0 && (t.chatId != 0 || t.savedMode) &&
        t.messages.empty() && !t.atStart && t.error.empty()) {
        t.historyExtra = api.client().send(threadPageRequest(t, 0, 50));
    }
    // Header (66px, like the chat header): Back, title, chat name.
    cui_box hdr{};
    hdr.dir = CUI_ROW;
    hdr.gap = 10;
    hdr.pad_x = 16;
    hdr.height = CUI_PX(66);
    hdr.width = CUI_FILL;
    hdr.align = CUI_ALIGN_CENTER;
    hdr.bg = CUI_COLOR_SURFACE;
    cui_row_begin(ui, &hdr);
    cui_button_opts bb{};
    bb.variant = CUI_BUTTON_GHOST;
    bb.tooltip = "Back to the chat";
    bool back = cui_icon_button_ex(ui, CUI_ICON_ARROW_LEFT, &bb);
    cui_box tc{};
    tc.width = CUI_FILL;
    tc.gap = 0;
    cui_column_begin(ui, &tc);
    text(ui, threadTitle(t), 15, CUI_COLOR_FOREGROUND, CUI_FONT_MEDIUM);
    const data::Chat *src = session.chat(t.sourceChatId);
    text(ui, !t.subtitle.empty() ? t.subtitle : (src ? src->title : std::string()), 12,
         CUI_COLOR_TEXT_SECONDARY);
    cui_box_end(ui);
    cui_box_end(ui);
    cui_separator(ui);
    if (back || (cui_key_pressed(ui, CUI_KEY_ESCAPE) && !cui_wants_keyboard(ui))) {
        closeThread(st);
        return res;
    }
    // Body.
    if (!t.error.empty() && t.messages.empty() && !t.hasRoot) {
        cui_empty_opts eo{};
        eo.icon = CUI_ICON_CIRCLE_ALERT;
        eo.description = t.error.c_str();
        cui_empty_state_ex(ui, "Couldn't open the thread", &eo);
        return res;
    }
    data::Chat chat = threadChat(t, session);
    t.view.connected = !mock;
    history::drawMessageList(ui, session, chat, t.view, res.threadAction);
    history::HistoryAction &a = res.threadAction;
    // Older replies.
    if (a.pageDirection == 0 && !t.atStart) {
        if (!mock && t.historyExtra == 0 && !t.messages.empty())
            t.historyExtra = api.client().send(
                threadPageRequest(t, t.messages.front().id, 50));
        else if (mock)
            t.atStart = true;
    }
    a.pageDirection = -1;
    if (t.messages.empty() && !t.loading) {
        cui_box hint{};
        hint.width = CUI_FILL;
        hint.pad_y = 6;
        hint.align = CUI_ALIGN_CENTER;
        cui_column_begin(ui, &hint);
        const char *empty = t.savedMode ? (t.savedTag.isObject() ? "No messages with this tag."
                                                                 : "No saved messages here.")
                            : t.forumTopicId != 0 ? "No messages in this topic yet."
                            : t.comments ? "No comments yet. Be the first." : "No replies yet.";
        text(ui, empty, 13, CUI_COLOR_TEXT_SECONDARY);
        cui_box_end(ui);
    }
    // Reply bar.
    if (t.view.replyToId != 0) {
        cui_box rb{};
        rb.dir = CUI_ROW;
        rb.width = CUI_FILL;
        rb.pad_x = 16;
        rb.pad_y = 6;
        rb.gap = 8;
        rb.align = CUI_ALIGN_CENTER;
        rb.bg = CUI_COLOR_SURFACE;
        cui_row_begin(ui, &rb);
        std::string q;
        for (const auto &m : chat.messages)
            if (m.id == t.view.replyToId) q = previewText(m);
        text(ui, "Reply: " + q, 12, CUI_COLOR_ACCENT, CUI_FONT_MEDIUM);
        cui_button_opts xb{};
        xb.variant = CUI_BUTTON_GHOST;
        xb.size = CUI_SIZE_SM;
        xb.tooltip = "Cancel reply";
        if (cui_icon_button_ex(ui, CUI_ICON_X, &xb)) t.view.replyToId = 0;
        cui_box_end(ui);
    }
    if (t.readOnly) return res;
    if (t.closed && !t.canSendClosed) {
        // Closed topic: only admins with Manage topics and the topic's
        // creator may post (forumTopicInfo.is_closed).
        cui_box cb{};
        cb.width = CUI_FILL;
        cb.pad_y = 14;
        cb.align = CUI_ALIGN_CENTER;
        cb.bg = CUI_COLOR_SURFACE;
        cui_column_begin(ui, &cb);
        cui_text_opts co{};
        co.size = 13;
        co.color = CUI_COLOR_TEXT_SECONDARY;
        co.align = CUI_TEXT_CENTER;
        co.width = CUI_FILL;
        cui_text_ex(ui, "The topic is closed. Only admins can send messages.", &co);
        cui_box_end(ui);
        return res;
    }
    // Composer (Fluid: field + 52px round send; inset on the chat bg).
    cui_box comp{};
    comp.dir = CUI_ROW;
    comp.width = CUI_FILL;
    comp.pad_x = 16;
    comp.pad_y = 10;
    comp.gap = 10;
    comp.align = CUI_ALIGN_CENTER;
    cui_row_begin(ui, &comp);
    cui_input_opts io{};
    io.placeholder = t.forumTopicId != 0 ? "Message" : t.comments ? "Comment" : "Reply";
    io.width = CUI_FILL;
    int flags = cui_input_ex(ui, "thread-composer", t.draft, sizeof t.draft, &io);
    cui_button_opts sb{};
    sb.variant = CUI_BUTTON_PRIMARY;
    sb.tooltip = "Send";
    sb.disabled = t.draft[0] == '\0' || (t.chatId == 0 && !mock);
    bool send = cui_icon_button_ex(ui, CUI_ICON_SEND, &sb) ||
                ((flags & CUI_SUBMITTED) && !sb.disabled);
    cui_box_end(ui);
    (void)pal;
    if (send) {
        std::string txt = t.draft;
        if (mock) {
            data::Message m;
            static int64_t next = 5000;
            m.id = ++next;
            m.chatId = t.chatId;
            m.mine = true;
            m.text = txt;
            m.date = (int64_t)std::time(nullptr);
            m.threadId = t.threadId;
            m.forumTopicId = t.forumTopicId;
            m.replyToId = t.view.replyToId;
            t.messages.push_back(m);
            t.replyCount++;
        } else {
            SendOptions opts;
            opts.threadId = t.threadId;
            opts.forumTopicId = t.forumTopicId;
            opts.replyToMessageId = t.view.replyToId;
            api.sendText(t.chatId, txt, opts);
        }
        t.draft[0] = '\0';
        t.view.replyToId = 0;
        t.view.view.anchor.stickToBottom = true;
    }
    return res;
}

// ---------------------------------------------------------------- mock
void seedMockScheduled(data::Session &session, int64_t chatId, int64_t now) {
    struct tm l = localOf(now);
    auto at = [&](int dayOffset, int h, int m) {
        struct tm x = l;
        x.tm_mday += dayOffset;
        x.tm_hour = h;
        x.tm_min = m;
        x.tm_sec = 0;
        return (int32_t)mktime(&x);
    };
    auto msg = [&](int64_t id, const char *t, int32_t date, bool online) {
        data::Message m;
        m.id = id;
        m.chatId = chatId;
        m.mine = true;
        m.text = t;
        m.date = now;
        m.scheduled = true;
        m.scheduleDate = online ? 0 : date;
        m.sendWhenOnline = online;
        session.upsertScheduled(m);
    };
    msg(9001, "Reminder: tickets go on sale at 10:00 sharp", at(1, 9, 30), false);
    msg(9002, "Happy birthday, Maya! 🎂", at(2, 8, 0), false);
    msg(9003, "Don't forget the passports", at(5, 18, 45), false);
    msg(9004, "Landed — call me when you're up", 0, true);
    // One later today only when it is still early enough to be in the future.
    if (l.tm_hour < 22) msg(9000, "Running 10 minutes late, order without me", at(0, 23, 0), false);
}

std::vector<data::Message> mockThreadReplies(int64_t chatId, int64_t rootId, int count,
                                             int64_t now,
                                             const std::vector<int64_t> &senders) {
    static const char *kTexts[] = {
        "Count me in!",
        "Can we do Saturday instead of Friday?",
        "I'll bring the speaker 🎶",
        "Saturday works for me too",
        "Booked the table for 8",
        "Who's driving?",
        "I can take three people",
        "Perfect, see you all there",
    };
    std::vector<data::Message> out;
    count = std::max(0, std::min(count, 8));
    for (int i = 0; i < count; i++) {
        data::Message m;
        m.id = rootId * 100 + 1 + i;
        m.chatId = chatId;
        m.senderId = senders.empty() ? 0 : senders[i % senders.size()];
        m.mine = false;
        m.text = kTexts[i];
        m.date = now + 60 * (i + 1) * 7;
        m.threadId = rootId;
        out.push_back(m);
    }
    return out;
}

}  // namespace telim::sections
