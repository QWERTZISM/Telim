// Telim — batch 6 tests: groups and channels administration. Creation
// drafts and requests, chat settings parsing and the edit diff,
// permissions and admin rights (JSON round trips, rows, grant rules),
// admins / removed / restricted parsing, invite links (parsing, labels,
// revoke merge, validation, join-by-link normalisation and preview),
// join requests and the pending bar, admin log parsing and filters,
// confirm texts, and the TDLib request shapes for every call.
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

#include "data/model.h"
#include "json.h"
#include "apiwrap/api_wrap.h"
#include "tdlib_client.h"
#include "ui/admin.h"
#include "ui/admin_view.h"

static int failures = 0;
static int checks = 0;
#define CHECK(cond) do { \
    checks++; \
    if (!(cond)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } \
} while (0)

namespace {

using telim::Json;
using telim::data::Session;
namespace ad = telim::admin;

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
bool has(const Json &j, const char *k) { return j.find(k) != nullptr; }
bool isNull(const Json &j, const char *k) {
    const Json *v = j.find(k);
    return v && v->isNull();
}
// Round trip through the serializer, as the TDLib client sends it.
Json wire(const Json &j) { return parse(j.dump()); }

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
    peer(140, "Hannah Lee");
    return s;
}

void testCreate() {
    ad::CreateDraft d;
    CHECK(ad::createError(d) == "Enter a group name.");
    d.title = "   ";
    CHECK(!ad::createError(d).empty());
    d.title = "Hikers";
    CHECK(ad::createError(d) == "Add at least one member.");
    d.members = {101, 102};
    CHECK(ad::createError(d).empty());
    d.isPublic = true;
    CHECK(ad::createError(d) == "A public link needs a supergroup.");
    d.isPublic = false;
    Json r = wire(ad::createRequest(d));
    CHECK(r.tdType() == "createNewBasicGroupChat");
    CHECK(str(r, "title") == "Hikers");
    CHECK(r.find("user_ids") && r.find("user_ids")->arr.size() == 2);
    CHECK(r.find("user_ids")->arr[1].asInt() == 102);
    CHECK(num(r, "message_auto_delete_time") == 0);
    // Basic group: members go in the create call, not afterwards.
    CHECK(ad::afterCreateRequests(d, -500, 0).empty());
    d.photoPath = "/tmp/p.jpg";
    auto after = ad::afterCreateRequests(d, -500, 0);
    CHECK(after.size() == 1 && after[0].tdType() == "setChatPhoto");

    ad::CreateDraft c;
    c.kind = ad::ChatKind::Channel;
    CHECK(ad::createError(c) == "Enter a channel name.");
    c.title = "Weekend News";
    c.description = "All the news";
    CHECK(ad::createError(c).empty());  // channels need no members
    c.isPublic = true;
    c.username = "wk";
    CHECK(ad::createError(c) == "The link must have at least 5 characters.");
    c.username = "weekend_news";
    CHECK(ad::createError(c).empty());
    c.description = std::string(300, 'x');
    CHECK(ad::createError(c) == "The description is too long.");
    c.description = "All the news";
    Json cr = wire(ad::createRequest(c));
    CHECK(cr.tdType() == "createNewSupergroupChat");
    CHECK(boolean(cr, "is_channel"));
    CHECK(!boolean(cr, "is_forum"));
    CHECK(!boolean(cr, "for_import"));
    CHECK(str(cr, "description") == "All the news");
    CHECK(isNull(cr, "location"));
    c.members = {101};
    auto ca = ad::afterCreateRequests(c, -1009, 77);
    CHECK(ca.size() == 2);
    CHECK(ca[0].tdType() == "addChatMembers" && num(ca[0], "chat_id") == -1009);
    CHECK(ca[1].tdType() == "setSupergroupUsername" && num(ca[1], "supergroup_id") == 77 &&
          str(ca[1], "username") == "weekend_news");
    // No supergroup id yet: the username waits.
    CHECK(ad::afterCreateRequests(c, -1009, 0).size() == 1);

    ad::CreateDraft sg;
    sg.kind = ad::ChatKind::Supergroup;
    sg.title = "Big group";
    CHECK(ad::createError(sg).empty());
    CHECK(!boolean(wire(ad::createRequest(sg)), "is_channel"));

    // Answers.
    CHECK(ad::createdChatId(parse(R"({"@type":"createdBasicGroupChat","chat_id":-55,"failed_to_add_members":null})")) == -55);
    Json chat = parse(R"({"@type":"chat","id":-100123,"type":{"@type":"chatTypeSupergroup","supergroup_id":123,"is_channel":true}})");
    CHECK(ad::createdChatId(chat) == -100123);
    CHECK(ad::createdSupergroupId(chat) == 123);
    CHECK(ad::createdChatId(parse(R"({"@type":"error","code":400})")) == 0);
}

void testUsernames() {
    CHECK(ad::usernameError("hello_world").empty());
    CHECK(!ad::usernameError("").empty());
    CHECK(!ad::usernameError("1hello").empty());
    CHECK(!ad::usernameError("hell").empty());
    CHECK(!ad::usernameError("hello__w").empty());
    CHECK(!ad::usernameError("hello_").empty());
    CHECK(!ad::usernameError("hello-world").empty());
    CHECK(!ad::usernameError(std::string(33, 'a')).empty());
    CHECK(ad::usernameError(std::string(32, 'a')).empty());
    CHECK(!ad::usernameError("h\xC3\xA9llo").empty());
    CHECK(ad::usernameCheckMessage("checkChatUsernameResultOk").empty());
    CHECK(ad::usernameCheckMessage("checkChatUsernameResultUsernameOccupied") ==
          "This link is already taken.");
    CHECK(!ad::usernameCheckMessage("checkChatUsernameResultPublicChatsTooMany").empty());
    CHECK(!ad::usernameCheckMessage("weird").empty());
}

void testPermissions() {
    ad::Permissions p;
    Json j = wire(ad::permissionsJson(p));
    CHECK(j.tdType() == "chatPermissions");
    CHECK(boolean(j, "can_send_basic_messages"));
    CHECK(!boolean(j, "can_pin_messages"));
    CHECK(has(j, "can_create_topics") && has(j, "can_edit_tag") && has(j, "can_react_to_messages"));
    ad::Permissions back = ad::parsePermissions(j);
    CHECK(back == p);
    p.sendPolls = false;
    CHECK(back != p);
    CHECK(ad::parsePermissions(wire(ad::permissionsJson(p))) == p);
    CHECK(ad::totalCount(false) == 15);
    CHECK(ad::totalCount(true) == 16);
    ad::Permissions none = ad::parsePermissions(parse("{}"));
    CHECK(ad::enabledCount(none, false) == 0);
    ad::Permissions dflt;
    CHECK(ad::enabledCount(dflt, false) == 12);  // pin, change info, tag off
    int media = 0;
    for (const auto &r : ad::permissionRows(false)) media += r.media ? 1 : 0;
    CHECK(media == 9);
    // A user can't get more than the chat defaults.
    ad::Permissions user;
    user.pinMessages = true;
    ad::Permissions eff = ad::clampToDefaults(user, dflt);
    CHECK(!eff.pinMessages);
    CHECK(eff.sendBasic);

    Json req = wire(ad::setPermissionsRequest(-12, p));
    CHECK(req.tdType() == "setChatPermissions" && num(req, "chat_id") == -12);
    CHECK(req.find("permissions") && !boolean(*req.find("permissions"), "can_send_polls"));
}

