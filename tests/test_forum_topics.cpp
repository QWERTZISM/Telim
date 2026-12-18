// Telim — batch 7 tests: forum topics and Saved Messages topics. Topic
// parsing, page merging and ordering (pinned first, in the server's
// pinned order), updates, visible rows and search, previews and time
// labels, rights and the row menu, name validation, the TDLib request
// shapes (getForumTopics, create / edit — the colour can't change after
// creation — close, pin, reorder, delete, General, forum toggle),
// topic sends (messageTopicForum) and histories, Saved Messages
// sub-chats (types, updates, pin cap, delete) and tags (parsing, chips,
// label rules, search by tag), the mock forum, and the view routing
// (opening a topic / sub-chat in the thread view, answers consumed).
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

#include "apiwrap/api_wrap.h"
#include "data/model.h"
#include "json.h"
#include "tdlib_client.h"
#include "ui/admin.h"
#include "ui/forum.h"
#include "ui/forum_view.h"
#include "ui/sections.h"

static int failures = 0;
static int checks = 0;
#define CHECK(cond) do { \
    checks++; \
    if (!(cond)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } \
} while (0)

namespace {

using telim::Json;
using telim::data::Session;
namespace fo = telim::forum;
namespace se = telim::sections;

Json parse(const std::string &s) {
    Json j;
    bool ok = telim::JsonParser(s).parse(j);
    if (!ok) std::printf("bad json: %s\n", s.c_str());
    return j;
}
std::string str(const Json &j, const char *k) {
    const Json *v = j.find(k);
    return v ? v->asString() : std::string();
}
int64_t num(const Json &j, const char *k) {
    const Json *v = j.find(k);
    return v ? v->asInt() : -999;
}
bool boolean(const Json &j, const char *k) {
    const Json *v = j.find(k);
    return v && v->asBool();
}
Json wire(const Json &j) { return parse(j.dump()); }
Json answer(const std::string &body, int64_t extra) {
    Json j = parse(body);
    j.set("@extra", Json::makeInt(extra));
    return j;
}

Session makeSession() {
    Session s;
    auto peer = [&](int64_t id, const char *name) {
        telim::data::Peer p;
        p.id = id;
        p.name = name;
        s.upsertPeer(p);
    };
    peer(101, "Alex Morgan");
    peer(102, "Maya Patel");
    peer(103, "Emma Wilson");
    return s;
}

const char *kTopic = R"({"@type":"forumTopic",
  "info":{"@type":"forumTopicInfo","chat_id":-1007,"forum_topic_id":%d,"name":"%s",
    "icon":{"@type":"forumTopicIcon","color":%d,"custom_emoji_id":%s},
    "creation_date":1700000000,"creator_id":{"@type":"messageSenderUser","user_id":101},
    "is_general":%s,"is_outgoing":%s,"is_closed":%s,"is_hidden":false,"is_name_implicit":false},
  "last_message":{"@type":"message","id":%d,"chat_id":-1007,
    "sender_id":{"@type":"messageSenderUser","user_id":102},"date":%d,
    "topic_id":{"@type":"messageTopicForum","forum_topic_id":%d},
    "content":{"@type":"messageText","text":{"@type":"formattedText","text":"%s","entities":[]}}},
  "order":"%d","is_pinned":%s,"unread_count":%d,"unread_mention_count":%d,
  "unread_reaction_count":0})";

std::string topicJson(int id, const char *name, int color, const char *emoji, bool general,
                      bool outgoing, bool closed, int lastId, int date, const char *text,
                      bool pinned, int unread, int mentions) {
    char buf[2048];
    std::snprintf(buf, sizeof buf, kTopic, id, name, color, emoji, general ? "true" : "false",
                  outgoing ? "true" : "false", closed ? "true" : "false", lastId, date, id, text,
                  date, pinned ? "true" : "false", unread, mentions);
    return buf;
}

Json page(const std::vector<std::string> &topics, int total, int nextDate, int nextMsg,
          int nextTopic) {
    std::string s = R"({"@type":"forumTopics","total_count":)" + std::to_string(total) +
                    R"(,"topics":[)";
    for (size_t i = 0; i < topics.size(); i++) s += (i ? "," : "") + topics[i];
    s += "],\"next_offset_date\":" + std::to_string(nextDate) +
         ",\"next_offset_message_id\":" + std::to_string(nextMsg) +
         ",\"next_offset_forum_topic_id\":" + std::to_string(nextTopic) + "}";
    return parse(s);
}

// ------------------------------------------------------------ icons
void testIcons() {
    const auto &c = fo::iconColors();
    CHECK(c.size() == 6);
    CHECK(c[0] == 0x6FB9F0);
    CHECK(fo::colorIndex(c[3]) == 3);
    CHECK(fo::colorIndex(0x123456) == 0);
    CHECK(fo::iconLetter("trip planning", false) == "T");
    CHECK(fo::iconLetter("", true) == "#");
    CHECK(!fo::iconLetter("Ёлка", false).empty());
}

