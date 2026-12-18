// Telim — forum topics and Saved Messages topics, logic (batch 7).
// See forum.h.
#include "forum.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <ctime>

namespace telim::forum {

namespace {

Json obj(const char *type) {
    Json j = Json::makeObj();
    j.set("@type", Json::makeStr(type));
    return j;
}
int64_t gInt(const Json &o, const char *k, int64_t fb = 0) {
    const Json *v = o.find(k);
    return v ? v->asInt(fb) : fb;
}
std::string gStr(const Json &o, const char *k) {
    const Json *v = o.find(k);
    return v ? v->asString() : std::string();
}
bool gBool(const Json &o, const char *k, bool fb = false) {
    const Json *v = o.find(k);
    return v ? v->asBool(fb) : fb;
}
int64_t senderOf(const Json *s) {
    if (!s || !s->isObject()) return 0;
    if (s->tdType() == "messageSenderUser") return gInt(*s, "user_id");
    if (s->tdType() == "messageSenderChat") return gInt(*s, "chat_id");
    return 0;
}
std::string peerName(const data::Session &session, int64_t id) {
    if (id == 0) return {};
    if (const data::Peer *p = session.peer(id); p && !p->name.empty()) return p->name;
    if (const data::Chat *c = session.chat(id); c && !c->title.empty()) return c->title;
    return "User " + std::to_string(id);
}
std::string firstName(const std::string &name) {
    size_t sp = name.find(' ');
    return sp == std::string::npos ? name : name.substr(0, sp);
}
std::string lowerAscii(std::string s) {
    for (char &c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}
std::string oneLine(std::string s) {
    for (char &c : s)
        if (c == '\n' || c == '\r' || c == '\t') c = ' ';
    return s;
}
std::string messagePreview(const data::Message &m) {
    std::string t = oneLine(m.text);
    if (!t.empty()) return t;
    if (!m.kind.empty() && m.kind != "Text") return m.kind;
    return "Message";
}
void fillLast(Topic &t, const data::Message &m, const data::Session &session) {
    t.lastMessageId = m.id;
    t.lastDate = m.date;
    t.lastText = messagePreview(m);
    t.lastMine = m.mine || (m.senderId != 0 && m.senderId == session.myUserId());
    t.lastSender = t.lastMine ? std::string() : firstName(peerName(session, m.senderId));
}

}  // namespace

// ------------------------------------------------------------ icons
const std::vector<uint32_t> &iconColors() {
    static const std::vector<uint32_t> k = {0x6FB9F0, 0xFFD67E, 0xCB86DB,
                                            0x8EEE98, 0xFF93B2, 0xFB6F5F};
    return k;
}

int colorIndex(uint32_t rgb) {
    const auto &c = iconColors();
    for (size_t i = 0; i < c.size(); i++)
        if (c[i] == rgb) return (int)i;
    return 0;
}

std::string iconLetter(const std::string &name, bool general) {
    if (general) return "#";
    size_t i = 0;
    while (i < name.size() && std::isspace((unsigned char)name[i])) i++;
    if (i >= name.size()) return "?";
    unsigned char c = (unsigned char)name[i];
    size_t len = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
    std::string out = name.substr(i, len);
    if (len == 1) out[0] = (char)std::toupper(c);
    return out;
}

// ----------------------------------------------------------- topics
void applyInfo(Topic &t, const Json &info) {
    if (info.find("chat_id")) t.chatId = gInt(info, "chat_id");
    t.id = (int32_t)gInt(info, "forum_topic_id", t.id);
    if (info.find("name")) t.name = gStr(info, "name");
    if (const Json *ic = info.find("icon"); ic && ic->isObject()) {
        t.color = (uint32_t)gInt(*ic, "color", t.color) & 0xFFFFFF;
        t.customEmojiId = gInt(*ic, "custom_emoji_id");
    }
    t.creationDate = gInt(info, "creation_date", t.creationDate);
    if (const Json *c = info.find("creator_id")) t.creatorId = senderOf(c);
    t.isGeneral = gBool(info, "is_general");
    t.isOutgoing = gBool(info, "is_outgoing");
    t.isClosed = gBool(info, "is_closed");
    t.isHidden = gBool(info, "is_hidden");
    if (t.isGeneral && t.name.empty()) t.name = "General";
}

Topic parseTopic(const Json &ft, data::Session &session) {
    Topic t;
    if (const Json *info = ft.find("info"); info && info->isObject()) applyInfo(t, *info);
    t.order = gInt(ft, "order");
    t.isPinned = gBool(ft, "is_pinned");
    t.unread = (int)gInt(ft, "unread_count");
    t.unreadMentions = (int)gInt(ft, "unread_mention_count");
    t.unreadReactions = (int)gInt(ft, "unread_reaction_count");
    if (const Json *lm = ft.find("last_message"); lm && lm->isObject()) {
        data::Message m = session.parseMessage(*lm);
        if (m.id != 0) fillLast(t, m, session);
    }
    return t;
}

void sortTopics(TopicList &l) {
    std::map<int32_t, int> pinRank;
    for (size_t i = 0; i < l.pinnedOrder.size(); i++) pinRank[l.pinnedOrder[i]] = (int)i;
    std::stable_sort(l.topics.begin(), l.topics.end(), [&](const Topic &a, const Topic &b) {
        if (a.isPinned != b.isPinned) return a.isPinned;
        if (a.isPinned) {
            auto ia = pinRank.find(a.id), ib = pinRank.find(b.id);
            int ra = ia == pinRank.end() ? 1 << 20 : ia->second;
            int rb = ib == pinRank.end() ? 1 << 20 : ib->second;
            if (ra != rb) return ra < rb;
        }
        int64_t oa = a.order ? a.order : a.lastDate, ob = b.order ? b.order : b.lastDate;
        if (oa != ob) return oa > ob;
        return a.id > b.id;
    });
}

void mergePage(TopicList &l, const Json &page, data::Session &session) {
    l.loading = false;
    l.loaded = true;
    l.error.clear();
    l.total = (int)gInt(page, "total_count", l.total);
    int added = 0;
    if (const Json *arr = page.find("topics"); arr && arr->isArray())
        for (const Json &j : arr->arr) {
            Topic t = parseTopic(j, session);
            if (t.id == 0 && !t.isGeneral) continue;
            if (t.chatId == 0) t.chatId = l.chatId;
            if (Topic *old = findTopic(l, t.id)) {
                *old = t;
            } else {
                l.topics.push_back(t);
                added++;
            }
            if (t.isPinned &&
                std::find(l.pinnedOrder.begin(), l.pinnedOrder.end(), t.id) == l.pinnedOrder.end())
                l.pinnedOrder.push_back(t.id);
        }
    l.nextOffsetDate = (int32_t)gInt(page, "next_offset_date");
    l.nextOffsetMessageId = gInt(page, "next_offset_message_id");
    l.nextOffsetTopicId = (int32_t)gInt(page, "next_offset_forum_topic_id");
    if (added == 0 || (l.nextOffsetDate == 0 && l.nextOffsetMessageId == 0 &&
                       l.nextOffsetTopicId == 0) ||
        (l.total > 0 && (int)l.topics.size() >= l.total))
        l.atEnd = true;
    sortTopics(l);
}

std::vector<const Topic *> visibleTopics(const TopicList &l, const std::string &query,
                                         bool showHidden) {
    std::vector<const Topic *> out;
    const std::string q = lowerAscii(query);
    for (const Topic &t : l.topics) {
        if (t.isGeneral && t.isHidden && !showHidden) continue;
        if (!q.empty() && lowerAscii(t.name).find(q) == std::string::npos) continue;
        out.push_back(&t);
    }
    return out;
}

const Topic *findTopic(const TopicList &l, int32_t id) {
    for (const Topic &t : l.topics)
        if (t.id == id) return &t;
    return nullptr;
}
Topic *findTopic(TopicList &l, int32_t id) {
    for (Topic &t : l.topics)
        if (t.id == id) return &t;
    return nullptr;
}

bool applyUpdate(TopicList &l, const Json &u, data::Session &session) {
    const std::string type = u.tdType();
    if (type == "updateForumTopicInfo") {
        const Json *info = u.find("info");
        if (!info || gInt(*info, "chat_id") != l.chatId) return false;
        int32_t id = (int32_t)gInt(*info, "forum_topic_id");
        Topic *t = findTopic(l, id);
        if (!t) {
            Topic n;
            n.chatId = l.chatId;
            applyInfo(n, *info);
            n.order = n.creationDate;
            l.topics.push_back(n);
            l.total++;
        } else {
            applyInfo(*t, *info);
        }
        sortTopics(l);
        return true;
    }
    if (type == "updateForumTopic") {
        if (gInt(u, "chat_id") != l.chatId) return false;
        Topic *t = findTopic(l, (int32_t)gInt(u, "forum_topic_id"));
        if (!t) return false;
        bool pinned = gBool(u, "is_pinned");
        if (pinned != t->isPinned) {
            t->isPinned = pinned;
            auto it = std::find(l.pinnedOrder.begin(), l.pinnedOrder.end(), t->id);
            if (pinned && it == l.pinnedOrder.end()) l.pinnedOrder.insert(l.pinnedOrder.begin(), t->id);
            if (!pinned && it != l.pinnedOrder.end()) l.pinnedOrder.erase(it);
        }
        t->unreadMentions = (int)gInt(u, "unread_mention_count", t->unreadMentions);
        t->unreadReactions = (int)gInt(u, "unread_reaction_count", t->unreadReactions);
        // Reading up to the last message clears the counter.
        if (gInt(u, "last_read_inbox_message_id") >= t->lastMessageId && t->lastMessageId != 0)
            t->unread = 0;
        sortTopics(l);
        return true;
    }
    if (type == "updateNewMessage") {
        const Json *m = u.find("message");
        if (!m || gInt(*m, "chat_id") != l.chatId) return false;
        data::Message msg = session.parseMessage(*m);
        if (msg.id == 0 || msg.scheduled) return false;
        // Messages outside a topic belong to General (forum_topic_id 1).
        int32_t id = msg.forumTopicId != 0 ? msg.forumTopicId : 1;
        Topic *t = findTopic(l, id);
        if (!t) return false;
        fillLast(*t, msg, session);
        if (!t->lastMine) t->unread++;
        t->order = std::max(t->order + 1, msg.date);
        sortTopics(l);
        return true;
    }
    return false;
}

std::vector<int32_t> pinnedIds(const TopicList &l) {
    std::vector<int32_t> out;
    for (const Topic &t : l.topics)
        if (t.isPinned) out.push_back(t.id);
    return out;
}

std::vector<int32_t> movePinned(const TopicList &l, int32_t id, int delta) {
    std::vector<int32_t> ids = pinnedIds(l);
    auto it = std::find(ids.begin(), ids.end(), id);
    if (it == ids.end()) return ids;
    long i = it - ids.begin();
    long j = i + delta;
    if (j < 0 || j >= (long)ids.size()) return ids;
    std::swap(ids[(size_t)i], ids[(size_t)j]);
    return ids;
}

void applyPinnedOrder(TopicList &l, const std::vector<int32_t> &ids) {
    l.pinnedOrder = ids;
    for (Topic &t : l.topics)
        t.isPinned = std::find(ids.begin(), ids.end(), t.id) != ids.end();
    sortTopics(l);
}

std::string topicPreview(const Topic &t) {
    if (t.lastMessageId == 0 && t.lastText.empty()) return "No messages yet";
    if (t.lastMine) return "You: " + t.lastText;
    if (!t.lastSender.empty()) return t.lastSender + ": " + t.lastText;
    return t.lastText;
}

std::string shortTime(int64_t date, int64_t now) {
    if (date <= 0) return {};
    time_t a = (time_t)date, b = (time_t)now;
    struct tm la {}, lb {};
    localtime_r(&a, &la);
    localtime_r(&b, &lb);
    char buf[32];
    if (la.tm_year == lb.tm_year && la.tm_yday == lb.tm_yday) {
        std::snprintf(buf, sizeof buf, "%02d:%02d", la.tm_hour, la.tm_min);
        return buf;
    }
    if (now - date < 6 * 86400 && now >= date) {
        static const char *kDay[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
        return kDay[la.tm_wday];
    }
    static const char *kMon[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                 "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    std::snprintf(buf, sizeof buf, "%d %s", la.tm_mday, kMon[la.tm_mon]);
    return buf;
}

std::string topicsCountLabel(int total) {
    if (total == 1) return "1 topic";
    return std::to_string(std::max(0, total)) + " topics";
}

// ------------------------------------------------------------ rights
Rights rightsFor(const data::Chat &chat) {
    Rights r;
    r.manage = chat.memberStatus == 3 || chat.memberStatus == 2;
    r.create = r.manage || chat.canCreateTopics;
    return r;
}
bool canEdit(const Rights &r, const Topic &t) { return r.manage || (t.isOutgoing && !t.isGeneral); }
bool canSend(const Rights &r, const Topic &t) { return !t.isClosed || canEdit(r, t); }
bool canDelete(const Rights &r, const Topic &t) { return !t.isGeneral && canEdit(r, t); }

std::vector<MenuRow> topicMenu(const TopicList &l, const Topic &t, const Rights &r) {
    std::vector<MenuRow> out;
    out.push_back({"Open", TopicAction::Open, false});
    if (r.manage) {
        if (t.isPinned) {
            out.push_back({"Unpin", TopicAction::Unpin, false});
            std::vector<int32_t> ids = pinnedIds(l);
            auto it = std::find(ids.begin(), ids.end(), t.id);
            if (it != ids.end() && it != ids.begin()) out.push_back({"Move up", TopicAction::MoveUp, false});
            if (it != ids.end() && it + 1 != ids.end())
                out.push_back({"Move down", TopicAction::MoveDown, false});
        } else {
            out.push_back({"Pin", TopicAction::Pin, false});
        }
    }
    if (canEdit(r, t) || (t.isGeneral && r.manage)) out.push_back({"Edit", TopicAction::Edit, false});
    if (!t.isGeneral && canEdit(r, t))
        out.push_back({t.isClosed ? "Reopen" : "Close", t.isClosed ? TopicAction::Reopen : TopicAction::Close,
                       false});
    if (t.isGeneral && r.manage)
        out.push_back({t.isHidden ? "Show General" : "Hide General",
                       t.isHidden ? TopicAction::ShowGeneral : TopicAction::HideGeneral, false});
    if (canDelete(r, t)) out.push_back({"Delete topic…", TopicAction::Delete, true});
    return out;
}

// ------------------------------------------------------------- drafts
std::string cleanName(const std::string &name) {
    size_t a = 0, b = name.size();
    while (a < b && std::isspace((unsigned char)name[a])) a++;
    while (b > a && std::isspace((unsigned char)name[b - 1])) b--;
    return name.substr(a, b - a);
}

std::string nameError(const std::string &name) {
    std::string n = cleanName(name);
    if (n.empty()) return "Enter a topic name.";
    size_t chars = 0;
    for (unsigned char c : n)
        if ((c & 0xC0) != 0x80) chars++;
    if (chars > (size_t)kTopicNameMax)
        return "The name is too long (" + std::to_string(kTopicNameMax) + " characters at most).";
    return {};
}

// ----------------------------------------------------------- requests
Json topicsRequest(int64_t chatId, const std::string &query, int32_t offsetDate,
                   int64_t offsetMessageId, int32_t offsetTopicId, int limit) {
    Json r = obj("getForumTopics");
    r.set("chat_id", Json::makeInt(chatId));
    r.set("query", Json::makeStr(query));
    r.set("icon_custom_emoji_id", Json::makeInt(0));
    r.set("exclude_open", Json::makeBool(false));
    r.set("exclude_closed", Json::makeBool(false));
    r.set("offset_date", Json::makeInt(offsetDate));
    r.set("offset_message_id", Json::makeInt(offsetMessageId));
    r.set("offset_forum_topic_id", Json::makeInt(offsetTopicId));
    r.set("limit", Json::makeInt(limit));
    return r;
}

Json nextPageRequest(const TopicList &l, int limit) {
    if (!l.loaded) return topicsRequest(l.chatId, "", 0, 0, 0, limit);
    return topicsRequest(l.chatId, "", l.nextOffsetDate, l.nextOffsetMessageId,
                         l.nextOffsetTopicId, limit);
}

Json createTopicRequest(int64_t chatId, const std::string &name, uint32_t color,
                        int64_t customEmojiId) {
    Json r = obj("createForumTopic");
    r.set("chat_id", Json::makeInt(chatId));
    r.set("name", Json::makeStr(cleanName(name)));
    r.set("is_name_implicit", Json::makeBool(false));
    Json icon = obj("forumTopicIcon");
    icon.set("color", Json::makeInt((int64_t)color));
    icon.set("custom_emoji_id", Json::makeInt(customEmojiId));
    r.set("icon", std::move(icon));
    return r;
}

Json editTopicRequest(int64_t chatId, int32_t topicId, const std::string &name,
                      bool editIcon, int64_t customEmojiId) {
    Json r = obj("editForumTopic");
    r.set("chat_id", Json::makeInt(chatId));
    r.set("forum_topic_id", Json::makeInt(topicId));
    r.set("name", Json::makeStr(cleanName(name)));
    r.set("edit_icon_custom_emoji", Json::makeBool(editIcon));
    r.set("icon_custom_emoji_id", Json::makeInt(customEmojiId));
    return r;
}

static Json topicOp(const char *type, int64_t chatId, int32_t topicId) {
    Json r = obj(type);
    r.set("chat_id", Json::makeInt(chatId));
    r.set("forum_topic_id", Json::makeInt(topicId));
    return r;
}

Json toggleClosedRequest(int64_t chatId, int32_t topicId, bool closed) {
    Json r = topicOp("toggleForumTopicIsClosed", chatId, topicId);
    r.set("is_closed", Json::makeBool(closed));
    return r;
}
Json togglePinnedRequest(int64_t chatId, int32_t topicId, bool pinned) {
    Json r = topicOp("toggleForumTopicIsPinned", chatId, topicId);
    r.set("is_pinned", Json::makeBool(pinned));
    return r;
}
Json setPinnedRequest(int64_t chatId, const std::vector<int32_t> &ids) {
    Json r = obj("setPinnedForumTopics");
    r.set("chat_id", Json::makeInt(chatId));
    Json a = Json::makeArr();
    for (int32_t id : ids) a.push(Json::makeInt(id));
    r.set("forum_topic_ids", std::move(a));
    return r;
}
Json deleteTopicRequest(int64_t chatId, int32_t topicId) {
    return topicOp("deleteForumTopic", chatId, topicId);
}
Json toggleGeneralHiddenRequest(int64_t chatId, bool hidden) {
    Json r = obj("toggleGeneralForumTopicIsHidden");
    r.set("chat_id", Json::makeInt(chatId));
    r.set("is_hidden", Json::makeBool(hidden));
    return r;
}
Json getTopicRequest(int64_t chatId, int32_t topicId) {
    return topicOp("getForumTopic", chatId, topicId);
}
Json toggleForumRequest(int64_t supergroupId, bool isForum) {
    Json r = obj("toggleSupergroupIsForum");
    r.set("supergroup_id", Json::makeInt(supergroupId));
    r.set("is_forum", Json::makeBool(isForum));
    // The classic topic list (no tabs, no sidebar).
    r.set("has_forum_tabs", Json::makeBool(false));
    r.set("has_forum_sidebar", Json::makeBool(false));
    return r;
}

// ------------------------------------------------------- confirmation
ConfirmText deleteTopicConfirm(const std::string &name) {
    return {"Delete topic",
            "Delete “" + name + "” and all its messages for everyone? This can't be undone.",
            "Delete"};
}
ConfirmText deleteSavedConfirm(const std::string &name) {
    return {"Delete saved messages",
            "Delete all messages saved from “" + name + "”? This can't be undone.", "Delete"};
}

// ------------------------------------------------ saved messages topics
SavedTopic parseSavedTopic(const Json &j, data::Session &session) {
    SavedTopic t;
    t.id = gInt(j, "id");
    t.isPinned = gBool(j, "is_pinned");
    t.order = gInt(j, "order");
    if (const Json *ty = j.find("type"); ty && ty->isObject()) {
        const std::string k = ty->tdType();
        if (k == "savedMessagesTopicTypeMyNotes") {
            t.kind = SavedKind::MyNotes;
            t.title = "My Notes";
        } else if (k == "savedMessagesTopicTypeAuthorHidden") {
            t.kind = SavedKind::AuthorHidden;
            t.title = "Author Hidden";
        } else {
            t.kind = SavedKind::FromChat;
            t.sourceChatId = gInt(*ty, "chat_id");
            t.title = peerName(session, t.sourceChatId);
        }
    }
    if (const Json *lm = j.find("last_message"); lm && lm->isObject()) {
        data::Message m = session.parseMessage(*lm);
        if (m.id != 0) {
            t.lastMessageId = m.id;
            t.lastDate = m.date;
            t.lastText = messagePreview(m);
        }
    }
    return t;
}

void sortSaved(SavedList &l) {
    std::stable_sort(l.topics.begin(), l.topics.end(), [](const SavedTopic &a, const SavedTopic &b) {
        if (a.isPinned != b.isPinned) return a.isPinned;
        if (a.order != b.order) return a.order > b.order;
        return a.id > b.id;
    });
}

bool applySavedTopic(SavedList &l, const Json &j, data::Session &session) {
    SavedTopic t = parseSavedTopic(j, session);
    if (t.id == 0) return false;
    l.loaded = true;
    auto it = std::find_if(l.topics.begin(), l.topics.end(),
                           [&](const SavedTopic &x) { return x.id == t.id; });
    if (t.order == 0) {
        if (it == l.topics.end()) return false;
        l.topics.erase(it);
        return true;
    }
    if (it != l.topics.end()) *it = t;
    else l.topics.push_back(t);
    sortSaved(l);
    return true;
}

const SavedTopic *findSaved(const SavedList &l, int64_t id) {
    for (const SavedTopic &t : l.topics)
        if (t.id == id) return &t;
    return nullptr;
}

std::vector<int64_t> pinnedSavedIds(const SavedList &l) {
    std::vector<int64_t> out;
    for (const SavedTopic &t : l.topics)
        if (t.isPinned) out.push_back(t.id);
    return out;
}

bool togglePinnedSaved(SavedList &l, int64_t id, int maxPinned) {
    for (SavedTopic &t : l.topics) {
        if (t.id != id) continue;
        if (!t.isPinned && (int)pinnedSavedIds(l).size() >= maxPinned) return false;
        t.isPinned = !t.isPinned;
        if (t.isPinned) {
            // New pins go to the top of the pinned block.
            SavedTopic moved = t;
            l.topics.erase(std::find_if(l.topics.begin(), l.topics.end(),
                                        [&](const SavedTopic &x) { return x.id == id; }));
            l.topics.insert(l.topics.begin(), moved);
        } else {
            sortSaved(l);
        }
        return true;
    }
    return false;
}

void removeSaved(SavedList &l, int64_t id) {
    l.topics.erase(std::remove_if(l.topics.begin(), l.topics.end(),
                                  [&](const SavedTopic &t) { return t.id == id; }),
                   l.topics.end());
}

std::string savedPreview(const SavedTopic &t) {
    return t.lastText.empty() ? std::string("No messages") : t.lastText;
}

Json loadSavedTopicsRequest(int limit) {
    Json r = obj("loadSavedMessagesTopics");
    r.set("limit", Json::makeInt(limit));
    return r;
}
Json toggleSavedPinnedRequest(int64_t topicId, bool pinned) {
    Json r = obj("toggleSavedMessagesTopicIsPinned");
    r.set("saved_messages_topic_id", Json::makeInt(topicId));
    r.set("is_pinned", Json::makeBool(pinned));
    return r;
}
Json setPinnedSavedRequest(const std::vector<int64_t> &ids) {
    Json r = obj("setPinnedSavedMessagesTopics");
    Json a = Json::makeArr();
    for (int64_t id : ids) a.push(Json::makeInt(id));
    r.set("saved_messages_topic_ids", std::move(a));
    return r;
}
Json deleteSavedHistoryRequest(int64_t topicId) {
    Json r = obj("deleteSavedMessagesTopicHistory");
    r.set("saved_messages_topic_id", Json::makeInt(topicId));
    return r;
}

// --------------------------------------------------------------- tags
std::vector<Tag> parseTags(const Json &j) {
    std::vector<Tag> out;
    const Json *arr = j.find("tags");
    if (!arr || !arr->isArray()) return out;
    for (const Json &e : arr->arr) {
        Tag t;
        if (const Json *rt = e.find("tag"); rt && rt->isObject()) {
            const std::string k = rt->tdType();
            if (k == "reactionTypeEmoji") t.emoji = gStr(*rt, "emoji");
            else if (k == "reactionTypeCustomEmoji") t.customEmojiId = gInt(*rt, "custom_emoji_id");
            else if (k == "reactionTypePaid") t.paid = true;
        }
        t.label = gStr(e, "label");
        t.count = (int)gInt(e, "count");
        out.push_back(t);
    }
    return out;
}

Json tagReaction(const Tag &t) {
    if (t.paid) return obj("reactionTypePaid");
    if (t.customEmojiId != 0) {
        Json r = obj("reactionTypeCustomEmoji");
        r.set("custom_emoji_id", Json::makeInt(t.customEmojiId));
        return r;
    }
    Json r = obj("reactionTypeEmoji");
    r.set("emoji", Json::makeStr(t.emoji));
    return r;
}

bool sameTag(const Tag &a, const Tag &b) {
    return a.emoji == b.emoji && a.customEmojiId == b.customEmojiId && a.paid == b.paid;
}

std::string tagChip(const Tag &t) {
    std::string glyph = t.paid ? "★" : !t.emoji.empty() ? t.emoji : "◆";
    std::string s = glyph;
    if (!t.label.empty()) s += " " + t.label;
    if (t.count > 0) s += (t.label.empty() ? " " : " · ") + std::to_string(t.count);
    return s;
}

std::string tagLabelError(const std::string &label) {
    size_t chars = 0;
    for (unsigned char c : label)
        if ((c & 0xC0) != 0x80) chars++;
    if (chars > (size_t)kTagLabelMax)
        return "Tag names are " + std::to_string(kTagLabelMax) + " characters at most.";
    return {};
}

Json tagsRequest(int64_t savedTopicId) {
    Json r = obj("getSavedMessagesTags");
    r.set("saved_messages_topic_id", Json::makeInt(savedTopicId));
    return r;
}
Json setTagLabelRequest(const Tag &t, const std::string &label) {
    Json r = obj("setSavedMessagesTagLabel");
    r.set("tag", tagReaction(t));
    r.set("label", Json::makeStr(cleanName(label)));
    return r;
}

// --------------------------------------------------------------- mock
TopicList mockTopics(int64_t chatId, int64_t now, const data::Session &session,
                     const std::vector<int64_t> &senders) {
    (void)session;
    struct Seed {
        int32_t id;
        const char *name;
        uint32_t color;
        int minutesAgo;
        int unread;
        int mentions;
        bool pinned, closed, general, mine;
        const char *last;
        int sender;  // index into senders, -1 = me
    };
    static const Seed kSeeds[] = {
        {1, "General", 0x6FB9F0, 4, 2, 0, false, false, true, false, "Anyone up for Sunday?", 0},
        {12, "Trip planning", 0xFFD67E, 18, 5, 1, true, false, false, false, "Booked the cabin for 6 people", 1},
        {14, "Announcements", 0xFB6F5F, 300, 0, 0, true, true, false, false, "Membership renewals open Monday", 2},
        {15, "Gear swap", 0x8EEE98, 52, 0, 0, false, false, false, true, "Selling my 40L pack, barely used", -1},
        {17, "Trail reports", 0xCB86DB, 95, 12, 0, false, false, false, false, "Ridge path is muddy after the rain", 3},
        {18, "Photos", 0xFF93B2, 60 * 26, 0, 0, false, false, false, false, "Photo", 1},
        {19, "Carpool", 0x6FB9F0, 60 * 50, 0, 0, false, true, false, false, "I can take three from the station", 2},
        {21, "Beginners", 0x8EEE98, 60 * 24 * 6, 1, 0, false, false, false, false, "Which boots for a first hike?", 0},
    };
    TopicList l;
    l.chatId = chatId;
    for (const Seed &s : kSeeds) {
        Topic t;
        t.id = s.id;
        t.chatId = chatId;
        t.name = s.name;
        t.color = s.color;
        t.isGeneral = s.general;
        t.isClosed = s.closed;
        t.isPinned = s.pinned;
        t.isOutgoing = s.mine;
        t.unread = s.unread;
        t.unreadMentions = s.mentions;
        t.creationDate = now - 86400 * 40 + s.id * 3600;
        t.lastDate = now - 60LL * s.minutesAgo;
        t.order = t.lastDate;
        t.lastMessageId = (int64_t)s.id * 1000 + 8;
        t.lastText = s.last;
        t.lastMine = s.sender < 0;
        if (s.sender >= 0 && !senders.empty()) {
            int64_t sid = senders[(size_t)s.sender % senders.size()];
            t.lastSender = firstName(peerName(session, sid));
        }
        l.topics.push_back(t);
        if (s.pinned) l.pinnedOrder.push_back(s.id);
    }
    l.total = (int)l.topics.size();
    l.loaded = true;
    l.atEnd = true;
    sortTopics(l);
    return l;
}

std::vector<data::Message> mockTopicMessages(int64_t chatId, const Topic &t, int64_t now,
                                             const std::vector<int64_t> &senders) {
    static const char *kGeneric[] = {
        "Morning all 👋",
        "Has anyone checked the forecast for the weekend?",
        "Sunny Saturday, showers on Sunday",
        "Then Saturday it is",
        "I'll bring snacks for the group",
        "Meet at the north car park at 8?",
        "Works for me",
    };
    std::vector<data::Message> out;
    const int n = 7;
    int64_t last = t.lastDate ? t.lastDate : now;
    for (int i = 0; i < n; i++) {
        data::Message m;
        m.id = (int64_t)t.id * 1000 + 1 + i;
        m.chatId = chatId;
        m.forumTopicId = t.isGeneral ? 0 : t.id;
        m.kind = "Text";
        m.date = last - 60LL * 9 * (n - i);
        m.senderId = senders.empty() ? 0 : senders[(size_t)(i + t.id) % senders.size()];
        m.mine = (i == 4);
        m.text = kGeneric[i];
        out.push_back(m);
    }
    // The last message is the one the row shows.
    data::Message l;
    l.id = t.lastMessageId ? t.lastMessageId : (int64_t)t.id * 1000 + 8;
    l.chatId = chatId;
    l.forumTopicId = t.isGeneral ? 0 : t.id;
    l.kind = t.lastText == "Photo" ? "Text" : "Text";
    l.text = t.lastText == "Photo" ? "📷 Summit at sunrise" : t.lastText;
    l.date = last;
    l.mine = t.lastMine;
    l.senderId = senders.empty() ? 0 : senders[(size_t)t.id % senders.size()];
    out.push_back(l);
    return out;
}

MockSaved mockSaved(int64_t savedChatId, int64_t now, const data::Session &session) {
    MockSaved ms;
    ms.tags = {{"👍", 0, false, "Ideas", 0},
               {"❤", 0, false, "", 0},
               {"🔥", 0, false, "To read", 0}};
    struct Src {
        int64_t id;
        SavedKind kind;
        int64_t chat;
        const char *fallback;
        bool pinned;
        int hoursAgo;
        std::vector<std::pair<const char *, const char *>> msgs;  // text, tag emoji
    };
    std::vector<Src> srcs = {
        {101, SavedKind::MyNotes, 0, "My Notes", true, 1,
         {{"Note to self: pick up the design tokens", "👍"}, {"And the Telim roadmap draft", "🔥"}}},
        {102, SavedKind::FromChat, -2, "Alice", true, 5,
         {{"Sent you the tokens file", ""}, {"The chat component looks perfect for Telim", "👍"}}},
        {103, SavedKind::FromChat, -4, "Telegram News", false, 20,
         {{"Stories tips: pin your best stories to your profile", "🔥"},
          {"Update 12.3 is rolling out", "❤"},
          {"Saved Messages can now be viewed as chats", "🔥"}}},
        {104, SavedKind::FromChat, -12, "Weekend Club", false, 30,
         {{"Booked the table for 8", "❤"}}},
        {105, SavedKind::AuthorHidden, 0, "Author Hidden", false, 60,
         {{"Forwarded tip: Ctrl+F searches inside a chat", ""}}},
    };
    int64_t nextId = 70000;
    for (const Src &s : srcs) {
        SavedTopic t;
        t.id = s.id;
        t.kind = s.kind;
        t.sourceChatId = s.chat;
        t.title = s.fallback;
        if (s.chat != 0)
            if (const data::Chat *c = session.chat(s.chat); c && !c->title.empty()) t.title = c->title;
        t.isPinned = s.pinned;
        t.lastDate = now - 3600LL * s.hoursAgo;
        t.order = t.lastDate;
        std::vector<data::Message> &msgs = ms.messages[s.id];
        int i = 0;
        for (const auto &pm : s.msgs) {
            data::Message m;
            m.id = ++nextId;
            m.chatId = savedChatId;
            m.savedTopicId = s.id;
            m.kind = "Text";
            m.mine = s.kind == SavedKind::MyNotes;
            m.senderId = s.chat;
            m.text = pm.first;
            m.date = t.lastDate - 600LL * ((long)s.msgs.size() - 1 - i);
            msgs.push_back(m);
            if (pm.second && *pm.second) {
                ms.messageTag[m.id] = pm.second;
                for (Tag &tg : ms.tags)
                    if (tg.emoji == pm.second) tg.count++;
            }
            i++;
        }
        t.lastMessageId = msgs.back().id;
        t.lastText = msgs.back().text;
        ms.list.topics.push_back(t);
    }
    ms.list.loaded = true;
    ms.list.atEnd = true;
    sortSaved(ms.list);
    return ms;
}

std::vector<data::Message> mockTagged(const MockSaved &m, const Tag &tag, int64_t topicId) {
    std::vector<data::Message> out;
    for (const auto &kv : m.messages) {
        if (topicId != 0 && kv.first != topicId) continue;
        for (const data::Message &msg : kv.second) {
            auto it = m.messageTag.find(msg.id);
            if (it != m.messageTag.end() && it->second == tag.emoji) out.push_back(msg);
        }
    }
    std::sort(out.begin(), out.end(),
              [](const data::Message &a, const data::Message &b) { return a.date < b.date; });
    return out;
}

}  // namespace telim::forum