void testRights() {
    ad::AdminRights r = ad::defaultRights(false);
    CHECK(r.deleteMessages && r.restrictMembers && r.pinMessages);
    CHECK(!r.promoteMembers && !r.isAnonymous && !r.postMessages);
    ad::AdminRights c = ad::defaultRights(true);
    CHECK(c.postMessages && c.editMessages && !c.restrictMembers);
    Json j = wire(ad::rightsJson(r));
    CHECK(j.tdType() == "chatAdministratorRights");
    CHECK(boolean(j, "can_manage_chat"));
    CHECK(has(j, "can_manage_direct_messages") && has(j, "can_send_welcome_messages"));
    CHECK(ad::parseRights(j) == r);
    // Rows: channel has post/edit, group has ban + anonymous.
    bool post = false, ban = false, anon = false;
    for (const auto &row : ad::rightRows(true, false)) post |= row.field == &ad::AdminRights::postMessages;
    for (const auto &row : ad::rightRows(false, false)) {
        ban |= row.field == &ad::AdminRights::restrictMembers;
        anon |= row.field == &ad::AdminRights::isAnonymous;
        CHECK(row.field != &ad::AdminRights::postMessages);
    }
    CHECK(post && ban && anon);
    bool topics = false;
    for (const auto &row : ad::rightRows(false, true)) topics |= row.field == &ad::AdminRights::manageTopics;
    CHECK(topics);
    // Grant rules.
    ad::AdminRights editor = ad::defaultRights(false);
    CHECK(ad::canGrant(editor, true, &ad::AdminRights::isAnonymous));
    CHECK(!ad::canGrant(editor, false, &ad::AdminRights::deleteMessages));  // can't add admins
    editor.promoteMembers = true;
    CHECK(ad::canGrant(editor, false, &ad::AdminRights::deleteMessages));
    editor.changeInfo = false;
    CHECK(!ad::canGrant(editor, false, &ad::AdminRights::changeInfo));
    CHECK(!ad::canGrant(editor, false, &ad::AdminRights::isAnonymous));
    // Summaries.
    CHECK(ad::rightsSummary(r, false, true) == "Owner");
    CHECK(ad::rightsSummary(ad::AdminRights{}, false, false) == "No rights");
    std::string sum = ad::rightsSummary(r, false, false);
    CHECK(sum.rfind("Can delete messages, ban users, invite", 0) == 0);
    CHECK(sum.find("+") != std::string::npos);

    Json pr = wire(ad::promoteRequest(-12, 102, r));
    CHECK(pr.tdType() == "setChatMemberStatus");
    CHECK(pr.find("member_id") && pr.find("member_id")->tdType() == "messageSenderUser" &&
          num(*pr.find("member_id"), "user_id") == 102);
    const Json *st = pr.find("status");
    CHECK(st && st->tdType() == "chatMemberStatusAdministrator");
    CHECK(st && st->find("rights") && boolean(*st->find("rights"), "can_restrict_members"));
    Json dm = wire(ad::dismissAdminRequest(-12, 102));
    CHECK(dm.find("status") && dm.find("status")->tdType() == "chatMemberStatusMember");
    Json tt = wire(ad::setAdminTitleRequest(-12, 102, "Organiser"));
    CHECK(tt.tdType() == "setChatMemberTag" && num(tt, "user_id") == 102 && str(tt, "tag") == "Organiser");
}

void testMembers() {
    Session s = makeSession();
    Json admins = parse(R"({"@type":"chatMembers","total_count":3,"members":[
      {"@type":"chatMember","member_id":{"@type":"messageSenderUser","user_id":102},"tag":"Mod",
       "status":{"@type":"chatMemberStatusAdministrator","can_be_edited":true,
                 "rights":{"@type":"chatAdministratorRights","can_delete_messages":true,"can_restrict_members":true}}},
      {"@type":"chatMember","member_id":{"@type":"messageSenderUser","user_id":101},"tag":"",
       "status":{"@type":"chatMemberStatusCreator","is_anonymous":false,"is_member":true}},
      {"@type":"chatMember","member_id":{"@type":"messageSenderUser","user_id":103},
       "status":{"@type":"chatMemberStatusMember","member_until_date":0}}]})");
    auto list = ad::parseAdmins(admins, s);
    CHECK(list.size() == 2);
    CHECK(list[0].isOwner && list[0].name == "Alex Morgan" && !list[0].canBeEdited);
    CHECK(!list[1].isOwner && list[1].canBeEdited && list[1].customTitle == "Mod");
    CHECK(list[1].rights.deleteMessages && list[1].rights.restrictMembers && !list[1].rights.changeInfo);

    Json banned = parse(R"({"members":[
      {"member_id":{"@type":"messageSenderUser","user_id":140},"status":{"@type":"chatMemberStatusBanned","banned_until_date":0}},
      {"member_id":{"@type":"messageSenderUser","user_id":103},"status":{"@type":"chatMemberStatusRestricted","is_member":true,
        "restricted_until_date":1900000000,"permissions":{"@type":"chatPermissions","can_send_basic_messages":true}}},
      {"member_id":{"@type":"messageSenderChat","chat_id":-1007},"status":{"@type":"chatMemberStatusBanned","banned_until_date":0}}]})");
    auto r = ad::parseRestricted(banned, s);
    CHECK(r.size() == 3);
    CHECK(r[0].banned && r[0].name == "Hannah Lee" && !r[0].isMember);
    CHECK(!r[1].banned && r[1].isMember && r[1].untilDate == 1900000000);
    CHECK(r[1].permissions.sendBasic && !r[1].permissions.sendPhotos);
    CHECK(r[2].userId == -1007);  // a banned channel

    const int64_t now = 1800000000;
    CHECK(ad::untilLabel(0, now) == "Forever");
    CHECK(ad::untilLabel(now + 10, now) == "Forever");
    CHECK(ad::untilLabel(now + 400LL * 86400, now) == "Forever");
    CHECK(ad::untilLabel(now + 1800, now) == "For 30 more minutes");
    CHECK(ad::untilLabel(now + 3 * 3600, now) == "For 3 more hours");
    CHECK(ad::untilLabel(now + 2 * 86400, now) == "For 2 more days");
    CHECK(ad::untilLabel(now + 20 * 86400, now).rfind("Until ", 0) == 0);
    CHECK(ad::durationLabel(0) == "Forever");
    CHECK(ad::durationLabel(3600) == "1 hour");
    CHECK(ad::durationLabel(86400) == "1 day");
    CHECK(ad::durationLabel(7 * 86400) == "1 week");
    CHECK(ad::durationLabel(30 * 86400) == "30 days");
    CHECK(ad::restrictDurations().back() == 0);

    Json ban = wire(ad::banRequest(-12, 140, 0));
    CHECK(ban.find("status")->tdType() == "chatMemberStatusBanned" &&
          num(*ban.find("status"), "banned_until_date") == 0);
    Json unban = wire(ad::unbanRequest(-12, 140));
    CHECK(unban.find("status")->tdType() == "chatMemberStatusLeft");
    ad::Permissions p;
    p.sendPhotos = false;
    Json rr = wire(ad::restrictRequest(-12, 103, p, now + 3600));
    const Json *st = rr.find("status");
    CHECK(st && st->tdType() == "chatMemberStatusRestricted");
    CHECK(st && boolean(*st, "is_member") && num(*st, "restricted_until_date") == now + 3600);
    CHECK(st && !boolean(*st->find("permissions"), "can_send_photos"));
    CHECK(wire(ad::liftRestrictionsRequest(-12, 103)).find("status")->tdType() == "chatMemberStatusMember");
    Json mr = wire(ad::membersRequest(-12, "chatMembersFilterBanned", "ha"));
    CHECK(mr.tdType() == "searchChatMembers" && str(mr, "query") == "ha" && num(mr, "limit") == 200);
    CHECK(mr.find("filter") && mr.find("filter")->tdType() == "chatMembersFilterBanned");
}