// ----------------------------------------------------------- topics
void testParseAndMerge() {
    Session s = makeSession();
    fo::TopicList l;
    l.chatId = -1007;
    Json p1 = page({topicJson(1, "General", 0x6FB9F0, "0", true, false, false, 1008, 1700005000,
                              "Hi all", false, 2, 0),
                    topicJson(12, "Trip planning", 0xFFD67E, "5434", false, false, false, 12008,
                              1700004000, "Booked", true, 5, 1),
                    topicJson(15, "Gear swap", 0x8EEE98, "0", false, true, true, 15008, 1700006000,
                              "Selling", false, 0, 0)},
                   5, 1700004000, 12008, 12);
    fo::mergePage(l, p1, s);
    CHECK(l.loaded && !l.atEnd && l.total == 5);
    CHECK(l.topics.size() == 3);
    CHECK(l.nextOffsetDate == 1700004000 && l.nextOffsetMessageId == 12008 && l.nextOffsetTopicId == 12);
    // Pinned first, then by order desc.
    CHECK(l.topics[0].id == 12);
    CHECK(l.topics[1].id == 15);
    CHECK(l.topics[2].id == 1);
    const fo::Topic *t12 = fo::findTopic(l, 12);
    CHECK(t12 && t12->name == "Trip planning" && t12->color == 0xFFD67E);
    CHECK(t12->customEmojiId == 5434);
    CHECK(t12->isPinned && t12->unread == 5 && t12->unreadMentions == 1);
    CHECK(t12->creatorId == 101);
    CHECK(t12->lastMessageId == 12008 && t12->lastText == "Booked");
    CHECK(fo::topicPreview(*t12) == "Maya: Booked");
    const fo::Topic *g = fo::findTopic(l, 1);
    CHECK(g && g->isGeneral);
    const fo::Topic *t15 = fo::findTopic(l, 15);
    CHECK(t15 && t15->isOutgoing && t15->isClosed);
    // Second page: one new topic, one repeat; no next offset ends it.
    Json p2 = page({topicJson(15, "Gear swap", 0x8EEE98, "0", false, true, false, 15009, 1700006100,
                              "Sold", false, 0, 0),
                    topicJson(21, "Beginners", 0x8EEE98, "0", false, false, false, 21008, 1700000100,
                              "Which boots?", false, 1, 0)},
                   5, 0, 0, 0);
    fo::mergePage(l, p2, s);
    CHECK(l.topics.size() == 4);
    CHECK(l.atEnd);
    CHECK(fo::findTopic(l, 15)->lastText == "Sold" && !fo::findTopic(l, 15)->isClosed);
    CHECK(l.topics.back().id == 21);
    // An empty first page ends at once.
    fo::TopicList e;
    fo::mergePage(e, page({}, 0, 0, 0, 0), s);
    CHECK(e.loaded && e.atEnd && e.topics.empty());
    CHECK(fo::topicsCountLabel(1) == "1 topic");
    CHECK(fo::topicsCountLabel(12) == "12 topics");
    CHECK(fo::topicsCountLabel(-3) == "0 topics");
}

void testUpdates() {
    Session s = makeSession();
    fo::TopicList l;
    l.chatId = -1007;
    fo::mergePage(l, page({topicJson(12, "Trip planning", 0xFFD67E, "0", false, false, false, 12008,
                                     1700004000, "Booked", false, 3, 0),
                           topicJson(14, "Announcements", 0xFB6F5F, "0", false, false, false, 14008,
                                     1700003000, "Renewals", false, 0, 0)},
                          2, 0, 0, 0),
                  s);
    // Renamed + closed.
    CHECK(fo::applyUpdate(l, parse(R"({"@type":"updateForumTopicInfo","info":{"@type":"forumTopicInfo",
      "chat_id":-1007,"forum_topic_id":14,"name":"News","icon":{"@type":"forumTopicIcon","color":16478047,
      "custom_emoji_id":"0"},"is_closed":true}})"),
                          s));
    CHECK(fo::findTopic(l, 14)->name == "News" && fo::findTopic(l, 14)->isClosed);
    // Another chat: ignored.
    CHECK(!fo::applyUpdate(l, parse(R"({"@type":"updateForumTopicInfo","info":{"@type":"forumTopicInfo",
      "chat_id":-9,"forum_topic_id":14,"name":"X"}})"),
                           s));
    // A new topic from someone else.
    CHECK(fo::applyUpdate(l, parse(R"({"@type":"updateForumTopicInfo","info":{"@type":"forumTopicInfo",
      "chat_id":-1007,"forum_topic_id":30,"name":"Photos","creation_date":1700009000}})"),
                          s));
    CHECK(l.topics.size() == 3 && l.total == 3);
    CHECK(l.topics[0].id == 30);  // newest order on top
    // Pinned via updateForumTopic.
    CHECK(fo::applyUpdate(l, parse(R"({"@type":"updateForumTopic","chat_id":-1007,"forum_topic_id":14,
      "is_pinned":true,"last_read_inbox_message_id":0,"unread_mention_count":0,"unread_reaction_count":0})"),
                          s));
    CHECK(l.topics[0].id == 14 && l.pinnedOrder.size() == 1);
    // Read up to the last message clears the counter.
    CHECK(fo::applyUpdate(l, parse(R"({"@type":"updateForumTopic","chat_id":-1007,"forum_topic_id":12,
      "is_pinned":false,"last_read_inbox_message_id":12008,"unread_mention_count":0})"),
                          s));
    CHECK(fo::findTopic(l, 12)->unread == 0);
    // New message in a topic: preview, unread, order.
    CHECK(fo::applyUpdate(l, parse(R"({"@type":"updateNewMessage","message":{"@type":"message","id":12100,
      "chat_id":-1007,"sender_id":{"@type":"messageSenderUser","user_id":103},"date":1700010000,
      "topic_id":{"@type":"messageTopicForum","forum_topic_id":12},
      "content":{"@type":"messageText","text":{"@type":"formattedText","text":"Leaving at 8","entities":[]}}}})"),
                          s));
    const fo::Topic *t12 = fo::findTopic(l, 12);
    CHECK(t12->unread == 1 && t12->lastText == "Leaving at 8" && t12->lastSender == "Emma");
    CHECK(l.topics[1].id == 12);  // after the pinned one
    // Unknown update types: no change.
    CHECK(!fo::applyUpdate(l, parse(R"({"@type":"updateChatTitle"})"), s));
}

