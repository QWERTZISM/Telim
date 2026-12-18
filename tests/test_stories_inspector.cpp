// Telim — batch 4 tests: stories strip (rings, segment arcs, strip
// ordering and hidden list, post validation and request shapes,
// delete / pin / hide / viewers / archive requests and parsing, the
// chatActiveStories parser fix), inspector (viewer role, member rights,
// sorting, badges, filtering, admins merge, kick/promote/demote/add/
// invite/block requests, add candidates, media grid, dangerous actions,
// quick tiles, response routing) and formatted-text layout (entity
// spans, UTF-16 offsets, wrapping, pre blocks, links, spoilers).
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "data/model.h"
#include "json.h"
#include "ui/composer.h"
#include "ui/inspector.h"
#include "ui/rich_text.h"
#include "ui/stories_strip.h"

static int failures = 0;
static int checks = 0;
#define CHECK(cond) do { \
    checks++; \
    if (!(cond)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } \
} while (0)

namespace {

using telim::Json;
using telim::data::Chat;
using telim::data::Member;
using telim::data::Session;
using telim::data::Story;
using telim::data::TextEntity;
namespace ss = telim::ui::storystrip;
namespace in = telim::inspector;
namespace rt = telim::richtext;

Json parse(const std::string &s) {
    Json j;
    bool ok = telim::JsonParser(s).parse(j);
    if (!ok) std::printf("bad json: %s\n", s.c_str());
    return j;
}

Chat makeChat(int64_t id, const char *title, const char *kind) {
    Chat c;
    c.id = id;
    c.title = title;
    c.kind = kind;
    return c;
}

// Sessions take Chat values through addChat (mock seeding / tests).
struct TestSession : Session {
    void upsertChat(const Chat &c) { addChat(c); }
};

Story story(int64_t chat, int32_t id, int64_t date, bool read) {
    Story s;
    s.chatId = chat;
    s.id = id;
    s.date = date;
    s.isRead = read;
    s.mediaKind = "Photo";
    return s;
}

// Fixed-advance measure: every byte 7px (code 8px, bold 7.5px).
float fakeMeasure(const std::string &s, uint32_t st) {
    float per = (st & (rt::kCode | rt::kPre)) ? 8.f : (st & rt::kBold) ? 7.5f : 7.f;
    return per * (float)s.size();
}

std::string lineText(const rt::Line &l) {
    std::string out;
    for (const rt::Run &r : l.runs) out += r.text;
    return out;
}

// ------------------------------------------------------------------ rings
void testRings() {
    std::vector<Story> none;
    CHECK(ss::ringKind(ss::ringFor(none)) == ss::RingKind::None);
    CHECK(ss::ringArcs(ss::ringFor(none), 0.1f).empty());

    std::vector<Story> one{story(1, 5, 100, false)};
    ss::RingInfo r1 = ss::ringFor(one);
    CHECK(ss::ringKind(r1) == ss::RingKind::Unseen);
    auto a1 = ss::ringArcs(r1, 0.2f);
    CHECK(a1.size() == 1);
    CHECK(std::fabs(a1[0].a1 - a1[0].a0 - 2 * 3.14159265f) < 1e-3f);  // closed ring, no gap

    // Unordered input is played chronologically: the seen story first.
    std::vector<Story> three{story(1, 9, 300, false), story(1, 7, 100, true),
                             story(1, 8, 200, false)};
    ss::RingInfo r3 = ss::ringFor(three);
    CHECK(r3.segments() == 3);
    CHECK(r3.seen[0] && !r3.seen[1] && !r3.seen[2]);
    CHECK(r3.unseen() == 2);
    CHECK(ss::ringKind(r3) == ss::RingKind::Unseen);
    auto a3 = ss::ringArcs(r3, 0.2f);
    CHECK(a3.size() == 3);
    CHECK(a3[0].seen && !a3[1].seen);
    // Equal arcs with the gap between them.
    for (const auto &a : a3) CHECK(std::fabs((a.a1 - a.a0) - (2 * 3.14159265f / 3 - 0.2f)) < 1e-3f);
    CHECK(std::fabs(a3[1].a0 - a3[0].a1 - 0.2f) < 1e-3f);

    std::vector<Story> seen{story(1, 1, 1, true), story(1, 2, 2, true)};
    CHECK(ss::ringKind(ss::ringFor(seen)) == ss::RingKind::Seen);

    // More stories than segments: capped, last arc folds the rest.
    std::vector<Story> many;
    for (int i = 0; i < 15; i++) many.push_back(story(1, i + 1, i, i != 14));
    auto am = ss::ringArcs(ss::ringFor(many), 0.05f);
    CHECK((int)am.size() == ss::kMaxSegments);
    CHECK(!am.back().seen);  // story 15 unseen lives in the last arc
    CHECK(am.front().seen);
}

// ------------------------------------------------------------------ strip
void testStrip() {
    TestSession s;
    s.upsertChat(makeChat(1, "Self", "Saved"));
    s.upsertChat(makeChat(2, "Bob Stone", "Chat"));
    s.upsertChat(makeChat(3, "Carol", "Chat"));
    s.upsertChat(makeChat(4, "News", "Channel"));
    s.upsertChat(makeChat(5, "Hidden Band", "Channel"));
    s.addLocalStory(story(1, 1, 500, true));      // own: excluded
    s.addLocalStory(story(2, 1, 100, false));     // unseen, older
    s.addLocalStory(story(3, 1, 400, true));      // seen, newest
    s.addLocalStory(story(4, 1, 200, false));     // unseen, newer
    s.addLocalStory(story(5, 1, 300, false));
    s.setStoriesHidden(5, true);
    auto e = ss::stripEntries(s, 1, false);
    CHECK(e.size() == 3);
    // Unseen first (newest first among them), then seen.
    CHECK(e.size() == 3 && e[0].chatId == 4 && e[1].chatId == 2 && e[2].chatId == 3);
    auto h = ss::stripEntries(s, 1, true);
    CHECK(h.size() == 1 && h[0].chatId == 5 && h[0].hidden);
    // Unhide moves it back.
    s.setStoriesHidden(5, false);
    CHECK(ss::stripEntries(s, 1, false).size() == 4);
    CHECK(ss::stripEntries(s, 1, true).empty());
    // Reading marks the ring seen; it drops behind unseen chats.
    s.markStoriesRead(4, 1);
    auto e2 = ss::stripEntries(s, 1, false);
    CHECK(e2.back().chatId == 4 || e2[e2.size() - 2].chatId == 4);
    CHECK(ss::ringKind(e2[0].ring) == ss::RingKind::Unseen);
    // Delete removes the chat from the strip when it was its last story.
    s.removeStory(3, 1);
    for (const auto &x : ss::stripEntries(s, 1, false)) CHECK(x.chatId != 3);

    CHECK(ss::stripVisibleTiles(296, 64, 6) == 4);
    CHECK(ss::stripVisibleTiles(10, 64, 6) == 1);
}

// The chatActiveStories parser (batch 4 fix: storyInfo carries story_id,
// read state is max_read_story_id, hidden list is `list`).
void testActiveStoriesParser() {
    TestSession s;
    s.upsertChat(makeChat(77, "Dana", "Chat"));
    Json as = parse(
        "{\"@type\":\"chatActiveStories\",\"chat_id\":77,"
        "\"list\":{\"@type\":\"storyListArchive\"},\"order\":42,"
        "\"can_be_archived\":true,\"max_read_story_id\":11,"
        "\"stories\":[{\"@type\":\"storyInfo\",\"story_id\":10,\"date\":100,"
        "\"is_for_close_friends\":false},{\"@type\":\"storyInfo\",\"story_id\":12,"
        "\"date\":200,\"is_for_close_friends\":true}]}");
    s.applyActiveStories(77, as);
    auto v = s.storiesForChat(77);
    CHECK(v.size() == 2);
    const Story *a = s.story(77, 10);
    const Story *b = s.story(77, 12);
    CHECK(a && a->isRead && a->date == 100);
    CHECK(b && !b->isRead);
    const Chat *c = s.chat(77);
    CHECK(c && c->storiesHidden && c->storiesOrder == 42 && c->maxReadStoryId == 11);
    // A getStory response keeps the read state and reads the flags.
    Json full = parse(
        "{\"@type\":\"story\",\"id\":10,\"poster_chat_id\":77,\"date\":100,"
        "\"is_posted_to_chat_page\":true,\"can_be_deleted\":true,"
        "\"caption\":{\"@type\":\"formattedText\",\"text\":\"hi\",\"entities\":[]}}");
    s.applyStory(77, full);
    a = s.story(77, 10);
    CHECK(a && a->isRead && a->isPostedToChatPage && a->canBeDeleted && a->caption == "hi");
}

// --------------------------------------------------------------- posting
void testPosting() {
    CHECK(ss::storyMediaKind("/x/a.JPG") == "photo");
    CHECK(ss::storyMediaKind("/x/a.mp4") == "video");
    CHECK(ss::storyMediaKind("/x/a.gif").empty());
    CHECK(ss::storyMediaKind("noext").empty());

    ss::PostDraft d;
    CHECK(!ss::validatePostDraft(d, true, false).empty());  // no media
    d.mediaPath = "/x/a.txt";
    CHECK(!ss::validatePostDraft(d, true, false).empty());  // bad type
    d.mediaPath = "/x/a.png";
    CHECK(!ss::validatePostDraft(d, false, false).empty()); // missing file
    CHECK(ss::validatePostDraft(d, true, false).empty());
    d.periodHours = 48;
    CHECK(!ss::validatePostDraft(d, true, false).empty());  // Premium only
    CHECK(ss::validatePostDraft(d, true, true).empty());
    d.periodHours = 36;
    CHECK(!ss::validatePostDraft(d, true, true).empty());
    d.periodHours = 24;
    d.caption = std::string(201, 'a');
    CHECK(!ss::validatePostDraft(d, true, false).empty());
    CHECK(ss::validatePostDraft(d, true, true).empty());

    ss::PostDraft p;
    p.mediaPath = "/home/u/pic.png";
    p.caption = "Hello";
    p.privacy = ss::Privacy::Contacts;
    p.periodHours = 12;
    p.postToProfile = false;
    Json r = ss::postStoryRequest(555, p);
    CHECK(r.tdType() == "postStory");
    CHECK(r.find("chat_id")->asInt() == 555);
    const Json *content = r.find("content");
    CHECK(content && content->tdType() == "inputStoryContentPhoto");
    CHECK(content->find("photo")->tdType() == "inputFileLocal");
    CHECK(content->find("photo")->find("path")->asString() == "/home/u/pic.png");
    CHECK(r.find("caption")->find("text")->asString() == "Hello");
    CHECK(r.find("privacy_settings")->tdType() == "storyPrivacySettingsContacts");
    CHECK(r.find("active_period")->asInt() == 12 * 3600);
    CHECK(r.find("is_posted_to_chat_page")->type == Json::Type::Bool &&
          !r.find("is_posted_to_chat_page")->boolean);
    CHECK(r.find("areas")->tdType() == "inputStoryAreas");
    CHECK(r.find("album_ids")->isArray());
    p.mediaPath = "/v.mp4";
    p.privacy = ss::Privacy::CloseFriends;
    p.videoDuration = 7.5;
    Json rv = ss::postStoryRequest(1, p);
    CHECK(rv.find("content")->tdType() == "inputStoryContentVideo");
    CHECK(std::fabs(rv.find("content")->find("duration")->number - 7.5) < 1e-9);
    CHECK(rv.find("privacy_settings")->tdType() == "storyPrivacySettingsCloseFriends");

    // Form -> draft: quotes / file:// trimmed, indices mapped.
    ss::State st;
    ss::openPost(st);
    std::snprintf(st.postPath, sizeof st.postPath, "%s", "  'file:///tmp/a.png' ");
    st.postPeriod = 0;
    st.postPrivacy = 2;
    ss::PostDraft fd = ss::draftFromState(st);
    CHECK(fd.mediaPath == "/tmp/a.png");
    CHECK(fd.periodHours == 6);
    CHECK(fd.privacy == ss::Privacy::CloseFriends);
}

void testStoryRequests() {
    Json del = ss::deleteStoryRequest(9, 4);
    CHECK(del.tdType() == "deleteStory" && del.find("story_poster_chat_id")->asInt() == 9 &&
          del.find("story_id")->asInt() == 4);
    Json pin = ss::togglePostedToProfileRequest(9, 4, true);
    CHECK(pin.tdType() == "toggleStoryIsPostedToChatPage" &&
          pin.find("is_posted_to_chat_page")->boolean);
    Json hide = ss::setStoriesHiddenRequest(3, true);
    CHECK(hide.tdType() == "setChatActiveStoriesList" &&
          hide.find("story_list")->tdType() == "storyListArchive");
    CHECK(ss::setStoriesHiddenRequest(3, false).find("story_list")->tdType() == "storyListMain");
    Json views = ss::storyViewersRequest(9, 4, "abc", 50);
    CHECK(views.tdType() == "getChatStoryInteractions" &&
          views.find("offset")->asString() == "abc" && views.find("limit")->asInt() == 50 &&
          views.find("reaction_type")->type == Json::Type::Null);
    Json arch = ss::archivedStoriesRequest(9, 0, 30);
    CHECK(arch.tdType() == "getChatArchivedStories" && arch.find("limit")->asInt() == 30);
    CHECK(ss::openStoryRequest(1, 2).tdType() == "openStory");
    CHECK(ss::loadActiveStoriesRequest(true).find("story_list")->tdType() == "storyListArchive");
}

void testViewersArchive() {
    TestSession s;
    telim::data::Peer p;
    p.id = 101;
    p.name = "Alex";
    s.upsertPeer(p);
    Json o = parse(
        "{\"@type\":\"storyInteractions\",\"total_count\":2,\"total_forward_count\":0,"
        "\"total_reaction_count\":1,\"next_offset\":\"n1\",\"interactions\":["
        "{\"@type\":\"storyInteraction\",\"actor_id\":{\"@type\":\"messageSenderUser\","
        "\"user_id\":101},\"interaction_date\":50,\"type\":{\"@type\":"
        "\"storyInteractionTypeView\",\"chosen_reaction_type\":{\"@type\":"
        "\"reactionTypeEmoji\",\"emoji\":\"🔥\"}}},"
        "{\"@type\":\"storyInteraction\",\"actor_id\":{\"@type\":\"messageSenderUser\","
        "\"user_id\":202},\"interaction_date\":40,\"type\":{\"@type\":"
        "\"storyInteractionTypeView\",\"chosen_reaction_type\":null}}]}");
    ss::ViewersPage vp = ss::parseStoryInteractions(o, s);
    CHECK(vp.total == 2 && vp.reactions == 1 && vp.nextOffset == "n1");
    CHECK(vp.viewers.size() == 2);
    CHECK(vp.viewers[0].name == "Alex" && vp.viewers[0].reaction == "🔥");
    CHECK(vp.viewers[1].name == "User 202" && vp.viewers[1].reaction.empty());

    Json st = parse(
        "{\"@type\":\"stories\",\"total_count\":2,\"pinned_story_ids\":[],\"stories\":["
        "{\"@type\":\"story\",\"id\":3,\"date\":10,\"is_posted_to_chat_page\":false,"
        "\"content\":{\"@type\":\"storyContentVideo\"},\"caption\":{\"text\":\"v\"}},"
        "{\"@type\":\"story\",\"id\":5,\"date\":20,\"is_posted_to_chat_page\":true,"
        "\"content\":{\"@type\":\"storyContentPhoto\"},\"caption\":{\"text\":\"\"}}]}");
    auto arch = ss::parseStories(st);
    CHECK(arch.size() == 2 && arch[0].id == 5 && arch[0].postedToProfile &&
          arch[0].kind == "Photo" && arch[1].kind == "Video" && arch[1].caption == "v");

    // Response routing by @extra.
    ss::State state;
    state.viewersExtra = 7;
    state.viewersLoading = true;
    Json f = o;
    f.set("@extra", Json::makeInt(7));
    CHECK(ss::applyStoriesResponse(state, s, f));
    CHECK(!state.viewersLoading && state.viewers.viewers.size() == 2);
    Json other = o;
    other.set("@extra", Json::makeInt(8));
    CHECK(!ss::applyStoriesResponse(state, s, other));
    state.postExtra = 9;
    Json err = parse("{\"@type\":\"error\",\"code\":400,\"message\":\"STORIES_TOO_MUCH\",\"@extra\":9}");
    CHECK(ss::applyStoriesResponse(state, s, err));
    CHECK(state.postError.find("STORIES_TOO_MUCH") != std::string::npos && state.postOpen);
}

// ------------------------------------------------------------- inspector
Member mem(int64_t id, const char *name, Member::Role role, const char *rank = "") {
    Member m;
    m.userId = id;
    m.name = name;
    m.role = role;
    m.customRank = rank;
    return m;
}

void testMembers() {
    using R = Member::Role;
    Chat c = makeChat(-100, "G", "Group");
    c.memberStatus = 3;
    CHECK(in::viewerRole(c) == R::Owner);
    c.memberStatus = 2;
    CHECK(in::viewerRole(c) == R::Admin);
    c.memberStatus = 1;
    CHECK(in::viewerRole(c) == R::Member);

    Member owner = mem(1, "Olive", R::Owner), admin = mem(2, "Adam", R::Admin),
           plain = mem(3, "Mia", R::Member), self = mem(9, "Me", R::Member);
    auto r = in::memberRights(R::Owner, plain, 9);
    CHECK(r.canKick && r.canPromote && !r.canDemote);
    r = in::memberRights(R::Owner, admin, 9);
    CHECK(r.canKick && !r.canPromote && r.canDemote);
    r = in::memberRights(R::Owner, owner, 9);
    CHECK(!r.canKick && !r.canPromote && !r.canDemote);
    r = in::memberRights(R::Owner, self, 9);
    CHECK(!r.canKick);
    r = in::memberRights(R::Admin, plain, 9);
    CHECK(r.canKick && !r.canPromote);
    r = in::memberRights(R::Admin, admin, 9);
    CHECK(!r.canKick && !r.canDemote);
    r = in::memberRights(R::Member, plain, 9);
    CHECK(!r.canKick && !r.canPromote);

    auto sorted = in::sortMembers({plain, mem(4, "zed", R::Admin), owner, admin});
    CHECK(sorted[0].userId == 1 && sorted[1].userId == 2 && sorted[2].userId == 4 &&
          sorted[3].userId == 3);
    CHECK(in::roleBadge(owner) == "Owner");
    CHECK(in::roleBadge(admin) == "Admin");
    CHECK(in::roleBadge(mem(5, "x", R::Admin, "Organiser")) == "Organiser");
    CHECK(in::roleBadge(plain).empty());
    auto f = in::filterMembers({plain, admin, owner}, "AD", false);
    CHECK(f.size() == 1 && f[0].userId == 2);
    f = in::filterMembers({plain, admin, owner}, "", true);
    CHECK(f.size() == 2 && f[0].userId == 1);

    TestSession s;
    std::vector<Member> list{plain, mem(2, "Adam", R::Member)};
    Json admins = parse(
        "{\"@type\":\"chatAdministrators\",\"administrators\":["
        "{\"@type\":\"chatAdministrator\",\"user_id\":2,\"custom_title\":\"Mod\","
        "\"is_owner\":false,\"can_be_edited\":true},"
        "{\"@type\":\"chatAdministrator\",\"user_id\":1,\"custom_title\":\"\","
        "\"is_owner\":true,\"can_be_edited\":false}]}");
    in::mergeAdministrators(list, admins, s);
    CHECK(list.size() == 3);
    CHECK(list[1].role == R::Admin && list[1].customRank == "Mod");
    CHECK(list[2].userId == 1 && list[2].role == R::Owner && list[2].name == "User 1");
}

void testInspectorRequests() {
    Json ban = in::banMemberRequest(-5, 7);
    CHECK(ban.tdType() == "banChatMember" && ban.find("chat_id")->asInt() == -5);
    CHECK(ban.find("member_id")->tdType() == "messageSenderUser" &&
          ban.find("member_id")->find("user_id")->asInt() == 7);
    CHECK(ban.find("banned_until_date")->asInt() == 0 &&
          !ban.find("revoke_messages")->boolean);
    Json pro = in::promoteRequest(-5, 7, false);
    CHECK(pro.tdType() == "setChatMemberStatus");
    const Json *st = pro.find("status");
    CHECK(st && st->tdType() == "chatMemberStatusAdministrator");
    const Json *rights = st->find("rights");
    CHECK(rights && rights->tdType() == "chatAdministratorRights");
    CHECK(rights->find("can_restrict_members")->boolean &&
          !rights->find("can_promote_members")->boolean &&
          !rights->find("can_post_messages")->boolean);
    CHECK(in::promoteRequest(-5, 7, true).find("status")->find("rights")
              ->find("can_post_messages")->boolean);
    Json dem = in::demoteRequest(-5, 7);
    CHECK(dem.find("status")->tdType() == "chatMemberStatusMember");
    Json add = in::addMembersRequest(-5, {3, 4});
    CHECK(add.tdType() == "addChatMembers" && add.find("user_ids")->arr.size() == 2);
    CHECK(in::administratorsRequest(-5).tdType() == "getChatAdministrators");
    Json inv = in::createInviteLinkRequest(-5);
    CHECK(inv.tdType() == "createChatInviteLink" && inv.find("member_limit")->asInt() == 0);
    Json blk = in::blockUserRequest(7, true);
    CHECK(blk.tdType() == "setMessageSenderBlockList" &&
          blk.find("block_list")->tdType() == "blockListMain");
    CHECK(in::blockUserRequest(7, false).find("block_list")->type == Json::Type::Null);

    CHECK(in::gridRows(0, 3) == 0 && in::gridRows(1, 3) == 1 && in::gridRows(6, 3) == 2 &&
          in::gridRows(7, 3) == 3);
    CHECK(std::string(in::mediaTabFilter(0)) == "searchMessagesFilterPhotoAndVideo");
    CHECK(std::string(in::mediaTabFilter(2)) == "searchMessagesFilterUrl");
}

void testCandidatesDangerTiles() {
    using R = Member::Role;
    TestSession s;
    s.upsertChat(makeChat(-50, "Club", "Group"));
    s.upsertChat(makeChat(11, "Zoe", "Chat"));
    s.upsertChat(makeChat(12, "adam", "Chat"));
    s.upsertChat(makeChat(13, "Bot", "Bot"));
    s.upsertChat(makeChat(14, "Already", "Chat"));
    s.setMembers(-50, {mem(14, "Already", R::Member)}, 1);
    auto c = in::addCandidates(s, -50, "");
    CHECK(c.size() == 2 && c[0].name == "adam" && c[1].name == "Zoe");
    CHECK(in::addCandidates(s, -50, "zo").size() == 1);

    Chat group = makeChat(-50, "Club", "Group");
    group.canBeReported = true;
    auto d = in::dangerousActions(group);
    bool hasLeave = false, hasReport = false, hasBlock = false;
    for (auto &x : d) {
        hasLeave |= x.kind == in::Danger::Leave;
        hasReport |= x.kind == in::Danger::Report;
        hasBlock |= x.kind == in::Danger::Block;
    }
    CHECK(hasLeave && hasReport && !hasBlock);
    CHECK(d.back().kind == in::Danger::Report);
    Chat user = makeChat(11, "Zoe", "Chat");
    auto du = in::dangerousActions(user);
    bool uBlock = false, uDelete = false, uLeave = false;
    for (auto &x : du) {
        uBlock |= x.kind == in::Danger::Block;
        uDelete |= x.kind == in::Danger::Delete;
        uLeave |= x.kind == in::Danger::Leave;
    }
    CHECK(uBlock && uDelete && !uLeave);
    Chat ch = makeChat(-60, "News", "Channel");
    for (auto &x : in::dangerousActions(ch))
        if (x.kind == in::Danger::Leave) CHECK(x.label == "Leave channel");
    CHECK(in::dangerousActions(makeChat(1, "Saved", "Saved")).empty());

    auto tg = in::quickTiles(group);
    CHECK(tg.size() == 3 && tg[0] == in::Tile::Mute && tg[1] == in::Tile::Add &&
          tg[2] == in::Tile::Search);
    auto tu = in::quickTiles(user);
    CHECK(tu.size() == 3 && tu[1] == in::Tile::Call);
    Chat channel = makeChat(-61, "C", "Channel");
    channel.memberStatus = 1;  // plain subscriber: no Add
    CHECK(in::quickTiles(channel).size() == 2);
    CHECK(in::quickTiles(makeChat(13, "Bot", "Bot")).size() == 2);
}

void testInspectorResponses() {
    using R = Member::Role;
    TestSession s;
    s.upsertChat(makeChat(-50, "Club", "Group"));
    s.setMembers(-50, {mem(1, "Own", R::Owner), mem(3, "Mia", R::Member)}, 2);
    in::State st;
    in::openMembers(st, -50);
    st.op = in::State::Op::Promote;
    st.opUserId = 3;
    st.opName = "Mia";
    st.opExtra = 44;
    Json ok = parse("{\"@type\":\"ok\",\"@extra\":44}");
    CHECK(in::applyResponse(st, s, ok));
    CHECK(s.members(-50)[1].role == R::Admin && st.op == in::State::Op::None);
    CHECK(st.toast.find("admin") != std::string::npos);
    st.op = in::State::Op::Kick;
    st.opUserId = 3;
    st.opExtra = 45;
    ok.set("@extra", Json::makeInt(45));
    CHECK(in::applyResponse(st, s, ok));
    CHECK(s.members(-50).size() == 1 && s.memberTotalCount(-50) == 1);
    st.op = in::State::Op::Kick;
    st.opUserId = 1;
    st.opExtra = 46;
    Json err = parse("{\"@type\":\"error\",\"code\":400,\"message\":\"CHAT_ADMIN_REQUIRED\",\"@extra\":46}");
    CHECK(in::applyResponse(st, s, err));
    CHECK(s.members(-50).size() == 1);
    CHECK(st.toast.find("CHAT_ADMIN_REQUIRED") != std::string::npos);
    st.addExtra = 47;
    Json failed = parse(
        "{\"@type\":\"failedToAddMembers\",\"@extra\":47,\"failed_to_add_members\":"
        "[{\"@type\":\"failedToAddMember\",\"user_id\":5}]}");
    st.addOpen = true;
    CHECK(in::applyResponse(st, s, failed));
    CHECK(!st.addOpen && st.toast.find("1 couldn't") != std::string::npos);
    st.inviteExtra = 48;
    Json link = parse("{\"@type\":\"chatInviteLink\",\"@extra\":48,\"invite_link\":\"https://t.me/+abc\"}");
    CHECK(in::applyResponse(st, s, link));
    CHECK(st.inviteLink == "https://t.me/+abc");
    st.adminsExtra = 49;
    Json admins = parse(
        "{\"@type\":\"chatAdministrators\",\"@extra\":49,\"administrators\":["
        "{\"user_id\":8,\"custom_title\":\"Lead\",\"is_owner\":false}]}");
    CHECK(in::applyResponse(st, s, admins));
    bool found = false;
    for (const auto &m : s.members(-50)) found |= m.userId == 8 && m.customRank == "Lead";
    CHECK(found);
    Json unrelated = parse("{\"@type\":\"ok\",\"@extra\":999}");
    CHECK(!in::applyResponse(st, s, unrelated));
}

// ------------------------------------------------------------ rich text
void testRichText() {
    // UTF-16 offsets: an astral emoji is two units, four bytes.
    std::string t = "a😀b";
    CHECK(rt::byteOffsetForUtf16(t, 0) == 0);
    CHECK(rt::byteOffsetForUtf16(t, 1) == 1);
    CHECK(rt::byteOffsetForUtf16(t, 3) == 5);
    CHECK(rt::byteOffsetForUtf16(t, 99) == t.size());
    std::string cyr = "Привет";  // 2 bytes per letter, 1 unit each
    CHECK(rt::byteOffsetForUtf16(cyr, 2) == 4);

    // Composer markup -> entities -> spans (the mock send path).
    telim::composer::FormattedText ft = telim::composer::parseMarkup(
        "**bold** __it__ ++un++ ~~st~~ ||sp|| `co` [ln](https://x.org)");
    std::vector<TextEntity> ents;
    for (const auto &e : ft.entities)
        ents.push_back(TextEntity{e.offset, e.length, e.type, e.url, e.language});
    auto spans = rt::buildSpans(ft.text, ents);
    auto styleOf = [&](const char *word) -> uint32_t {
        for (const auto &sp : spans)
            if (sp.text == word) return sp.style;
        return 0xFFFFFFFF;
    };
    CHECK(styleOf("bold") == rt::kBold);
    CHECK(styleOf("it") == rt::kItalic);
    CHECK(styleOf("un") == rt::kUnderline);
    CHECK(styleOf("st") == rt::kStrike);
    CHECK(styleOf("sp") == rt::kSpoiler);
    CHECK(styleOf("co") == rt::kCode);
    CHECK(styleOf("ln") == rt::kLink);
    for (const auto &sp : spans)
        if (sp.text == "ln") CHECK(sp.url == "https://x.org");
        else if (sp.text == "sp") CHECK(sp.spoilerId >= 0);

    // Overlapping entities combine; a bare URL entity gets https://.
    std::vector<TextEntity> ov{{0, 5, "textEntityTypeBold", "", ""},
                               {2, 3, "textEntityTypeItalic", "", ""},
                               {6, 7, "textEntityTypeUrl", "", ""}};
    auto sp2 = rt::buildSpans("abcde x.org/a", ov);
    CHECK(sp2.size() == 4);
    CHECK(sp2[0].text == "ab" && sp2[0].style == rt::kBold);
    CHECK(sp2[1].text == "cde" && sp2[1].style == (rt::kBold | rt::kItalic));
    CHECK(sp2[3].url == "https://x.org/a");
    // Entities past the end are clamped, not crashing.
    auto sp3 = rt::buildSpans("abc", {{1, 50, "textEntityTypeBold", "", ""}});
    CHECK(sp3.size() == 2 && sp3[1].text == "bc");
    CHECK(rt::buildSpans("", ov).empty());
    CHECK(rt::styleForType("textEntityTypeMention") == rt::kEntity);
    CHECK(rt::styleForType("textEntityTypePreCode") == rt::kPre);
    // Batch 8: custom emoji are drawn (sticker image, alt-text fallback).
    CHECK(rt::styleForType("textEntityTypeCustomEmoji") == rt::kCustomEmoji);
    CHECK(rt::styleForType("textEntityTypeBlockQuote") == rt::kPlain);

    // Wrapping: 7px per char, 70px lines -> 10 chars.
    auto lines = rt::layoutText("hello world again", {}, 70, fakeMeasure);
    CHECK(lines.size() == 3);
    CHECK(lineText(lines[0]) == "hello " && lines[0].width == 35);
    CHECK(lines.size() == 3 && lineText(lines[2]) == "again");
    auto wide = rt::layoutText("hello world again", {}, 100, fakeMeasure);
    CHECK(wide.size() == 2 && lineText(wide[0]) == "hello world ");
    // Every line fits.
    auto l2 = rt::layoutText("aa bb cc dd ee ff gg hh", {{3, 5, "textEntityTypeBold", "", ""}},
                             40, fakeMeasure);
    for (const auto &l : l2) CHECK(l.width <= 40.01f);
    // Runs keep their style and x positions are cumulative.
    bool sawBold = false;
    for (const auto &l : l2) {
        float x = 0;
        for (const auto &r : l.runs) {
            CHECK(std::fabs(r.x - x) < 0.01f);
            x += r.w;
            sawBold |= (r.style & rt::kBold) != 0;
        }
    }
    CHECK(sawBold);
    // A word longer than the line breaks by characters.
    auto l3 = rt::layoutText("abcdefghijklmnop", {}, 35, fakeMeasure);
    CHECK(l3.size() == 4 && lineText(l3[0]) == "abcde");
    // Hard breaks and empty lines.
    auto l4 = rt::layoutText("a\n\nb", {}, 100, fakeMeasure);
    CHECK(l4.size() == 3 && lineText(l4[1]).empty());
    // Pre block: own lines, flagged, not word-wrapped.
    std::string pre = "see:\nint x = 1;\nreturn x;\ndone";
    int preStart = 5, preLen = (int)std::string("int x = 1;\nreturn x;").size();
    auto l5 = rt::layoutText(pre, {{preStart, preLen, "textEntityTypePre", "", ""}}, 200,
                             fakeMeasure);
    CHECK(l5.size() == 4);
    CHECK(!l5[0].pre && l5[1].pre && l5[2].pre && !l5[3].pre);
    CHECK(lineText(l5[1]) == "int x = 1;" && lineText(l5[2]) == "return x;");
    // Inline pre (no surrounding newlines) still gets its own line.
    auto l6 = rt::layoutText("ab code cd", {{3, 4, "textEntityTypePre", "", ""}}, 200,
                             fakeMeasure);
    CHECK(l6.size() == 3 && l6[1].pre && lineText(l6[1]) == "code");
    // Composer ``` fences round-trip through the layout.
    auto ft2 = telim::composer::parseMarkup("x\n```\nline1\nline2\n```\ny");
    std::vector<TextEntity> e2;
    for (const auto &e : ft2.entities)
        e2.push_back(TextEntity{e.offset, e.length, e.type, e.url, e.language});
    auto l7 = rt::layoutText(ft2.text, e2, 300, fakeMeasure);
    int preLines = 0;
    for (const auto &l : l7) preLines += l.pre ? 1 : 0;
    CHECK(preLines == 2);
    CHECK(lineText(l7.front()) == "x" && lineText(l7.back()) == "y");

    CHECK(rt::isOpenableUrl("https://telegram.org"));
    CHECK(rt::isOpenableUrl("HTTP://a.b"));
    CHECK(rt::isOpenableUrl("mailto:a@b.c"));
    CHECK(!rt::isOpenableUrl("javascript:alert(1)"));
    CHECK(!rt::isOpenableUrl("file:///etc/passwd"));
}

// Entities parse from a live messageText and survive applyMessageContent.
void testMessageEntities() {
    TestSession s;
    s.upsertChat(makeChat(5, "A", "Chat"));
    Json m = parse(
        "{\"@type\":\"message\",\"id\":1,\"chat_id\":5,\"is_outgoing\":false,\"date\":1,"
        "\"content\":{\"@type\":\"messageText\",\"text\":{\"@type\":\"formattedText\","
        "\"text\":\"hi there\",\"entities\":[{\"@type\":\"textEntity\",\"offset\":3,"
        "\"length\":5,\"type\":{\"@type\":\"textEntityTypeTextUrl\",\"url\":\"https://a.b\"}}]}}}");
    s.applyNewMessage(m, true);
    const Chat *c0 = s.chat(5);
    CHECK(c0 && !c0->messages.empty());
    const telim::data::Message &msg = c0->messages.back();
    CHECK(msg.entities.size() == 1 && msg.entities[0].type == "textEntityTypeTextUrl" &&
          msg.entities[0].url == "https://a.b" && msg.entities[0].offset == 3);
    Json nc = parse(
        "{\"@type\":\"messageText\",\"text\":{\"@type\":\"formattedText\",\"text\":\"plain\","
        "\"entities\":[]}}");
    s.applyMessageContent(5, 1, nc);
    const Chat *c = s.chat(5);
    CHECK(c && !c->messages.empty() && c->messages.back().text == "plain" &&
          c->messages.back().entities.empty());
    // Captions don't carry text entities into the message text.
    Json ph = parse(
        "{\"@type\":\"message\",\"id\":2,\"chat_id\":5,\"date\":1,\"content\":{\"@type\":"
        "\"messagePhoto\",\"caption\":{\"text\":\"cap\",\"entities\":[{\"offset\":0,"
        "\"length\":3,\"type\":{\"@type\":\"textEntityTypeBold\"}}]}}}");
    s.applyNewMessage(ph, true);
    for (const auto &mm : s.chat(5)->messages)
        if (mm.id == 2) CHECK(mm.entities.empty());
}

}  // namespace

int main() {
    testRings();
    testStrip();
    testActiveStoriesParser();
    testPosting();
    testStoryRequests();
    testViewersArchive();
    testMembers();
    testInspectorRequests();
    testCandidatesDangerTiles();
    testInspectorResponses();
    testRichText();
    testMessageEntities();
    std::printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