void testSettings() {
    ad::ChatSettings s;
    ad::applyChat(s, parse(R"({"@type":"chat","id":-100777,"title":"Weekend Club",
      "type":{"@type":"chatTypeSupergroup","supergroup_id":777,"is_channel":false},
      "photo":{"@type":"chatPhotoInfo"},"has_protected_content":true,
      "permissions":{"@type":"chatPermissions","can_send_basic_messages":true,"can_invite_users":true},
      "available_reactions":{"@type":"chatAvailableReactionsSome","reactions":[
         {"@type":"reactionTypeEmoji","emoji":"A"},{"@type":"reactionTypeCustomEmoji","custom_emoji_id":5},
         {"@type":"reactionTypeEmoji","emoji":"B"}],"max_reaction_count":11}})"));
    CHECK(s.chatId == -100777 && s.title == "Weekend Club");
    CHECK(s.kind == ad::ChatKind::Supergroup && s.supergroupId == 777);
    CHECK(s.hasPhoto && s.protectedContent);
    CHECK(s.permissions.sendBasic && s.permissions.inviteUsers && !s.permissions.sendPhotos);
    CHECK(s.reactions == ad::Reactions::Some && s.reactionEmoji.size() == 2);
    CHECK(ad::reactionsLabel(s) == "2 reactions");
    ad::ChatSettings none;
    ad::applyChat(none, parse(R"({"available_reactions":{"@type":"chatAvailableReactionsSome","reactions":[]}})"));
    CHECK(none.reactions == ad::Reactions::None && ad::reactionsLabel(none) == "No reactions");

    ad::applySupergroup(s, parse(R"({"@type":"supergroup","id":777,"is_channel":false,"is_forum":true,
      "member_count":42,"sign_messages":false,
      "usernames":{"@type":"usernames","active_usernames":["weekendclub"],"editable_username":"weekendclub"},
      "status":{"@type":"chatMemberStatusAdministrator","can_be_edited":false,
        "rights":{"can_change_info":true,"can_promote_members":true}}})"));
    CHECK(s.forum && s.memberCount == 42 && s.username == "weekendclub");
    CHECK(!s.isOwner && s.myRights.changeInfo && s.myRights.promoteMembers && !s.myRights.deleteMessages);
    ad::applyFullInfo(s, parse(R"({"@type":"supergroupFullInfo","description":"Hikes","slow_mode_delay":60,
      "linked_chat_id":-100888,"is_all_history_available":false,"member_count":43,
      "administrator_count":3,"banned_count":2,"restricted_count":1,
      "invite_link":{"@type":"chatInviteLink","invite_link":"https://t.me/+abc","is_primary":true}})"));
    CHECK(s.description == "Hikes" && s.slowModeDelay == 60 && s.linkedChatId == -100888);
    CHECK(!s.allHistoryAvailable && s.adminCount == 3 && s.bannedCount == 2 && s.restrictedCount == 1);
    CHECK(s.primaryLink == "https://t.me/+abc" && s.loaded && s.memberCount == 43);

    ad::ChatSettings ch;
    ad::applySupergroup(ch, parse(R"({"id":5,"is_channel":true,"sign_messages":true,"show_message_sender":true,
      "usernames":null,"status":{"@type":"chatMemberStatusCreator"}})"));
    CHECK(ad::isChannel(ch) && ch.signMessages && ch.showAuthorProfiles && ch.username.empty());
    CHECK(ch.isOwner && ch.myRights.postMessages && ch.myRights.promoteMembers);

    ad::ChatSettings basic;
    ad::applyChat(basic, parse(R"({"id":-9,"title":"Small","type":{"@type":"chatTypeBasicGroup","basic_group_id":9}})"));
    CHECK(basic.kind == ad::ChatKind::BasicGroup && basic.basicGroupId == 9);
    ad::applyFullInfo(basic, parse(R"({"@type":"basicGroupFullInfo","description":"d","members":[
      {"status":{"@type":"chatMemberStatusCreator"}},{"status":{"@type":"chatMemberStatusMember"}},
      {"status":{"@type":"chatMemberStatusAdministrator"}}]})"));
    CHECK(basic.memberCount == 3 && basic.adminCount == 2 && basic.description == "d");

    // Diff: no changes, no requests.
    CHECK(ad::diffRequests(s, s).empty());
    ad::ChatSettings e = s;
    e.title = "Weekend Club 2";
    e.description = "New";
    e.username = "";
    e.permissions.sendPolls = true;
    e.slowModeDelay = 0;
    e.reactions = ad::Reactions::All;
    e.protectedContent = false;
    e.allHistoryAvailable = true;
    e.photoPath = "/tmp/a.png";
    auto reqs = ad::diffRequests(s, e);
    std::vector<std::string> types;
    for (const auto &r : reqs) types.push_back(r.tdType());
    auto hasType = [&](const char *t) {
        for (const auto &x : types)
            if (x == t) return true;
        return false;
    };
    CHECK(reqs.size() == 9);
    CHECK(hasType("setChatTitle") && hasType("setChatDescription") && hasType("setChatPhoto"));
    CHECK(hasType("setSupergroupUsername") && hasType("setChatPermissions"));
    CHECK(hasType("setChatSlowModeDelay") && hasType("setChatAvailableReactions"));
    CHECK(hasType("toggleChatHasProtectedContent") && hasType("toggleSupergroupIsAllHistoryAvailable"));
    for (const auto &r : reqs)
        if (r.tdType() == "setSupergroupUsername") CHECK(str(r, "username").empty() && num(r, "supergroup_id") == 777);
    // Group unlinking its channel: the channel's discussion is cleared.
    ad::ChatSettings unl = s;
    unl.linkedChatId = 0;
    auto ur = ad::diffRequests(s, unl);
    CHECK(ur.size() == 1 && ur[0].tdType() == "setChatDiscussionGroup");
    CHECK(num(ur[0], "chat_id") == -100888 && num(ur[0], "discussion_chat_id") == 0);
    // Channel linking a group.
    ad::ChatSettings c1;
    c1.chatId = -100555;
    c1.kind = ad::ChatKind::Channel;
    c1.supergroupId = 555;
    ad::ChatSettings c2 = c1;
    c2.linkedChatId = -100777;
    c2.signMessages = true;
    c2.showAuthorProfiles = true;
    c2.permissions.sendPolls = false;  // ignored for channels
    c2.slowModeDelay = 10;              // ignored for channels
    auto cr = ad::diffRequests(c1, c2);
    CHECK(cr.size() == 2);
    CHECK(cr[0].tdType() == "setChatDiscussionGroup" && num(cr[0], "chat_id") == -100555 &&
          num(cr[0], "discussion_chat_id") == -100777);
    CHECK(cr[1].tdType() == "toggleSupergroupSignMessages" && boolean(cr[1], "sign_messages") &&
          boolean(cr[1], "show_message_sender"));
    // Basic groups never get supergroup-only requests.
    ad::ChatSettings b2 = basic;
    b2.username = "x";
    b2.slowModeDelay = 30;
    b2.allHistoryAvailable = false;
    b2.linkedChatId = 5;
    CHECK(ad::diffRequests(basic, b2).empty());

    CHECK(ad::slowModeSteps().front() == 0 && ad::slowModeSteps().back() == 3600);
    CHECK(ad::slowModeLabel(0) == "Off" && ad::slowModeLabel(10) == "10s");
    CHECK(ad::slowModeLabel(300) == "5m" && ad::slowModeLabel(3600) == "1h");
    CHECK(ad::defaultReactions().size() == 12);

    // Requests.
    Json sm = wire(ad::setSlowModeRequest(-12, 60));
    CHECK(sm.tdType() == "setChatSlowModeDelay" && num(sm, "slow_mode_delay") == 60);
    Json ra = wire(ad::setReactionsRequest(-12, ad::Reactions::All, {}));
    CHECK(ra.find("available_reactions")->tdType() == "chatAvailableReactionsAll");
    Json rs = wire(ad::setReactionsRequest(-12, ad::Reactions::Some, {"A", "B"}));
    const Json *ar = rs.find("available_reactions");
    CHECK(ar->tdType() == "chatAvailableReactionsSome" && ar->find("reactions")->arr.size() == 2);
    CHECK(str(ar->find("reactions")->arr[0], "emoji") == "A");
    CHECK(ar->find("reactions")->arr[0].tdType() == "reactionTypeEmoji");
    Json rn = wire(ad::setReactionsRequest(-12, ad::Reactions::None, {"A"}));
    CHECK(rn.find("available_reactions")->find("reactions")->arr.empty());
    Json ph = wire(ad::setPhotoRequest(-12, "/x.jpg"));
    CHECK(ph.find("photo")->tdType() == "inputChatPhotoStatic");
    CHECK(str(*ph.find("photo")->find("photo"), "path") == "/x.jpg");
    CHECK(ph.find("photo")->find("photo")->tdType() == "inputFileLocal");
    CHECK(wire(ad::protectedContentRequest(-12, true)).tdType() == "toggleChatHasProtectedContent");
    CHECK(boolean(wire(ad::allHistoryRequest(7, true)), "is_all_history_available"));
    CHECK(wire(ad::checkUsernameRequest(-12, "abc")).tdType() == "checkChatUsername");
    CHECK(wire(ad::suitableDiscussionChatsRequest()).tdType() == "getSuitableDiscussionChats");
    CHECK(num(wire(ad::supergroupFullInfoRequest(7)), "supergroup_id") == 7);
    CHECK(num(wire(ad::basicGroupFullInfoRequest(9)), "basic_group_id") == 9);
    CHECK(wire(ad::getSupergroupRequest(7)).tdType() == "getSupergroup");
    CHECK(wire(ad::getChatRequest(-12)).tdType() == "getChat");
}