void testPinnedAndVisible() {
    Session s = makeSession();
    fo::TopicList l = fo::mockTopics(-13, 1700100000, s, {101, 102, 103});
    std::vector<int32_t> pins = fo::pinnedIds(l);
    CHECK(pins.size() == 2);
    CHECK(pins[0] == 12 && pins[1] == 14);
    CHECK(fo::movePinned(l, 14, -1) == std::vector<int32_t>({14, 12}));
    CHECK(fo::movePinned(l, 12, -1) == pins);  // already first
    CHECK(fo::movePinned(l, 21, 1) == pins);   // not pinned
    fo::applyPinnedOrder(l, {14, 12});
    CHECK(l.topics[0].id == 14 && l.topics[1].id == 12);
    fo::applyPinnedOrder(l, {14});
    CHECK(!fo::findTopic(l, 12)->isPinned && l.topics[0].id == 14);
    // Search (case-insensitive) and hidden General.
    CHECK(fo::visibleTopics(l, "", false).size() == l.topics.size());
    CHECK(fo::visibleTopics(l, "TRIP", false).size() == 1);
    CHECK(fo::visibleTopics(l, "zzz", false).empty());
    fo::findTopic(l, 1)->isHidden = true;
    CHECK(fo::visibleTopics(l, "", false).size() == l.topics.size() - 1);
    CHECK(fo::visibleTopics(l, "", true).size() == l.topics.size());
}

void testLabels() {
    fo::Topic t;
    CHECK(fo::topicPreview(t) == "No messages yet");
    t.lastMessageId = 5;
    t.lastText = "Hello";
    t.lastMine = true;
    CHECK(fo::topicPreview(t) == "You: Hello");
    t.lastMine = false;
    CHECK(fo::topicPreview(t) == "Hello");
    t.lastSender = "Alex";
    CHECK(fo::topicPreview(t) == "Alex: Hello");
    int64_t now = (int64_t)std::time(nullptr);
    CHECK(fo::shortTime(0, now).empty());
    CHECK(fo::shortTime(now, now).size() == 5);  // HH:MM
    CHECK(fo::shortTime(now - 3 * 86400, now).size() == 3);  // weekday
    CHECK(fo::shortTime(now - 40 * 86400, now).find(' ') != std::string::npos);
}

// ------------------------------------------------------------ rights
void testRightsAndMenu() {
    telim::data::Chat owner;
    owner.memberStatus = 3;
    telim::data::Chat member;
    member.memberStatus = 1;
    telim::data::Chat creator = member;
    creator.canCreateTopics = true;
    fo::Rights ro = fo::rightsFor(owner), rm = fo::rightsFor(member), rc = fo::rightsFor(creator);
    CHECK(ro.manage && ro.create);
    CHECK(!rm.manage && !rm.create);
    CHECK(!rc.manage && rc.create);
    fo::Topic mine;
    mine.id = 5;
    mine.isOutgoing = true;
    mine.isClosed = true;
    fo::Topic theirs;
    theirs.id = 6;
    theirs.isClosed = true;
    fo::Topic general;
    general.id = 1;
    general.isGeneral = true;
    CHECK(fo::canEdit(rm, mine) && !fo::canEdit(rm, theirs));
    CHECK(fo::canSend(rm, mine) && !fo::canSend(rm, theirs) && fo::canSend(ro, theirs));
    CHECK(!fo::canDelete(ro, general) && fo::canDelete(ro, theirs) && !fo::canDelete(rm, theirs));

    Session s = makeSession();
    fo::TopicList l = fo::mockTopics(-13, 1700100000, s, {101});
    auto labels = [](const std::vector<fo::MenuRow> &rows) {
        std::vector<std::string> out;
        for (const auto &r : rows) out.push_back(r.label);
        return out;
    };
    // Owner on the first pinned topic: Unpin, Move down, Edit, Close, Delete.
    auto m = fo::topicMenu(l, *fo::findTopic(l, 12), ro);
    CHECK(labels(m) == std::vector<std::string>({"Open", "Unpin", "Move down", "Edit", "Close",
                                                 "Delete topic…"}));
    CHECK(m.back().danger && m.back().action == fo::TopicAction::Delete);
    // Second pinned (closed): Move up, Reopen.
    m = fo::topicMenu(l, *fo::findTopic(l, 14), ro);
    CHECK(labels(m) == std::vector<std::string>({"Open", "Unpin", "Move up", "Edit", "Reopen",
                                                 "Delete topic…"}));
    // General: Pin, Edit, Hide General; no close / delete.
    m = fo::topicMenu(l, *fo::findTopic(l, 1), ro);
    CHECK(labels(m) == std::vector<std::string>({"Open", "Pin", "Edit", "Hide General"}));
    // A member: open only on others' topics, edit / close / delete on theirs.
    m = fo::topicMenu(l, *fo::findTopic(l, 17), rm);
    CHECK(labels(m) == std::vector<std::string>({"Open"}));
    m = fo::topicMenu(l, *fo::findTopic(l, 15), rm);
    CHECK(labels(m) == std::vector<std::string>({"Open", "Edit", "Close", "Delete topic…"}));
}