void testLinks() {
    const int64_t now = 1800000000;
    Json links = parse(R"({"@type":"chatInviteLinks","total_count":3,"invite_links":[
      {"@type":"chatInviteLink","invite_link":"https://t.me/+bbb","name":"Hike","creator_user_id":101,
       "date":1799990000,"expiration_date":1800172800,"member_limit":10,"member_count":3,
       "pending_join_request_count":0,"creates_join_request":false,"is_primary":false,"is_revoked":false},
      {"@type":"chatInviteLink","invite_link":"https://t.me/+aaa","name":"","creator_user_id":101,
       "date":1700000000,"is_primary":true},
      {"@type":"chatInviteLink","invite_link":"https://t.me/+ccc","name":"Old","is_revoked":true,"date":1799999999}]})");
    auto l = ad::parseLinks(links);
    CHECK(l.size() == 3);
    CHECK(l[0].name == "Hike" && l[0].memberLimit == 10 && l[0].memberCount == 3);
    ad::sortLinks(l);
    CHECK(l[0].isPrimary && l[1].name == "Hike" && l[2].isRevoked);
    CHECK(ad::linkTitle(l[0]) == "t.me/+aaa");
    CHECK(ad::linkTitle(l[1]) == "Hike");
    CHECK(ad::linkSubtitle(l[2], now) == "Revoked");
    CHECK(ad::linkSubtitle(l[0], now) == "No one joined yet");
    std::string sub = ad::linkSubtitle(l[1], now);
    CHECK(sub.find("3 joined") != std::string::npos);
    CHECK(sub.find("7 can join") != std::string::npos);
    CHECK(sub.find("expires in 2 days") != std::string::npos);
    CHECK(!ad::isExpired(l[1], now) && ad::isExpired(l[1], now + 3 * 86400));
    CHECK(ad::linkSubtitle(l[1], now + 3 * 86400).find("Expired") != std::string::npos);
    ad::InviteLink full = l[1];
    full.memberCount = 10;
    CHECK(ad::isExhausted(full) && ad::linkSubtitle(full, now).find("Limit reached") != std::string::npos);
    ad::InviteLink reqLink;
    reqLink.link = "https://t.me/+r";
    reqLink.createsJoinRequest = true;
    CHECK(ad::linkSubtitle(reqLink, now) == "Admins approve new members");
    reqLink.pendingRequests = 2;
    CHECK(ad::linkSubtitle(reqLink, now) == "2 requests");

    // Revoke: the old primary becomes revoked, a new primary arrives.
    Json rev = parse(R"({"invite_links":[
      {"invite_link":"https://t.me/+aaa","is_primary":true,"is_revoked":true,"date":1700000000},
      {"invite_link":"https://t.me/+new","is_primary":true,"is_revoked":false,"date":1800000000}]})");
    ad::applyRevoke(l, rev);
    CHECK(l.size() == 4);
    CHECK(l[0].link == "https://t.me/+new" && l[0].isPrimary && !l[0].isRevoked);
    CHECK(l.back().isRevoked);
    int revoked = 0;
    for (const auto &x : l) revoked += x.isRevoked ? 1 : 0;
    CHECK(revoked == 2);

    CHECK(ad::linkDraftError("", 0, false).empty());
    CHECK(ad::linkDraftError("Name", 10, false).empty());
    CHECK(!ad::linkDraftError(std::string(33, 'n'), 0, false).empty());
    CHECK(!ad::linkDraftError("", 10, true).empty());
    CHECK(!ad::linkDraftError("", 100000, false).empty());
    CHECK(ad::expiryPresets().back() == 0 && ad::usageLimitPresets().back() == 0);

    Session s = makeSession();
    auto lm = ad::parseLinkMembers(parse(R"({"total_count":2,"members":[
      {"user_id":102,"joined_chat_date":1799000000,"via_chat_folder_invite_link":false,"approver_user_id":0},
      {"user_id":103,"joined_chat_date":1799100000,"approver_user_id":101}]})"), s);
    CHECK(lm.size() == 2 && lm[0].name == "Maya Patel" && lm[1].approverUserId == 101);

    // Requests.
    Json gl = wire(ad::linksRequest(-12, 100, false));
    CHECK(gl.tdType() == "getChatInviteLinks" && num(gl, "creator_user_id") == 100);
    CHECK(!boolean(gl, "is_revoked") && num(gl, "limit") == 100 && str(gl, "offset_invite_link").empty());
    CHECK(boolean(wire(ad::linksRequest(-12, 100, true)), "is_revoked"));
    Json cl = wire(ad::createLinkRequest(-12, "Hike", now + 86400, 20, false));
    CHECK(cl.tdType() == "createChatInviteLink" && str(cl, "name") == "Hike");
    CHECK(num(cl, "expiration_date") == now + 86400 && num(cl, "member_limit") == 20);
    // Join-request links never carry a usage limit.
    Json cj = wire(ad::createLinkRequest(-12, "", 0, 20, true));
    CHECK(num(cj, "member_limit") == 0 && boolean(cj, "creates_join_request"));
    Json el = wire(ad::editLinkRequest(-12, "https://t.me/+bbb", "New", 0, 5, false));
    CHECK(el.tdType() == "editChatInviteLink" && str(el, "invite_link") == "https://t.me/+bbb");
    CHECK(num(el, "member_limit") == 5);
    CHECK(wire(ad::revokeLinkRequest(-12, "x")).tdType() == "revokeChatInviteLink");
    CHECK(wire(ad::deleteRevokedLinkRequest(-12, "x")).tdType() == "deleteRevokedChatInviteLink");
    Json da = wire(ad::deleteAllRevokedRequest(-12, 100));
    CHECK(da.tdType() == "deleteAllRevokedChatInviteLinks" && num(da, "creator_user_id") == 100);
    Json mm = wire(ad::linkMembersRequest(-12, "x"));
    CHECK(mm.tdType() == "getChatInviteLinkMembers" && isNull(mm, "offset_member"));
    CHECK(!boolean(mm, "only_with_expired_subscription"));
}