void testDrafts() {
    CHECK(fo::nameError("") == "Enter a topic name.");
    CHECK(fo::nameError("   ") == "Enter a topic name.");
    CHECK(fo::nameError("Trips").empty());
    CHECK(fo::nameError(std::string(128, 'a')).empty());
    CHECK(!fo::nameError(std::string(129, 'a')).empty());
    // UTF-8 counts characters, not bytes.
    std::string cyr;
    for (int i = 0; i < 100; i++) cyr += "ж";
    CHECK(fo::nameError(cyr).empty());
    CHECK(fo::cleanName("  Gear  ") == "Gear");
}

// ----------------------------------------------------------- requests
void testRequests() {
    Json r = wire(fo::topicsRequest(-1007, "trip", 0, 0, 0));
    CHECK(r.tdType() == "getForumTopics");
    CHECK(num(r, "chat_id") == -1007 && str(r, "query") == "trip");
    CHECK(num(r, "limit") == fo::kTopicsPage);
    CHECK(!boolean(r, "exclude_open") && !boolean(r, "exclude_closed"));
    CHECK(num(r, "offset_forum_topic_id") == 0 && num(r, "icon_custom_emoji_id") == 0);
    fo::TopicList l;
    l.chatId = -1007;
    l.loaded = true;
    l.nextOffsetDate = 77;
    l.nextOffsetMessageId = 88;
    l.nextOffsetTopicId = 9;
    r = wire(fo::nextPageRequest(l, 20));
    CHECK(num(r, "offset_date") == 77 && num(r, "offset_message_id") == 88 &&
          num(r, "offset_forum_topic_id") == 9 && num(r, "limit") == 20);

    r = wire(fo::createTopicRequest(-1007, "  Winter gear ", 0xFFD67E, 5434));
    CHECK(r.tdType() == "createForumTopic");
    CHECK(str(r, "name") == "Winter gear" && !boolean(r, "is_name_implicit"));
    const Json *icon = r.find("icon");
    CHECK(icon && icon->tdType() == "forumTopicIcon");
    CHECK(icon && num(*icon, "color") == 0xFFD67E && num(*icon, "custom_emoji_id") == 5434);

    // editForumTopic: name + the custom emoji only (no colour field).
    r = wire(fo::editTopicRequest(-1007, 12, "Trips", true, 99));
    CHECK(r.tdType() == "editForumTopic");
    CHECK(num(r, "forum_topic_id") == 12 && str(r, "name") == "Trips");
    CHECK(boolean(r, "edit_icon_custom_emoji") && num(r, "icon_custom_emoji_id") == 99);
    CHECK(r.find("icon") == nullptr && r.find("color") == nullptr);
    r = wire(fo::editTopicRequest(-1007, 12, "Trips", false, 0));
    CHECK(!boolean(r, "edit_icon_custom_emoji"));

    r = wire(fo::toggleClosedRequest(-1007, 12, true));
    CHECK(r.tdType() == "toggleForumTopicIsClosed" && boolean(r, "is_closed") &&
          num(r, "forum_topic_id") == 12);
    r = wire(fo::togglePinnedRequest(-1007, 12, false));
    CHECK(r.tdType() == "toggleForumTopicIsPinned" && !boolean(r, "is_pinned"));
    r = wire(fo::setPinnedRequest(-1007, {14, 12}));
    CHECK(r.tdType() == "setPinnedForumTopics");
    CHECK(r.find("forum_topic_ids") && r.find("forum_topic_ids")->arr.size() == 2 &&
          r.find("forum_topic_ids")->arr[0].asInt() == 14);
    r = wire(fo::deleteTopicRequest(-1007, 19));
    CHECK(r.tdType() == "deleteForumTopic" && num(r, "forum_topic_id") == 19);
    r = wire(fo::toggleGeneralHiddenRequest(-1007, true));
    CHECK(r.tdType() == "toggleGeneralForumTopicIsHidden" && boolean(r, "is_hidden"));
    r = wire(fo::getTopicRequest(-1007, 12));
    CHECK(r.tdType() == "getForumTopic");
    r = wire(fo::toggleForumRequest(913, true));
    CHECK(r.tdType() == "toggleSupergroupIsForum" && num(r, "supergroup_id") == 913 &&
          boolean(r, "is_forum") && !boolean(r, "has_forum_tabs"));

    // Topic histories (sections) and sends (messageTopicForum).
    r = wire(se::forumTopicHistoryRequest(-1007, 12, 500, 50));
    CHECK(r.tdType() == "getForumTopicHistory" && num(r, "forum_topic_id") == 12 &&
          num(r, "from_message_id") == 500 && num(r, "limit") == 50);
    r = wire(se::savedTopicHistoryRequest(103, 0, 50));
    CHECK(r.tdType() == "getSavedMessagesTopicHistory" && num(r, "saved_messages_topic_id") == 103);
    fo::Tag tag{"🔥", 0, false, "To read", 2};
    r = wire(se::searchSavedRequest(0, fo::tagReaction(tag), "", 0, 50));
    CHECK(r.tdType() == "searchSavedMessages" && num(r, "saved_messages_topic_id") == 0);
    CHECK(r.find("tag") && r.find("tag")->tdType() == "reactionTypeEmoji" &&
          str(*r.find("tag"), "emoji") == "🔥");
    Json ft = wire(telim::forumTopicJson(12));
    CHECK(ft.tdType() == "messageTopicForum" && num(ft, "forum_topic_id") == 12);
    CHECK(telim::forumTopicJson(0).isNull());

    // Which page request the thread view sends, by mode.
    se::Thread t;
    t.chatId = -1007;
    t.sourceChatId = -1007;
    t.sourceMessageId = 600;
    CHECK(se::threadPageRequest(t, 0, 50).tdType() == "getMessageThreadHistory");
    t.forumTopicId = 12;
    CHECK(se::threadPageRequest(t, 0, 50).tdType() == "getForumTopicHistory");
    t.savedMode = true;
    t.savedTopicId = 103;
    CHECK(se::threadPageRequest(t, 0, 50).tdType() == "getSavedMessagesTopicHistory");
    t.savedTag = fo::tagReaction(tag);
    CHECK(se::threadPageRequest(t, 0, 50).tdType() == "searchSavedMessages");

    // Edit group: the topics switch.
    telim::admin::ChatSettings a;
    a.kind = telim::admin::ChatKind::Supergroup;
    a.chatId = -1007;
    a.supergroupId = 913;
    telim::admin::ChatSettings b = a;
    b.forum = true;
    auto d = telim::admin::diffRequests(a, b);
    CHECK(d.size() == 1 && d[0].tdType() == "toggleSupergroupIsForum");
    CHECK(d.size() == 1 && boolean(d[0], "is_forum") && num(d[0], "supergroup_id") == 913);
    b.kind = telim::admin::ChatKind::BasicGroup;
    a.kind = telim::admin::ChatKind::BasicGroup;
    CHECK(telim::admin::diffRequests(a, b).empty());
    a.kind = b.kind = telim::admin::ChatKind::Channel;
    CHECK(telim::admin::diffRequests(a, b).empty());

    // Confirmations name what they delete.
    fo::ConfirmText ct = fo::deleteTopicConfirm("Carpool");
    CHECK(ct.title.find("Carpool") != std::string::npos || ct.body.find("Carpool") != std::string::npos);
    CHECK(!ct.action.empty());
    ct = fo::deleteSavedConfirm("Alice");
    CHECK(ct.title.find("Alice") != std::string::npos || ct.body.find("Alice") != std::string::npos);
}