void testJoinByLink() {
    CHECK(ad::normalizeInviteLink("https://t.me/+AbCdEf123456") == "https://t.me/+AbCdEf123456");
    CHECK(ad::normalizeInviteLink("  t.me/joinchat/AbCdEf123456 ") == "https://t.me/+AbCdEf123456");
    CHECK(ad::normalizeInviteLink("tg://join?invite=AbCdEf12_-xy") == "https://t.me/+AbCdEf12_-xy");
    CHECK(ad::normalizeInviteLink("+AbCdEf123456") == "https://t.me/+AbCdEf123456");
    CHECK(ad::normalizeInviteLink("https://t.me/+AbCdEf123456?start=1") == "https://t.me/+AbCdEf123456");
    CHECK(ad::normalizeInviteLink("https://t.me/durov").empty());
    CHECK(ad::normalizeInviteLink("hello").empty());
    CHECK(ad::normalizeInviteLink("t.me/+abc").empty());  // too short
    CHECK(ad::normalizeInviteLink("t.me/+abc$%^&*()xyz").empty());

    ad::LinkPreview p = ad::parseLinkPreview(parse(R"({"@type":"chatInviteLinkInfo","chat_id":0,
      "type":{"@type":"inviteLinkChatTypeChannel"},"title":"Daily News","description":"News",
      "member_count":1500,"member_user_ids":[101,102],"creates_join_request":false,"is_public":false})"));
    CHECK(p.title == "Daily News" && p.type == "Channel" && p.memberCount == 1500);
    CHECK(p.memberIds.size() == 2 && p.chatId == 0);
    CHECK(ad::joinButtonLabel(p) == "Join channel");
    p.type = "Group";
    CHECK(ad::joinButtonLabel(p) == "Join group");
    p.createsJoinRequest = true;
    CHECK(ad::joinButtonLabel(p) == "Request to join");
    CHECK(wire(ad::checkLinkRequest("https://t.me/+x")).tdType() == "checkChatInviteLink");
    Json j = wire(ad::joinByLinkRequest("https://t.me/+x"));
    CHECK(j.tdType() == "joinChatByInviteLink" && str(j, "invite_link") == "https://t.me/+x");
}

void testJoinRequests() {
    Session s = makeSession();
    auto r = ad::parseJoinRequests(parse(R"({"@type":"chatJoinRequests","total_count":2,"requests":[
      {"@type":"chatJoinRequest","user_id":140,"date":1799000000,"bio":"Climber"},
      {"user_id":999,"date":1799000100,"bio":""}]})"), s);
    CHECK(r.size() == 2 && r[0].name == "Hannah Lee" && r[0].bio == "Climber");
    CHECK(r[1].name == "User 999");
    ad::Pending p = ad::parsePending(parse(R"({"@type":"chatJoinRequestsInfo","total_count":1,"user_ids":[140]})"));
    CHECK(p.count == 1 && p.userIds.size() == 1);
    CHECK(ad::pendingBarText(p, s) == "Hannah Lee wants to join");
    p.count = 4;
    CHECK(ad::pendingBarText(p, s) == "4 requests to join");
    CHECK(ad::pendingBarText(ad::parsePending(Json()), s).empty());
    Json gr = wire(ad::joinRequestsRequest(-12, "", "", 50));
    CHECK(gr.tdType() == "getChatJoinRequests" && isNull(gr, "offset_request") && num(gr, "limit") == 50);
    Json pr = wire(ad::processRequest(-12, 140, true));
    CHECK(pr.tdType() == "processChatJoinRequest" && num(pr, "user_id") == 140 && boolean(pr, "approve"));
    Json pa = wire(ad::processAllRequest(-12, "", false));
    CHECK(pa.tdType() == "processChatJoinRequests" && !boolean(pa, "approve") && str(pa, "invite_link").empty());
}