void testMessageTopics() {
    Session s = makeSession();
    telim::data::Message m = s.parseMessage(parse(R"({"@type":"message","id":5,"chat_id":-1007,
      "topic_id":{"@type":"messageTopicForum","forum_topic_id":12},"date":1,
      "content":{"@type":"messageText","text":{"@type":"formattedText","text":"x","entities":[]}}})"));
    CHECK(m.forumTopicId == 12 && m.threadId == 0 && m.savedTopicId == 0);
    m = s.parseMessage(parse(R"({"@type":"message","id":6,"chat_id":77,
      "topic_id":{"@type":"messageTopicSavedMessages","saved_messages_topic_id":103},"date":1,
      "content":{"@type":"messageText","text":{"@type":"formattedText","text":"x","entities":[]}}})"));
    CHECK(m.savedTopicId == 103 && m.forumTopicId == 0);
    // Chat permissions carry can_create_topics; supergroups is_forum.
    s.upsertChat(parse(R"({"@type":"chat","id":-1007,"title":"Trail Club",
      "type":{"@type":"chatTypeSupergroup","supergroup_id":913,"is_channel":false},
      "permissions":{"@type":"chatPermissions","can_send_basic_messages":true,"can_create_topics":true}})"));
    CHECK(s.chat(-1007) && s.chat(-1007)->canCreateTopics);
    CHECK(!s.chat(-1007)->isForum);
    s.applySupergroup(parse(R"({"@type":"supergroup","id":913,"is_forum":true,
      "status":{"@type":"chatMemberStatusMember"}})"));
    CHECK(s.chat(-1007)->isForum);
}

// -------------------------------------------------------------- saved
void testSaved() {
    Session s = makeSession();
    telim::data::Chat alice;
    alice.id = 101;
    alice.title = "Alex Morgan";
    alice.kind = "Chat";
    s.addChat(alice);
    fo::SavedList l;
    const char *kT = R"({"@type":"savedMessagesTopic","id":%d,"type":%s,"is_pinned":%s,"order":"%d",
      "last_message":{"@type":"message","id":%d,"chat_id":7,"date":%d,
      "content":{"@type":"messageText","text":{"@type":"formattedText","text":"%s","entities":[]}}}})";
    auto topic = [&](int id, const char *type, bool pinned, int order, const char *text) {
        char b[1024];
        std::snprintf(b, sizeof b, kT, id, type, pinned ? "true" : "false", order, id * 10, order,
                      text);
        return parse(b);
    };
    CHECK(fo::applySavedTopic(l, topic(1, R"({"@type":"savedMessagesTopicTypeMyNotes"})", false, 50,
                                       "note"),
                              s));
    CHECK(fo::applySavedTopic(l, topic(2, R"({"@type":"savedMessagesTopicTypeSavedFromChat","chat_id":101})",
                                       false, 90, "tokens"),
                              s));
    CHECK(fo::applySavedTopic(l, topic(3, R"({"@type":"savedMessagesTopicTypeAuthorHidden"})", true, 10,
                                       "tip"),
                              s));
    CHECK(l.loaded && l.topics.size() == 3);
    CHECK(l.topics[0].id == 3 && l.topics[1].id == 2 && l.topics[2].id == 1);
    CHECK(fo::findSaved(l, 1)->kind == fo::SavedKind::MyNotes && fo::findSaved(l, 1)->title == "My Notes");
    CHECK(fo::findSaved(l, 3)->title == "Author Hidden");
    CHECK(fo::findSaved(l, 2)->kind == fo::SavedKind::FromChat && fo::findSaved(l, 2)->sourceChatId == 101);
    CHECK(fo::findSaved(l, 2)->title == "Alex Morgan");
    CHECK(fo::savedPreview(*fo::findSaved(l, 2)) == "tokens");
    // Update replaces; order 0 removes.
    CHECK(fo::applySavedTopic(l, topic(1, R"({"@type":"savedMessagesTopicTypeMyNotes"})", false, 95,
                                       "newer"),
                              s));
    CHECK(l.topics[1].id == 1 && l.topics.size() == 3);
    CHECK(fo::applySavedTopic(l, topic(2, R"({"@type":"savedMessagesTopicTypeSavedFromChat","chat_id":101})",
                                       false, 0, ""),
                              s));
    CHECK(l.topics.size() == 2 && !fo::findSaved(l, 2));
    CHECK(!fo::applySavedTopic(l, topic(2, R"({"@type":"savedMessagesTopicTypeSavedFromChat","chat_id":101})",
                                        false, 0, ""),
                               s));
    // Pin cap and toggling.
    CHECK(fo::togglePinnedSaved(l, 1, 2));
    CHECK(l.topics[0].id == 1 && fo::pinnedSavedIds(l).size() == 2);
    fo::SavedList cap = l;
    for (auto &t : cap.topics) t.isPinned = true;
    cap.topics.push_back(fo::SavedTopic{});
    cap.topics.back().id = 9;
    CHECK(!fo::togglePinnedSaved(cap, 9, 2));
    CHECK(fo::togglePinnedSaved(l, 1, 2));  // unpin
    CHECK(!fo::findSaved(l, 1)->isPinned);
    fo::removeSaved(l, 3);
    CHECK(l.topics.size() == 1);

    Json r = wire(fo::loadSavedTopicsRequest(100));
    CHECK(r.tdType() == "loadSavedMessagesTopics" && num(r, "limit") == 100);
    r = wire(fo::toggleSavedPinnedRequest(103, true));
    CHECK(r.tdType() == "toggleSavedMessagesTopicIsPinned" && boolean(r, "is_pinned") &&
          num(r, "saved_messages_topic_id") == 103);
    r = wire(fo::setPinnedSavedRequest({103, 101}));
    CHECK(r.tdType() == "setPinnedSavedMessagesTopics" &&
          r.find("saved_messages_topic_ids")->arr.size() == 2);
    r = wire(fo::deleteSavedHistoryRequest(103));
    CHECK(r.tdType() == "deleteSavedMessagesTopicHistory" && num(r, "saved_messages_topic_id") == 103);
}

void testTags() {
    auto tags = fo::parseTags(parse(R"({"@type":"savedMessagesTags","tags":[
      {"@type":"savedMessagesTag","tag":{"@type":"reactionTypeEmoji","emoji":"👍"},"label":"Ideas","count":3},
      {"@type":"savedMessagesTag","tag":{"@type":"reactionTypeCustomEmoji","custom_emoji_id":"777"},"label":"","count":1},
      {"@type":"savedMessagesTag","tag":{"@type":"reactionTypePaid"},"label":"","count":0}]})"));
    CHECK(tags.size() == 3);
    CHECK(tags[0].emoji == "👍" && tags[0].label == "Ideas" && tags[0].count == 3);
    CHECK(tags[1].customEmojiId == 777 && tags[1].emoji.empty());
    CHECK(tags[2].paid);
    CHECK(fo::tagChip(tags[0]) == "👍 Ideas · 3");
    CHECK(fo::tagChip(tags[1]) == "◆ 1");
    CHECK(fo::tagChip(tags[2]) == "★");
    CHECK(fo::tagReaction(tags[1]).tdType() == "reactionTypeCustomEmoji");
    CHECK(fo::tagReaction(tags[2]).tdType() == "reactionTypePaid");
    CHECK(fo::sameTag(tags[0], fo::Tag{"👍", 0, false, "Other", 9}));
    CHECK(!fo::sameTag(tags[0], tags[1]));
    CHECK(fo::tagLabelError("").empty());
    CHECK(fo::tagLabelError("Twelve chars").empty());
    CHECK(!fo::tagLabelError("Thirteen char").empty());
    Json r = wire(fo::tagsRequest(0));
    CHECK(r.tdType() == "getSavedMessagesTags" && num(r, "saved_messages_topic_id") == 0);
    r = wire(fo::setTagLabelRequest(tags[0], " Best "));
    CHECK(r.tdType() == "setSavedMessagesTagLabel" && str(r, "label") == "Best");
    CHECK(r.find("tag") && str(*r.find("tag"), "emoji") == "👍");
    CHECK(fo::parseTags(parse(R"({"@type":"savedMessagesTags"})")).empty());
}