void testLog() {
    Session s = makeSession();
    Json events = parse(R"({"@type":"chatEvents","events":[
      {"id":"9","date":1799000000,"member_id":{"@type":"messageSenderUser","user_id":101},
       "action":{"@type":"chatEventTitleChanged","old_title":"Old","new_title":"New"}},
      {"id":8,"date":1798000000,"member_id":{"@type":"messageSenderUser","user_id":102},
       "action":{"@type":"chatEventMessageDeleted","message":{"content":{"@type":"messageText","text":{"text":"spam!"}}}}},
      {"id":7,"date":1797000000,"member_id":{"@type":"messageSenderUser","user_id":101},
       "action":{"@type":"chatEventMemberPromoted","user_id":103,
         "old_status":{"@type":"chatMemberStatusMember"},"new_status":{"@type":"chatMemberStatusAdministrator"}}},
      {"id":6,"date":1796000000,"member_id":{"@type":"messageSenderUser","user_id":101},
       "action":{"@type":"chatEventMemberRestricted","member_id":{"@type":"messageSenderUser","user_id":140},
         "old_status":{"@type":"chatMemberStatusMember"},"new_status":{"@type":"chatMemberStatusBanned"}}},
      {"id":5,"date":1795000000,"member_id":{"@type":"messageSenderUser","user_id":140},
       "action":{"@type":"chatEventMemberJoinedByInviteLink","invite_link":{"invite_link":"https://t.me/+x","name":"Hike"}}},
      {"id":4,"date":1794000000,"member_id":{"@type":"messageSenderUser","user_id":101},
       "action":{"@type":"chatEventSlowModeDelayChanged","old_slow_mode_delay":0,"new_slow_mode_delay":300}},
      {"id":3,"date":1793000000,"member_id":{"@type":"messageSenderUser","user_id":101},
       "action":{"@type":"chatEventForumTopicCreated","topic_info":{}}},
      {"id":2,"date":1792000000,"member_id":{"@type":"messageSenderUser","user_id":102},
       "action":{"@type":"chatEventMessagePinned","message":{"content":{"@type":"messagePhoto","caption":{"text":""}}}}},
      {"id":1,"date":1791000000,"member_id":{"@type":"messageSenderUser","user_id":101},
       "action":{"@type":"chatEventInviteLinkRevoked","invite_link":{"invite_link":"https://t.me/+zz","name":""}}}]})");
    auto ev = ad::parseEvents(events, s);
    CHECK(ev.size() == 9);
    CHECK(ev[0].id == 9 && ev[0].kind == ad::EventKind::Info);
    CHECK(ev[0].text == "Alex Morgan changed the title to \xE2\x80\x9CNew\xE2\x80\x9D");
    CHECK(ev[0].detail == "Was \xE2\x80\x9COld\xE2\x80\x9D");
    CHECK(ev[1].kind == ad::EventKind::Deletions && ev[1].detail == "spam!");
    CHECK(ev[2].kind == ad::EventKind::Promotions && ev[2].text == "Alex Morgan made Emma Wilson an admin");
    CHECK(ev[3].kind == ad::EventKind::Restrictions && ev[3].text == "Alex Morgan removed Hannah Lee");
    CHECK(ev[4].kind == ad::EventKind::Joins && ev[4].text == "Hannah Lee joined via Hike");
    CHECK(ev[5].kind == ad::EventKind::Settings && ev[5].text == "Alex Morgan set slow mode to 5m");
    CHECK(ev[6].kind == ad::EventKind::Other && ev[6].text == "Alex Morgan: forum topic created");
    CHECK(ev[7].kind == ad::EventKind::Pins && ev[7].detail == "Photo");
    CHECK(ev[8].kind == ad::EventKind::Links && ev[8].text == "Alex Morgan revoked t.me/+zz");

    ad::LogFilter f;
    CHECK(f.all());
    CHECK(wire([&] { Json j = Json::makeObj(); j.set("f", ad::logFiltersJson(f)); return j; }()).find("f")->isNull());
    CHECK(ad::filterEvents(ev, f).size() == 9);
    f.kinds[(int)ad::EventKind::Deletions] = false;
    CHECK(!f.all());
    CHECK(ad::filterEvents(ev, f).size() == 8);
    Json fj = wire(ad::logFiltersJson(f));
    CHECK(fj.tdType() == "chatEventLogFilters");
    CHECK(!boolean(fj, "message_deletions") && boolean(fj, "message_edits") && boolean(fj, "member_tag_changes"));
    f.admins = {102};
    auto only = ad::filterEvents(ev, f);
    CHECK(only.size() == 1 && only[0].id == 2);
    Json lr = wire(ad::eventLogRequest(-12, "spam", 0, f, 50));
    CHECK(lr.tdType() == "getChatEventLog" && str(lr, "query") == "spam" && num(lr, "limit") == 50);
    CHECK(lr.find("user_ids")->arr.size() == 1 && lr.find("user_ids")->arr[0].asInt() == 102);
    CHECK(lr.find("filters")->tdType() == "chatEventLogFilters");
    CHECK(num(lr, "from_event_id") == 0);
    for (int k = 0; k < ad::kEventKinds; k++) CHECK(std::strlen(ad::eventKindLabel((ad::EventKind)k)) > 0);
}

void testConfirms() {
    using C = ad::Confirm;
    for (C c : {C::DismissAdmin, C::RemoveUser, C::Unban, C::LiftRestrictions, C::RevokeLink,
                C::DeleteLink, C::DeleteAllRevoked, C::ApproveAll, C::DeclineAll, C::MakePrivate,
                C::DiscardChanges}) {
        ad::ConfirmText t = ad::confirmText(c, "Maya", 3);
        CHECK(!t.title.empty() && !t.body.empty() && !t.action.empty());
    }
    // Explicit scope: who / what / how many.
    CHECK(ad::confirmText(C::DismissAdmin, "Maya").body.find("Maya") != std::string::npos);
    CHECK(ad::confirmText(C::RemoveUser, "Maya").title == "Remove Maya?");
    CHECK(ad::confirmText(C::DeleteAllRevoked, "", 4).body.find("4 revoked links") != std::string::npos);
    CHECK(ad::confirmText(C::ApproveAll, "Weekend Club", 3).body.find("3 people") != std::string::npos);
    CHECK(!ad::confirmText(C::ApproveAll, "x", 1).danger);
    CHECK(ad::confirmText(C::DeclineAll, "x", 2).danger);
    CHECK(ad::confirmText(C::MakePrivate, "weekendclub").body.find("t.me/weekendclub") != std::string::npos);
}