// --------------------------------------------------------------- mock
void testMock() {
    Session s = makeSession();
    int64_t now = 1700100000;
    fo::TopicList l = fo::mockTopics(-13, now, s, {101, 102, 103});
    CHECK(l.loaded && l.atEnd && l.total == (int)l.topics.size() && l.topics.size() == 8);
    CHECK(l.topics[0].isPinned && l.topics[1].isPinned && !l.topics[2].isPinned);
    int closed = 0, general = 0;
    for (const auto &t : l.topics) {
        closed += t.isClosed;
        general += t.isGeneral;
    }
    CHECK(closed == 2 && general == 1);
    auto msgs = fo::mockTopicMessages(-13, *fo::findTopic(l, 12), now, {101, 102});
    CHECK(msgs.size() == 8);
    CHECK(msgs.back().id == fo::findTopic(l, 12)->lastMessageId);
    for (const auto &m : msgs) CHECK(m.forumTopicId == 12);
    CHECK(fo::mockTopicMessages(-13, *fo::findTopic(l, 1), now, {101}).front().forumTopicId == 0);

    telim::data::Chat alice;
    alice.id = -2;
    alice.title = "Alice";
    s.addChat(alice);
    fo::MockSaved ms = fo::mockSaved(-1, now, s);
    CHECK(ms.list.topics.size() == 5 && ms.tags.size() == 3);
    CHECK(ms.list.topics[0].isPinned && ms.list.topics[1].isPinned);
    CHECK(fo::findSaved(ms.list, 102)->title == "Alice");
    int tagged = 0;
    for (const auto &t : ms.tags) tagged += t.count;
    CHECK(tagged == (int)ms.messageTag.size());
    auto fire = fo::mockTagged(ms, ms.tags[2]);
    CHECK(fire.size() == 3);
    for (size_t i = 1; i < fire.size(); i++) CHECK(fire[i - 1].date <= fire[i].date);
    CHECK(fo::mockTagged(ms, ms.tags[2], 101).size() == 1);
    // Ids are unique across sub-chats.
    std::vector<int64_t> ids;
    for (const auto &kv : ms.messages)
        for (const auto &m : kv.second) ids.push_back(m.id);
    std::sort(ids.begin(), ids.end());
    CHECK(std::adjacent_find(ids.begin(), ids.end()) == ids.end());
}