void testMock() {
    Session s = makeSession();
    telim::data::Chat c;
    c.id = -12;
    c.title = "Weekend Club";
    c.kind = "Group";
    const int64_t now = 1800000000;
    ad::MockWorld w = ad::mockWorld(c, s, now);
    CHECK(w.settings.loaded && w.settings.isOwner && w.settings.title == "Weekend Club");
    CHECK(!ad::isChannel(w.settings));
    CHECK(!w.admins.empty() && w.admins[0].isOwner);
    CHECK(w.admins.size() >= 2);
    CHECK(w.settings.adminCount == (int)w.admins.size());
    CHECK(w.removed.size() == 2 && w.restricted.size() == 1);
    CHECK(w.links.size() == 4 && w.links[0].isPrimary && w.links.back().isRevoked);
    CHECK(w.linkMembers[w.links[0].link].size() == 5);
    CHECK(w.requests.size() == 3);
    CHECK(w.events.size() == 12);
    for (size_t i = 1; i < w.events.size(); i++) CHECK(w.events[i - 1].date >= w.events[i].date);
    c.kind = "Channel";
    c.id = -4;
    ad::MockWorld ch = ad::mockWorld(c, s, now);
    CHECK(ad::isChannel(ch.settings) && ch.settings.signMessages && ch.restricted.empty());
    CHECK(ch.settings.reactions == ad::Reactions::Some && ch.settings.reactionEmoji.size() == 3);
}


// The view's TDLib routing (live mode, no server: TdClient hands out
// @extra ids and the test answers them).
int64_t extraFor(const ad::View &v, ad::Purpose p) {
    for (const auto &kv : v.inflight)
        if (kv.second.purpose == p) return kv.first;
    return 0;
}
Json answer(const std::string &body, int64_t extra) {
    Json j = parse(body);
    j.set("@extra", Json::makeInt(extra));
    return j;
}