// ------------------------------------------------------- view routing
void testViewRouting() {
    Session s = makeSession();
    telim::data::Chat c;
    c.id = -1007;
    c.title = "Trail Club";
    c.kind = "Group";
    c.supergroupId = 913;
    c.isForum = true;
    c.memberStatus = 1;
    s.addChat(c);
    telim::data::Chat saved;
    saved.id = 55;
    saved.title = "Saved Messages";
    saved.kind = "Saved";
    s.addChat(saved);
    telim::TdClient td;
    telim::ApiWrap api(td, s);
    fo::View v;
    se::State st;
    CHECK(fo::showsTopics(c));
    CHECK(fo::isSavedChat(saved, s) && !fo::isSavedChat(c, s));
    CHECK(fo::showsSavedTopics(v, saved, s));
    v.viewAsMessages = true;
    CHECK(!fo::showsSavedTopics(v, saved, s));
    v.viewAsMessages = false;

    // Live: the first page is requested once and consumed.
    fo::ensureTopics(v, c, s, api, false);
    CHECK(v.lists[c.id].loading && v.pageExtra.count(c.id) == 1);
    int64_t extra = v.pageExtra[c.id];
    fo::ensureTopics(v, c, s, api, false);
    CHECK(v.pageExtra[c.id] == extra);
    CHECK(!fo::applyFrame(v, s, answer(R"({"@type":"ok"})", 999999)));
    Json p = page({topicJson(14, "Announcements", 0xFB6F5F, "0", false, false, true, 14008, 1700003000,
                             "Renewals", false, 0, 0),
                   topicJson(12, "Trip planning", 0xFFD67E, "0", false, false, false, 12008, 1700004000,
                             "Booked", false, 4, 0)},
                  2, 0, 0, 0);
    p.set("@extra", Json::makeInt(extra));
    CHECK(fo::applyFrame(v, s, p));
    CHECK(v.lists[c.id].loaded && v.lists[c.id].topics.size() == 2 && v.pageExtra.empty());
    // Updates are observed, not consumed.
    CHECK(!fo::applyFrame(v, s, parse(R"({"@type":"updateForumTopicInfo","info":{"@type":"forumTopicInfo",
      "chat_id":-1007,"forum_topic_id":12,"name":"Trips"}})")));
    CHECK(fo::findTopic(v.lists[c.id], 12)->name == "Trips");

    // Opening a topic sets the thread view up for it.
    fo::openTopic(st, v, c, 12, s, api, false);
    CHECK(st.thread.open && st.thread.forumTopicId == 12 && st.thread.chatId == -1007);
    CHECK(st.thread.sourceChatId == -1007 && st.thread.title == "Trips" &&
          st.thread.subtitle == "Trail Club");
    CHECK(!st.thread.closed && !st.thread.readOnly && !st.thread.savedMode);
    CHECK(fo::findTopic(v.lists[c.id], 12)->unread == 0);
    CHECK(se::threadPageRequest(st.thread, 0, 50).tdType() == "getForumTopicHistory");
    // A closed topic, as a member: no composer.
    fo::openTopic(st, v, c, 14, s, api, false);
    CHECK(st.thread.closed && !st.thread.canSendClosed);
    // Thread messages of this topic are observed; others not.
    st.thread.loading = false;
    CHECK(!se::applyFrame(st, s, parse(R"({"@type":"updateNewMessage","message":{"@type":"message","id":14100,
      "chat_id":-1007,"date":1700010000,"topic_id":{"@type":"messageTopicForum","forum_topic_id":14},
      "content":{"@type":"messageText","text":{"@type":"formattedText","text":"Renewals open","entities":[]}}}})")));
    CHECK(st.thread.messages.size() == 1 && st.thread.messages[0].forumTopicId == 14);
    se::applyFrame(st, s, parse(R"({"@type":"updateNewMessage","message":{"@type":"message","id":12100,
      "chat_id":-1007,"date":1700010000,"topic_id":{"@type":"messageTopicForum","forum_topic_id":12},
      "content":{"@type":"messageText","text":{"@type":"formattedText","text":"Other","entities":[]}}}})"));
    CHECK(st.thread.messages.size() == 1);
    // Reopened by an admin elsewhere: the thread follows.
    fo::applyFrame(v, s, parse(R"({"@type":"updateForumTopicInfo","info":{"@type":"forumTopicInfo",
      "chat_id":-1007,"forum_topic_id":14,"name":"Announcements","is_closed":false}})"));
    fo::syncThread(v, st);
    CHECK(!st.thread.closed);
    CHECK(fo::findTopic(v.lists[c.id], 14)->lastText == "Renewals open");

    // Create / edit boxes.
    fo::openCreateBox(v, c.id);
    CHECK(v.boxOpen && !v.boxEdit && v.boxName[0] == 0);
    fo::openEditBox(v, c.id, 12);
    CHECK(v.boxOpen && v.boxEdit && std::string(v.boxName) == "Trips" && v.boxColor == 1);
    fo::openEditBox(v, c.id, 999);  // unknown: unchanged
    CHECK(v.boxTopic == 12);

    // Saved Messages (live): load + tags requested once; updates fill the list.
    fo::ensureSaved(v, saved, s, api, false);
    CHECK(v.savedRequested && v.tagsExtra != 0 && v.ops.size() == 1);
    fo::ensureSaved(v, saved, s, api, false);
    CHECK(v.ops.size() == 1);
    CHECK(fo::applyFrame(v, s, answer(R"({"@type":"savedMessagesTags","tags":[
      {"@type":"savedMessagesTag","tag":{"@type":"reactionTypeEmoji","emoji":"🔥"},"label":"To read","count":2}]})",
                                      v.tagsExtra)));
    CHECK(v.tags.size() == 1 && v.tags[0].label == "To read");
    CHECK(!fo::applyFrame(v, s, parse(R"({"@type":"updateSavedMessagesTopic","topic":{"@type":"savedMessagesTopic",
      "id":103,"type":{"@type":"savedMessagesTopicTypeMyNotes"},"is_pinned":false,"order":"5"}})")));
    CHECK(v.saved.topics.size() == 1);
    int64_t loadExtra = v.ops.begin()->first;
    CHECK(fo::applyFrame(v, s, answer(R"({"@type":"ok"})", loadExtra)));
    CHECK(v.ops.empty() && !v.saved.loading);
    // Tags for one sub-chat are not the global bar.
    fo::applyFrame(v, s, parse(R"({"@type":"updateSavedMessagesTags","saved_messages_topic_id":103,"tags":{"@type":"savedMessagesTags","tags":[]}})"));
    CHECK(v.tags.size() == 1);
    fo::openSaved(st, v, saved, 103, -1, s, api, false);
    CHECK(st.thread.open && st.thread.savedMode && st.thread.readOnly && st.thread.savedTopicId == 103);
    CHECK(st.thread.title == "My Notes");
    CHECK(se::threadPageRequest(st.thread, 0, 50).tdType() == "getSavedMessagesTopicHistory");
    fo::openSaved(st, v, saved, 0, 0, s, api, false);
    CHECK(st.thread.savedTag.isObject() && st.thread.title == "🔥 To read · 2");
    CHECK(se::threadPageRequest(st.thread, 0, 50).tdType() == "searchSavedMessages");

    // An error answer to an op becomes a toast.
    fo::View v2;
    fo::ensureSaved(v2, saved, s, api, false);
    int64_t e2 = v2.ops.begin()->first;
    CHECK(fo::applyFrame(v2, s, answer(R"({"@type":"error","code":400,"message":"BOOM"})", e2)));
    CHECK(v2.toast.find("BOOM") != std::string::npos && !v2.saved.loading);

    // Mock: topics and Saved come from the offline data.
    fo::View mv;
    telim::data::Chat mc = c;
    mc.id = -13;
    mc.memberStatus = 3;
    s.addChat(mc);
    fo::ensureTopics(mv, mc, s, api, true);
    CHECK(mv.lists[-13].topics.size() == 8 && mv.pageExtra.empty());
    fo::openTopic(st, mv, mc, 14, s, api, true);
    CHECK(st.thread.closed && st.thread.canSendClosed && !st.thread.messages.empty() && st.thread.atStart);
    fo::openTopic(st, mv, mc, 1, s, api, true);
    CHECK(st.thread.forumTopicId == 0 && st.thread.title == "General");
    fo::ensureSaved(mv, saved, s, api, true);
    CHECK(mv.saved.topics.size() == 5 && mv.tags.size() == 3 && mv.ops.empty());
    fo::openSaved(st, mv, saved, 0, 2, s, api, true);
    CHECK(st.thread.messages.size() == 3);
    fo::openSaved(st, mv, saved, 103, -1, s, api, true);
    CHECK(st.thread.messages.size() == 3 && st.thread.readOnly);
}

}  // namespace

int main() {
    testIcons();
    testParseAndMerge();
    testUpdates();
    testPinnedAndVisible();
    testLabels();
    testRightsAndMenu();
    testDrafts();
    testRequests();
    testMessageTopics();
    testSaved();
    testTags();
    testMock();
    testViewRouting();
    std::printf("forum_topics: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