void testViewRouting() {
    Session s = makeSession();
    telim::data::Chat c;
    c.id = -100777;
    c.title = "Weekend Club";
    c.kind = "Group";
    c.supergroupId = 777;
    c.memberStatus = 2;
    s.addChat(c);
    telim::TdClient td;
    telim::ApiWrap api(td, s);
    ad::View v;
    CHECK(ad::canManage(c));
    telim::data::Chat member = c;
    member.memberStatus = 1;
    CHECK(!ad::canManage(member));
    telim::data::Chat priv = c;
    priv.kind = "Chat";
    priv.memberStatus = 3;
    CHECK(!ad::canManage(priv));

    ad::openManage(v, c, s, api, false);
    CHECK(v.open && v.stack.size() == 1 && v.stack[0] == ad::Screen::Edit);
    CHECK(v.loading);
    CHECK(v.inflight.size() == 3);
    int64_t eChat = extraFor(v, ad::Purpose::Chat);
    int64_t eSg = extraFor(v, ad::Purpose::Supergroup);
    int64_t eFull = extraFor(v, ad::Purpose::FullInfo);
    CHECK(eChat && eSg && eFull);
    // Unrelated frames are not consumed.
    CHECK(!ad::applyFrame(v, s, answer(R"({"@type":"ok"})", 999999)));
    CHECK(ad::applyFrame(v, s, answer(R"({"@type":"chat","id":-100777,"title":"Weekend Club",
      "type":{"@type":"chatTypeSupergroup","supergroup_id":777,"is_channel":false},
      "permissions":{"@type":"chatPermissions","can_send_basic_messages":true}})", eChat)));
    CHECK(ad::applyFrame(v, s, answer(R"({"@type":"supergroup","id":777,"member_count":9,
      "usernames":{"active_usernames":["weekendclub"]},
      "status":{"@type":"chatMemberStatusAdministrator","rights":{"can_promote_members":true,"can_change_info":true}}})", eSg)));
    CHECK(ad::applyFrame(v, s, answer(R"({"@type":"supergroupFullInfo","description":"Hikes","slow_mode_delay":30,
      "administrator_count":2})", eFull)));
    CHECK(!v.loading && v.inflight.empty());
    CHECK(v.edit.loaded && v.edit.description == "Hikes" && v.edit.slowModeDelay == 30);
    CHECK(v.edit.username == "weekendclub" && v.wantPublic);
    CHECK(std::string(v.titleBuf) == "Weekend Club" && std::string(v.userBuf) == "weekendclub");
    CHECK(v.data[c.id].settings.myRights.promoteMembers);

    // Opening on a list screen loads it.
    ad::openManage(v, c, s, api, false, ad::Screen::Admins);
    CHECK(v.stack.size() == 2 && v.stack.back() == ad::Screen::Admins);
    int64_t eAdm = extraFor(v, ad::Purpose::Admins);
    CHECK(eAdm != 0);
    CHECK(ad::applyFrame(v, s, answer(R"({"@type":"chatMembers","members":[
      {"member_id":{"@type":"messageSenderUser","user_id":101},"status":{"@type":"chatMemberStatusCreator"}},
      {"member_id":{"@type":"messageSenderUser","user_id":102},"status":{"@type":"chatMemberStatusAdministrator","can_be_edited":true,"rights":{}}}]})", eAdm)));
    CHECK(v.data[c.id].admins.size() == 2 && v.data[c.id].admins[0].isOwner);
    ad::openManage(v, c, s, api, false, ad::Screen::Links);
    int64_t eLinks = extraFor(v, ad::Purpose::Links);
    int64_t eRev = extraFor(v, ad::Purpose::RevokedLinks);
    CHECK(eLinks && eRev);
    CHECK(ad::applyFrame(v, s, answer(R"({"@type":"chatInviteLinks","invite_links":[{"invite_link":"https://t.me/+p","is_primary":true}]})", eLinks)));
    CHECK(ad::applyFrame(v, s, answer(R"({"@type":"chatInviteLinks","invite_links":[{"invite_link":"https://t.me/+r","is_revoked":true}]})", eRev)));
    CHECK(v.data[c.id].links.size() == 2 && v.data[c.id].links[0].isPrimary);
    ad::openManage(v, c, s, api, false, ad::Screen::Requests);
    int64_t eReq = extraFor(v, ad::Purpose::Requests);
    CHECK(ad::applyFrame(v, s, answer(R"({"@type":"error","code":400,"message":"CHAT_ADMIN_REQUIRED"})", eReq)));
    CHECK(v.toast.find("CHAT_ADMIN_REQUIRED") != std::string::npos);
    v.toast.clear();
    ad::openManage(v, c, s, api, false, ad::Screen::Log);
    int64_t eLog = extraFor(v, ad::Purpose::Log);
    CHECK(ad::applyFrame(v, s, answer(R"({"@type":"chatEvents","events":[{"id":1,"date":1,
      "member_id":{"@type":"messageSenderUser","user_id":101},"action":{"@type":"chatEventMemberLeft"}}]})", eLog)));
    CHECK(v.data[c.id].events.size() == 1 && v.data[c.id].events[0].text == "Alex Morgan left the chat");

    // Pending join requests: observed, not consumed.
    CHECK(!ad::applyFrame(v, s, parse(R"({"@type":"updateChatPendingJoinRequests","chat_id":-100777,
      "pending_join_requests":{"total_count":2,"user_ids":[140,141]}})")));
    CHECK(ad::pendingCount(v, -100777) == 2);
    CHECK(!ad::applyFrame(v, s, parse(R"({"@type":"updateChatPendingJoinRequests","chat_id":-100777,"pending_join_requests":null})")));
    CHECK(ad::pendingCount(v, -100777) == 0);
    CHECK(!ad::applyFrame(v, s, parse(R"({"@type":"updateNewChat","chat":{"id":-5,"pending_join_requests":{"total_count":1,"user_ids":[140]}}})")));
    CHECK(ad::pendingCount(v, -5) == 1);

    // Create: the follow-ups wait for the chat id.
    v.createdDraft = ad::CreateDraft{};
    v.createdDraft.kind = ad::ChatKind::Channel;
    v.createdDraft.title = "News";
    v.createdDraft.members = {101};
    v.createdDraft.isPublic = true;
    v.createdDraft.username = "weekend_news";
    ad::InFlight cf;
    cf.purpose = ad::Purpose::Create;
    v.inflight[5000] = cf;
    v.creating = true;
    v.createOpen = true;
    CHECK(ad::applyFrame(v, s, answer(R"({"@type":"chat","id":-100555,"type":{"@type":"chatTypeSupergroup","supergroup_id":555,"is_channel":true}})", 5000)));
    CHECK(!v.creating && !v.createOpen && v.openChatId == -100555);
    CHECK(v.followUps.size() == 2 && v.followChatId == -100555);
    CHECK(v.followUps[1].tdType() == "setSupergroupUsername" && num(v.followUps[1], "supergroup_id") == 555);
    CHECK(v.toast == "Channel created");
    v.inflight[5001] = cf;
    v.createOpen = true;
    CHECK(ad::applyFrame(v, s, answer(R"({"@type":"error","message":"USERNAME_OCCUPIED"})", 5001)));
    CHECK(v.createError == "USERNAME_OCCUPIED" && v.createOpen);

    // Join by link.
    ad::openJoin(v, "not a link", s, api, false);
    CHECK(v.joinOpen && v.joinError == "This isn't an invite link." && !v.previewLoaded);
    ad::openJoin(v, "t.me/+AbCdEf123456", s, api, false);
    CHECK(v.joinLink == "https://t.me/+AbCdEf123456" && v.joinError.empty());
    int64_t eCheck = extraFor(v, ad::Purpose::CheckLink);
    CHECK(eCheck != 0);
    CHECK(ad::applyFrame(v, s, answer(R"({"@type":"chatInviteLinkInfo","chat_id":0,"title":"Trails",
      "type":{"@type":"inviteLinkChatTypeSupergroup"},"member_count":12,"creates_join_request":true})", eCheck)));
    CHECK(v.previewLoaded && v.preview.title == "Trails" && v.preview.createsJoinRequest);
    // Already a member: the box closes and the chat opens.
    ad::openJoin(v, "t.me/+AbCdEf123456", s, api, false);
    eCheck = extraFor(v, ad::Purpose::CheckLink);
    v.openChatId = 0;
    CHECK(ad::applyFrame(v, s, answer(R"({"@type":"chatInviteLinkInfo","chat_id":-100777,"title":"Weekend Club"})", eCheck)));
    CHECK(!v.joinOpen && v.openChatId == -100777);
    ad::openJoin(v, "t.me/+AbCdEf123456", s, api, false);
    eCheck = extraFor(v, ad::Purpose::CheckLink);
    CHECK(ad::applyFrame(v, s, answer(R"({"@type":"error","message":"INVITE_HASH_EXPIRED"})", eCheck)));
    CHECK(v.joinError == "This invite link has expired.");
    ad::InFlight jf;
    jf.purpose = ad::Purpose::Join;
    v.inflight[6000] = jf;
    v.joinOpen = true;
    v.openChatId = 0;
    CHECK(ad::applyFrame(v, s, answer(R"({"@type":"chatJoinResultSuccess","chat_id":-100999})", 6000)));
    CHECK(!v.joinOpen && v.openChatId == -100999);
    v.inflight[6001] = jf;
    v.joinOpen = true;
    CHECK(ad::applyFrame(v, s, answer(R"({"@type":"chatJoinResultRequestSent"})", 6001)));
    CHECK(!v.joinOpen && v.toast.find("Request sent") == 0);
    v.inflight[6002] = jf;
    v.joinOpen = true;
    CHECK(ad::applyFrame(v, s, answer(R"({"@type":"chatJoinResultDeclined"})", 6002)));
    CHECK(v.joinOpen && v.joinError.find("declined") != std::string::npos);

    // Ops report failures with what they were doing.
    ad::InFlight of;
    of.purpose = ad::Purpose::Op;
    of.label = "dismiss the admin";
    v.inflight[7000] = of;
    CHECK(ad::applyFrame(v, s, answer(R"({"@type":"error","message":"RIGHT_FORBIDDEN"})", 7000)));
    CHECK(v.toast == "Couldn't dismiss the admin: RIGHT_FORBIDDEN");
    // Revoke merges the new primary.
    ad::InFlight rf;
    rf.purpose = ad::Purpose::Revoked;
    rf.chatId = c.id;
    v.inflight[7001] = rf;
    CHECK(ad::applyFrame(v, s, answer(R"({"@type":"chatInviteLinks","invite_links":[
      {"invite_link":"https://t.me/+p","is_primary":true,"is_revoked":true},
      {"invite_link":"https://t.me/+p2","is_primary":true,"date":5}]})", 7001)));
    CHECK(v.data[c.id].links[0].link == "https://t.me/+p2" && v.toast == "Link revoked");

    // Mock: pending seeded from the mock world.
    ad::View mv;
    telim::data::Chat wc;
    wc.id = -12;
    wc.title = "Weekend Club";
    wc.kind = "Group";
    wc.memberStatus = 3;
    s.addChat(wc);
    ad::seedMockPending(mv, s, -12);
    CHECK(ad::pendingCount(mv, -12) == 3);
    ad::openManage(mv, wc, s, api, true);
    CHECK(mv.inflight.empty() && mv.edit.loaded && !mv.data[-12].links.empty());
    ad::openCreate(mv, ad::ChatKind::Channel);
    CHECK(mv.createOpen && mv.createStep == 1);
    ad::openCreate(mv, ad::ChatKind::BasicGroup);
    CHECK(mv.createStep == 0);
    for (int i = 0; i <= (int)ad::Screen::Log; i++)
        CHECK(std::strlen(ad::screenTitle((ad::Screen)i, false)) > 0);
}

}  // namespace

int main() {
    testCreate();
    testUsernames();
    testPermissions();
    testRights();
    testMembers();
    testSettings();
    testLinks();
    testJoinByLink();
    testJoinRequests();
    testLog();
    testConfirms();
    testMock();
    testViewRouting();
    std::printf("groups_admin: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
