// Telim — groups and channels administration, logic half (batch 6).
// See admin.h.
#include "admin.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <ctime>

namespace telim::admin {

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

std::string peerName(const data::Session &session, int64_t id) {
    if (const data::Peer *p = session.peer(id); p && !p->name.empty()) return p->name;
    return "User " + std::to_string(id);
}

// member_id:MessageSender -> user id (chats return negative ids).
int64_t senderId(const Json *s) {
    if (!s) return 0;
    if (s->tdType() == "messageSenderUser") return gInt(*s, "user_id");
    if (s->tdType() == "messageSenderChat") return gInt(*s, "chat_id");
    return 0;
}

Json userSender(int64_t userId) {
    Json s = obj("messageSenderUser");
    s.set("user_id", Json::makeInt(userId));
    return s;
}

std::string dateLabel(int64_t t) {
    static const char *kMon[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                 "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    time_t tt = (time_t)t;
    struct tm l {};
    localtime_r(&tt, &l);
    char b[48];
    std::snprintf(b, sizeof b, "%d %s %d, %02d:%02d", l.tm_mday, kMon[l.tm_mon],
                  l.tm_year + 1900, l.tm_hour, l.tm_min);
    return b;
}

std::string plural(int n, const char *one, const char *many) {
    return std::to_string(n) + " " + (n == 1 ? one : many);
}

std::string quote(const std::string &s) { return "\xE2\x80\x9C" + s + "\xE2\x80\x9D"; }

// Text of a message inside a log event (old/new message).
std::string messageText(const Json *m) {
    if (!m) return {};
    const Json *c = m->find("content");
    if (!c) return {};
    const std::string t = c->tdType();
    if (t == "messageText") {
        if (const Json *tx = c->find("text")) return gStr(*tx, "text");
    }
    if (const Json *cap = c->find("caption")) {
        std::string s = gStr(*cap, "text");
        if (!s.empty()) return s;
    }
    if (t == "messagePhoto") return "Photo";
    if (t == "messageVideo") return "Video";
    if (t == "messageDocument") return "File";
    if (t == "messagePoll") return "Poll";
    if (t == "messageSticker") return "Sticker";
    if (t == "messageVoiceNote") return "Voice message";
    return "Message";
}

// Status type -> short readable word.
std::string statusWord(const Json *st) {
    if (!st) return "member";
    const std::string t = st->tdType();
    if (t == "chatMemberStatusCreator") return "owner";
    if (t == "chatMemberStatusAdministrator") return "admin";
    if (t == "chatMemberStatusRestricted") return "restricted";
    if (t == "chatMemberStatusBanned") return "banned";
    if (t == "chatMemberStatusLeft") return "not a member";
    return "member";
}

}  // namespace

// ------------------------------------------------------- permissions
bool Permissions::operator==(const Permissions &o) const {
    return sendBasic == o.sendBasic && sendAudios == o.sendAudios &&
           sendDocuments == o.sendDocuments && sendPhotos == o.sendPhotos &&
           sendVideos == o.sendVideos && sendVideoNotes == o.sendVideoNotes &&
           sendVoiceNotes == o.sendVoiceNotes && sendPolls == o.sendPolls &&
           sendOther == o.sendOther && addLinkPreviews == o.addLinkPreviews &&
           reactToMessages == o.reactToMessages && editTag == o.editTag &&
           changeInfo == o.changeInfo && inviteUsers == o.inviteUsers &&
           pinMessages == o.pinMessages && createTopics == o.createTopics;
}

namespace {
struct PermField {
    const char *key;
    bool Permissions::*field;
};
const PermField kPermFields[] = {
    {"can_send_basic_messages", &Permissions::sendBasic},
    {"can_send_audios", &Permissions::sendAudios},
    {"can_send_documents", &Permissions::sendDocuments},
    {"can_send_photos", &Permissions::sendPhotos},
    {"can_send_videos", &Permissions::sendVideos},
    {"can_send_video_notes", &Permissions::sendVideoNotes},
    {"can_send_voice_notes", &Permissions::sendVoiceNotes},
    {"can_send_polls", &Permissions::sendPolls},
    {"can_send_other_messages", &Permissions::sendOther},
    {"can_add_link_previews", &Permissions::addLinkPreviews},
    {"can_react_to_messages", &Permissions::reactToMessages},
    {"can_edit_tag", &Permissions::editTag},
    {"can_change_info", &Permissions::changeInfo},
    {"can_invite_users", &Permissions::inviteUsers},
    {"can_pin_messages", &Permissions::pinMessages},
    {"can_create_topics", &Permissions::createTopics},
};

struct RightField {
    const char *key;
    bool AdminRights::*field;
};
const RightField kRightFields[] = {
    {"can_manage_chat", &AdminRights::manageChat},
    {"can_change_info", &AdminRights::changeInfo},
    {"can_post_messages", &AdminRights::postMessages},
    {"can_edit_messages", &AdminRights::editMessages},
    {"can_delete_messages", &AdminRights::deleteMessages},
    {"can_invite_users", &AdminRights::inviteUsers},
    {"can_restrict_members", &AdminRights::restrictMembers},
    {"can_pin_messages", &AdminRights::pinMessages},
    {"can_manage_topics", &AdminRights::manageTopics},
    {"can_promote_members", &AdminRights::promoteMembers},
    {"can_manage_video_chats", &AdminRights::manageVideoChats},
    {"can_post_stories", &AdminRights::postStories},
    {"can_edit_stories", &AdminRights::editStories},
    {"can_delete_stories", &AdminRights::deleteStories},
    {"can_manage_tags", &AdminRights::manageTags},
    {"is_anonymous", &AdminRights::isAnonymous},
};
}  // namespace

Permissions parsePermissions(const Json &j) {
    Permissions p;
    for (const auto &f : kPermFields) p.*(f.field) = gBool(j, f.key, false);
    return p;
}

Json permissionsJson(const Permissions &p) {
    Json j = obj("chatPermissions");
    for (const auto &f : kPermFields) j.set(f.key, Json::makeBool(p.*(f.field)));
    return j;
}

std::vector<PermissionRow> permissionRows(bool forum) {
    std::vector<PermissionRow> rows = {
        {"Send messages", &Permissions::sendBasic, false},
        {"Photos", &Permissions::sendPhotos, true},
        {"Videos", &Permissions::sendVideos, true},
        {"Stickers & GIFs", &Permissions::sendOther, true},
        {"Music", &Permissions::sendAudios, true},
        {"Files", &Permissions::sendDocuments, true},
        {"Voice messages", &Permissions::sendVoiceNotes, true},
        {"Video messages", &Permissions::sendVideoNotes, true},
        {"Embed links", &Permissions::addLinkPreviews, true},
        {"Polls", &Permissions::sendPolls, true},
        {"Add reactions", &Permissions::reactToMessages, false},
        {"Add members", &Permissions::inviteUsers, false},
        {"Pin messages", &Permissions::pinMessages, false},
        {"Change chat info", &Permissions::changeInfo, false},
        {"Edit own tag", &Permissions::editTag, false},
    };
    if (forum) rows.push_back({"Create topics", &Permissions::createTopics, false});
    return rows;
}

int enabledCount(const Permissions &p, bool forum) {
    int n = 0;
    for (const auto &r : permissionRows(forum)) n += p.*(r.field) ? 1 : 0;
    return n;
}

int totalCount(bool forum) { return (int)permissionRows(forum).size(); }

Permissions clampToDefaults(const Permissions &user, const Permissions &defaults) {
    Permissions out;
    for (const auto &f : kPermFields)
        out.*(f.field) = user.*(f.field) && defaults.*(f.field);
    return out;
}

// ---------------------------------------------------- admin rights
bool AdminRights::operator==(const AdminRights &o) const {
    for (const auto &f : kRightFields)
        if (this->*(f.field) != o.*(f.field)) return false;
    return true;
}

AdminRights parseRights(const Json &j) {
    AdminRights r;
    for (const auto &f : kRightFields) r.*(f.field) = gBool(j, f.key, false);
    return r;
}

Json rightsJson(const AdminRights &r) {
    Json j = obj("chatAdministratorRights");
    for (const auto &f : kRightFields) j.set(f.key, Json::makeBool(r.*(f.field)));
    // can_manage_direct_messages / can_send_welcome_messages: not
    // edited by Telim, always false.
    j.set("can_manage_direct_messages", Json::makeBool(false));
    j.set("can_send_welcome_messages", Json::makeBool(false));
    return j;
}

std::vector<RightRow> rightRows(bool channel, bool forum) {
    if (channel)
        return {
            {"Change channel info", &AdminRights::changeInfo},
            {"Post messages", &AdminRights::postMessages},
            {"Edit messages of others", &AdminRights::editMessages},
            {"Delete messages of others", &AdminRights::deleteMessages},
            {"Post stories", &AdminRights::postStories},
            {"Edit stories of others", &AdminRights::editStories},
            {"Delete stories of others", &AdminRights::deleteStories},
            {"Invite users via link", &AdminRights::inviteUsers},
            {"Manage live streams", &AdminRights::manageVideoChats},
            {"Add new admins", &AdminRights::promoteMembers},
        };
    std::vector<RightRow> rows = {
        {"Change group info", &AdminRights::changeInfo},
        {"Delete messages", &AdminRights::deleteMessages},
        {"Ban users", &AdminRights::restrictMembers},
        {"Invite users via link", &AdminRights::inviteUsers},
        {"Pin messages", &AdminRights::pinMessages},
        {"Edit member tags", &AdminRights::manageTags},
        {"Post stories", &AdminRights::postStories},
        {"Edit stories of others", &AdminRights::editStories},
        {"Delete stories of others", &AdminRights::deleteStories},
        {"Manage video chats", &AdminRights::manageVideoChats},
    };
    if (forum) rows.push_back({"Manage topics", &AdminRights::manageTopics});
    rows.push_back({"Remain anonymous", &AdminRights::isAnonymous});
    rows.push_back({"Add new admins", &AdminRights::promoteMembers});
    return rows;
}

AdminRights defaultRights(bool channel) {
    AdminRights r;
    r.manageChat = true;
    r.changeInfo = true;
    r.deleteMessages = true;
    r.inviteUsers = true;
    r.manageVideoChats = true;
    r.postStories = true;
    r.editStories = true;
    r.deleteStories = true;
    if (channel) {
        r.postMessages = true;
        r.editMessages = true;
    } else {
        r.restrictMembers = true;
        r.pinMessages = true;
        r.manageTags = true;
        r.manageTopics = true;
    }
    return r;
}

bool canGrant(const AdminRights &editor, bool editorIsOwner, bool AdminRights::*field) {
    if (editorIsOwner) return true;
    // Anonymity is the owner's call; anything else needs the editor to
    // hold the right and to be able to add admins at all.
    if (field == &AdminRights::isAnonymous) return false;
    return editor.promoteMembers && editor.*field;
}

std::string rightsSummary(const AdminRights &r, bool channel, bool owner) {
    if (owner) return channel ? "Owner" : "Owner";
    std::vector<std::string> parts;
    if (channel) {
        if (r.postMessages) parts.push_back("post");
        if (r.editMessages) parts.push_back("edit");
    }
    if (r.deleteMessages) parts.push_back("delete messages");
    if (!channel && r.restrictMembers) parts.push_back("ban users");
    if (r.inviteUsers) parts.push_back("invite");
    if (!channel && r.pinMessages) parts.push_back("pin");
    if (r.changeInfo) parts.push_back("change info");
    if (r.promoteMembers) parts.push_back("add admins");
    if (parts.empty()) return "No rights";
    std::string s = "Can ";
    for (size_t i = 0; i < parts.size() && i < 3; i++) {
        if (i) s += ", ";
        s += parts[i];
    }
    if (parts.size() > 3) s += " +" + std::to_string(parts.size() - 3);
    return s;
}

// --------------------------------------------------------- members
std::vector<AdminEntry> parseAdmins(const Json &chatMembers, const data::Session &session) {
    std::vector<AdminEntry> out;
    const Json *ms = chatMembers.find("members");
    if (!ms || !ms->isArray()) return out;
    for (const Json &m : ms->arr) {
        const Json *st = m.find("status");
        if (!st) continue;
        const std::string t = st->tdType();
        if (t != "chatMemberStatusCreator" && t != "chatMemberStatusAdministrator") continue;
        AdminEntry a;
        a.userId = senderId(m.find("member_id"));
        if (a.userId <= 0) continue;
        a.name = peerName(session, a.userId);
        a.customTitle = gStr(m, "tag");
        a.isOwner = t == "chatMemberStatusCreator";
        a.canBeEdited = !a.isOwner && gBool(*st, "can_be_edited");
        if (a.isOwner) {
            a.rights = defaultRights(false);
            a.rights.promoteMembers = true;
            a.rights.isAnonymous = gBool(*st, "is_anonymous");
        } else if (const Json *r = st->find("rights")) {
            a.rights = parseRights(*r);
        }
        out.push_back(a);
    }
    std::stable_sort(out.begin(), out.end(), [](const AdminEntry &x, const AdminEntry &y) {
        return x.isOwner && !y.isOwner;
    });
    return out;
}

std::vector<RestrictedEntry> parseRestricted(const Json &chatMembers,
                                             const data::Session &session) {
    std::vector<RestrictedEntry> out;
    const Json *ms = chatMembers.find("members");
    if (!ms || !ms->isArray()) return out;
    for (const Json &m : ms->arr) {
        const Json *st = m.find("status");
        if (!st) continue;
        const std::string t = st->tdType();
        RestrictedEntry e;
        if (t == "chatMemberStatusBanned") {
            e.banned = true;
            e.isMember = false;
            e.untilDate = gInt(*st, "banned_until_date");
        } else if (t == "chatMemberStatusRestricted") {
            e.isMember = gBool(*st, "is_member", true);
            e.untilDate = gInt(*st, "restricted_until_date");
            if (const Json *p = st->find("permissions")) e.permissions = parsePermissions(*p);
        } else {
            continue;
        }
        e.userId = senderId(m.find("member_id"));
        if (e.userId == 0) continue;
        e.name = peerName(session, e.userId);
        out.push_back(e);
    }
    return out;
}

std::string untilLabel(int64_t untilDate, int64_t now) {
    // Telegram: under 30 s or over 366 days from now counts as forever.
    if (untilDate <= 0 || untilDate - now < 30 || untilDate - now > 366LL * 86400)
        return "Forever";
    int64_t left = untilDate - now;
    if (left < 3600) return "For " + plural((int)((left + 59) / 60), "more minute", "more minutes");
    if (left < 86400 - 1800)
        return "For " + plural((int)((left + 3599) / 3600), "more hour", "more hours");
    if (left < 7 * 86400) return "For " + plural((int)((left + 43199) / 86400), "more day", "more days");
    return "Until " + dateLabel(untilDate);
}

const std::vector<int> &restrictDurations() {
    static const std::vector<int> v = {3600, 86400, 7 * 86400, 30 * 86400, 0};
    return v;
}

std::string durationLabel(int seconds) {
    if (seconds <= 0) return "Forever";
    if (seconds % 86400 == 0) {
        int d = seconds / 86400;
        if (d % 7 == 0 && d < 28) return plural(d / 7, "week", "weeks");
        return plural(d, "day", "days");
    }
    if (seconds % 3600 == 0) return plural(seconds / 3600, "hour", "hours");
    return plural(seconds / 60, "minute", "minutes");
}

// -------------------------------------------------------- settings
bool isChannel(const ChatSettings &s) { return s.kind == ChatKind::Channel; }

void applyChat(ChatSettings &s, const Json &chat) {
    s.chatId = gInt(chat, "id", s.chatId);
    s.title = gStr(chat, "title");
    s.hasPhoto = chat.find("photo") && !chat.find("photo")->isNull();
    s.protectedContent = gBool(chat, "has_protected_content");
    if (const Json *p = chat.find("permissions")) s.permissions = parsePermissions(*p);
    if (const Json *t = chat.find("type")) {
        const std::string tt = t->tdType();
        if (tt == "chatTypeBasicGroup") {
            s.kind = ChatKind::BasicGroup;
            s.basicGroupId = gInt(*t, "basic_group_id");
        } else if (tt == "chatTypeSupergroup") {
            s.supergroupId = gInt(*t, "supergroup_id");
            s.kind = gBool(*t, "is_channel") ? ChatKind::Channel : ChatKind::Supergroup;
        }
    }
    if (const Json *r = chat.find("available_reactions")) {
        const std::string rt = r->tdType();
        if (rt == "chatAvailableReactionsAll") {
            s.reactions = Reactions::All;
            s.reactionEmoji.clear();
        } else if (rt == "chatAvailableReactionsSome") {
            s.reactionEmoji.clear();
            if (const Json *list = r->find("reactions"); list && list->isArray())
                for (const Json &x : list->arr)
                    if (x.tdType() == "reactionTypeEmoji") s.reactionEmoji.push_back(gStr(x, "emoji"));
            s.reactions = s.reactionEmoji.empty() ? Reactions::None : Reactions::Some;
        }
    }
}

void applySupergroup(ChatSettings &s, const Json &sg) {
    s.supergroupId = gInt(sg, "id", s.supergroupId);
    if (gBool(sg, "is_channel")) s.kind = ChatKind::Channel;
    s.forum = gBool(sg, "is_forum");
    s.signMessages = gBool(sg, "sign_messages");
    s.showAuthorProfiles = gBool(sg, "show_message_sender");
    s.memberCount = (int)gInt(sg, "member_count", s.memberCount);
    s.username.clear();
    if (const Json *u = sg.find("usernames")) {
        if (const Json *a = u->find("active_usernames"); a && a->isArray() && !a->arr.empty())
            s.username = a->arr.front().asString();
        else
            s.username = gStr(*u, "editable_username");
    }
    if (const Json *st = sg.find("status")) {
        const std::string t = st->tdType();
        s.isOwner = t == "chatMemberStatusCreator";
        if (s.isOwner) {
            s.myRights = defaultRights(isChannel(s));
            s.myRights.promoteMembers = true;
            s.myRights.restrictMembers = true;
            s.myRights.pinMessages = true;
            s.myRights.postMessages = s.myRights.editMessages = isChannel(s);
            s.myRights.manageTags = true;
        } else if (t == "chatMemberStatusAdministrator") {
            if (const Json *r = st->find("rights")) s.myRights = parseRights(*r);
        }
    }
}

void applyFullInfo(ChatSettings &s, const Json &fi) {
    s.description = gStr(fi, "description");
    if (fi.tdType() == "supergroupFullInfo") {
        s.slowModeDelay = (int)gInt(fi, "slow_mode_delay");
        s.linkedChatId = gInt(fi, "linked_chat_id");
        s.allHistoryAvailable = gBool(fi, "is_all_history_available", true);
        s.memberCount = (int)gInt(fi, "member_count", s.memberCount);
        s.adminCount = (int)gInt(fi, "administrator_count");
        s.bannedCount = (int)gInt(fi, "banned_count");
        s.restrictedCount = (int)gInt(fi, "restricted_count");
    } else {
        if (const Json *m = fi.find("members"); m && m->isArray()) {
            s.memberCount = (int)m->arr.size();
            int admins = 0;
            for (const Json &x : m->arr)
                if (const Json *st = x.find("status")) {
                    std::string t = st->tdType();
                    if (t == "chatMemberStatusCreator" || t == "chatMemberStatusAdministrator") admins++;
                }
            s.adminCount = admins;
        }
    }
    if (const Json *l = fi.find("invite_link"); l && l->isObject())
        s.primaryLink = gStr(*l, "invite_link");
    s.loaded = true;
}

Json forumRequest(int64_t supergroupId, bool isForum) {
    // Batch 7: the topics switch in Edit group. The classic topic list
    // (no tabs, no sidebar), as forum::toggleForumRequest.
    Json r = obj("toggleSupergroupIsForum");
    r.set("supergroup_id", Json::makeInt(supergroupId));
    r.set("is_forum", Json::makeBool(isForum));
    r.set("has_forum_tabs", Json::makeBool(false));
    r.set("has_forum_sidebar", Json::makeBool(false));
    return r;
}

std::vector<Json> diffRequests(const ChatSettings &a, const ChatSettings &b) {
    std::vector<Json> out;
    const int64_t id = b.chatId;
    const bool basic = b.kind == ChatKind::BasicGroup;
    if (a.title != b.title) out.push_back(setTitleRequest(id, b.title));
    if (a.description != b.description) out.push_back(setDescriptionRequest(id, b.description));
    if (!b.photoPath.empty() && b.photoPath != a.photoPath)
        out.push_back(setPhotoRequest(id, b.photoPath));
    if (!basic && a.username != b.username)
        out.push_back(setUsernameRequest(b.supergroupId, b.username));
    if (!isChannel(b) && a.permissions != b.permissions)
        out.push_back(setPermissionsRequest(id, b.permissions));
    if (!basic && !isChannel(b) && a.slowModeDelay != b.slowModeDelay)
        out.push_back(setSlowModeRequest(id, b.slowModeDelay));
    if (a.reactions != b.reactions || a.reactionEmoji != b.reactionEmoji)
        out.push_back(setReactionsRequest(id, b.reactions, b.reactionEmoji));
    if (!basic && a.linkedChatId != b.linkedChatId) {
        // A channel links its discussion group; a group links back by
        // being set as the discussion of its channel, so unlinking from
        // a group sends the channel id (linkedChatId of `a`) with 0.
        if (isChannel(b))
            out.push_back(setDiscussionGroupRequest(id, b.linkedChatId));
        else
            out.push_back(setDiscussionGroupRequest(b.linkedChatId ? b.linkedChatId : a.linkedChatId,
                                                    b.linkedChatId ? id : 0));
    }
    if (isChannel(b) && (a.signMessages != b.signMessages ||
                         a.showAuthorProfiles != b.showAuthorProfiles))
        out.push_back(signMessagesRequest(b.supergroupId, b.signMessages,
                                          b.signMessages && b.showAuthorProfiles));
    if (a.protectedContent != b.protectedContent)
        out.push_back(protectedContentRequest(id, b.protectedContent));
    if (!basic && !isChannel(b) && a.allHistoryAvailable != b.allHistoryAvailable)
        out.push_back(allHistoryRequest(b.supergroupId, b.allHistoryAvailable));
    if (!basic && !isChannel(b) && a.forum != b.forum)
        out.push_back(forumRequest(b.supergroupId, b.forum));
    return out;
}

const std::vector<int> &slowModeSteps() {
    static const std::vector<int> v = {0, 10, 30, 60, 300, 900, 3600};
    return v;
}

std::string slowModeLabel(int s) {
    if (s <= 0) return "Off";
    if (s < 60) return std::to_string(s) + "s";
    if (s < 3600) return std::to_string(s / 60) + "m";
    return std::to_string(s / 3600) + "h";
}

const std::vector<std::string> &defaultReactions() {
    static const std::vector<std::string> v = {
        "\xF0\x9F\x91\x8D", "\xF0\x9F\x91\x8E", "\xE2\x9D\xA4\xEF\xB8\x8F",
        "\xF0\x9F\x94\xA5", "\xF0\x9F\xA5\xB0", "\xF0\x9F\x91\x8F",
        "\xF0\x9F\x98\x81", "\xF0\x9F\xA4\x94", "\xF0\x9F\x98\xA2",
        "\xF0\x9F\x8E\x89", "\xF0\x9F\xA4\xA9", "\xF0\x9F\x99\x8F",
    };
    return v;
}

std::string reactionsLabel(const ChatSettings &s) {
    switch (s.reactions) {
        case Reactions::All: return "All reactions";
        case Reactions::None: return "No reactions";
        case Reactions::Some: return plural((int)s.reactionEmoji.size(), "reaction", "reactions");
    }
    return {};
}

std::string usernameError(const std::string &u) {
    if (u.empty()) return "Enter a public link.";
    for (char c : u)
        if (!(std::isalnum((unsigned char)c) || c == '_') || (unsigned char)c >= 0x80)
            return "Only a–z, 0–9 and underscores are allowed.";
    if (!std::isalpha((unsigned char)u[0])) return "The link must start with a letter.";
    if ((int)u.size() < kUsernameMin) return "The link must have at least 5 characters.";
    if ((int)u.size() > kUsernameMax) return "The link can't be longer than 32 characters.";
    if (u.find("__") != std::string::npos) return "The link can't have two underscores in a row.";
    if (u.back() == '_') return "The link can't end with an underscore.";
    return {};
}

std::string usernameCheckMessage(const std::string &t) {
    if (t == "checkChatUsernameResultOk") return {};
    if (t == "checkChatUsernameResultUsernameInvalid") return "This link is invalid.";
    if (t == "checkChatUsernameResultUsernameOccupied") return "This link is already taken.";
    if (t == "checkChatUsernameResultUsernamePurchasable") return "This link is for sale on Fragment.";
    if (t == "checkChatUsernameResultPublicChatsTooMany")
        return "You have too many public links. Make one of them private first.";
    if (t == "checkChatUsernameResultPublicGroupsUnavailable")
        return "Public groups aren't available for this account.";
    return "Couldn't check this link.";
}

// --------------------------------------------------------- creation
std::string createError(const CreateDraft &d) {
    std::string title = d.title;
    while (!title.empty() && std::isspace((unsigned char)title.back())) title.pop_back();
    while (!title.empty() && std::isspace((unsigned char)title.front())) title.erase(0, 1);
    const char *what = d.kind == ChatKind::Channel ? "channel" : "group";
    if (title.empty()) return std::string("Enter a ") + what + " name.";
    if ((int)d.title.size() > kTitleMax) return "The name is too long.";
    if ((int)d.description.size() > kDescriptionMax) return "The description is too long.";
    if (d.kind == ChatKind::BasicGroup) {
        if (d.members.empty()) return "Add at least one member.";
        if ((int)d.members.size() > kBasicGroupMembersMax - 1) return "Too many members for a new group.";
    }
    if (d.isPublic) {
        if (d.kind == ChatKind::BasicGroup)
            return "A public link needs a supergroup.";
        std::string e = usernameError(d.username);
        if (!e.empty()) return e;
    }
    return {};
}

Json createRequest(const CreateDraft &d) {
    if (d.kind == ChatKind::BasicGroup) {
        Json r = obj("createNewBasicGroupChat");
        Json ids = Json::makeArr();
        for (int64_t u : d.members) ids.push(Json::makeInt(u));
        r.set("user_ids", std::move(ids));
        r.set("title", Json::makeStr(d.title));
        r.set("message_auto_delete_time", Json::makeInt(0));
        return r;
    }
    Json r = obj("createNewSupergroupChat");
    r.set("title", Json::makeStr(d.title));
    r.set("is_forum", Json::makeBool(false));
    r.set("is_channel", Json::makeBool(d.kind == ChatKind::Channel));
    r.set("description", Json::makeStr(d.description));
    r.set("location", Json());
    r.set("message_auto_delete_time", Json::makeInt(0));
    r.set("for_import", Json::makeBool(false));
    return r;
}

std::vector<Json> afterCreateRequests(const CreateDraft &d, int64_t chatId, int64_t supergroupId) {
    std::vector<Json> out;
    if (!d.photoPath.empty()) out.push_back(setPhotoRequest(chatId, d.photoPath));
    if (d.kind != ChatKind::BasicGroup && !d.members.empty()) {
        Json r = obj("addChatMembers");
        r.set("chat_id", Json::makeInt(chatId));
        Json ids = Json::makeArr();
        for (int64_t u : d.members) ids.push(Json::makeInt(u));
        r.set("user_ids", std::move(ids));
        out.push_back(r);
    }
    if (d.kind != ChatKind::BasicGroup && d.isPublic && !d.username.empty() && supergroupId)
        out.push_back(setUsernameRequest(supergroupId, d.username));
    return out;
}

int64_t createdChatId(const Json &a) {
    if (a.tdType() == "createdBasicGroupChat") return gInt(a, "chat_id");
    if (a.tdType() == "chat") return gInt(a, "id");
    return 0;
}

int64_t createdSupergroupId(const Json &a) {
    if (a.tdType() != "chat") return 0;
    const Json *t = a.find("type");
    return t && t->tdType() == "chatTypeSupergroup" ? gInt(*t, "supergroup_id") : 0;
}

// ------------------------------------------------------ invite links
InviteLink parseLink(const Json &j) {
    InviteLink l;
    l.link = gStr(j, "invite_link");
    l.name = gStr(j, "name");
    l.creatorUserId = gInt(j, "creator_user_id");
    l.date = gInt(j, "date");
    l.expirationDate = gInt(j, "expiration_date");
    l.memberLimit = (int)gInt(j, "member_limit");
    l.memberCount = (int)gInt(j, "member_count");
    l.pendingRequests = (int)gInt(j, "pending_join_request_count");
    l.createsJoinRequest = gBool(j, "creates_join_request");
    l.isPrimary = gBool(j, "is_primary");
    l.isRevoked = gBool(j, "is_revoked");
    return l;
}

std::vector<InviteLink> parseLinks(const Json &j) {
    std::vector<InviteLink> out;
    if (const Json *a = j.find("invite_links"); a && a->isArray())
        for (const Json &x : a->arr) out.push_back(parseLink(x));
    return out;
}

bool isExpired(const InviteLink &l, int64_t now) {
    return l.expirationDate > 0 && l.expirationDate <= now;
}

bool isExhausted(const InviteLink &l) {
    return l.memberLimit > 0 && l.memberCount >= l.memberLimit;
}

std::string linkTitle(const InviteLink &l) {
    if (!l.name.empty()) return l.name;
    std::string s = l.link;
    for (const char *p : {"https://", "http://"})
        if (s.rfind(p, 0) == 0) s = s.substr(std::string(p).size());
    return s;
}

std::string linkSubtitle(const InviteLink &l, int64_t now) {
    if (l.isRevoked) return "Revoked";
    std::string s;
    if (l.memberCount > 0) s = plural(l.memberCount, "joined", "joined");
    if (l.memberLimit > 0) {
        int left = std::max(0, l.memberLimit - l.memberCount);
        if (!s.empty()) s += " \xC2\xB7 ";
        s += left == 0 ? std::string("Limit reached") : plural(left, "can join", "can join");
    }
    if (l.pendingRequests > 0) {
        if (!s.empty()) s += " \xC2\xB7 ";
        s += plural(l.pendingRequests, "request", "requests");
    }
    if (isExpired(l, now)) return s.empty() ? "Expired" : s + " \xC2\xB7 Expired";
    if (l.expirationDate > 0) {
        int64_t left = l.expirationDate - now;
        std::string e;
        if (left < 3600) e = "expires in " + plural((int)std::max<int64_t>(1, left / 60), "minute", "minutes");
        else if (left < 86400) e = "expires in " + plural((int)(left / 3600), "hour", "hours");
        else e = "expires in " + plural((int)(left / 86400), "day", "days");
        if (!s.empty()) s += " \xC2\xB7 ";
        s += e;
    }
    if (s.empty()) return l.createsJoinRequest ? "Admins approve new members" : "No one joined yet";
    return s;
}

const std::vector<int> &expiryPresets() {
    static const std::vector<int> v = {3600, 86400, 7 * 86400, 0};
    return v;
}

const std::vector<int> &usageLimitPresets() {
    static const std::vector<int> v = {10, 50, 100, 0};
    return v;
}

std::vector<LinkMember> parseLinkMembers(const Json &j, const data::Session &session) {
    std::vector<LinkMember> out;
    if (const Json *a = j.find("members"); a && a->isArray())
        for (const Json &x : a->arr) {
            LinkMember m;
            m.userId = gInt(x, "user_id");
            m.name = peerName(session, m.userId);
            m.joinedDate = gInt(x, "joined_chat_date");
            m.approverUserId = gInt(x, "approver_user_id");
            out.push_back(m);
        }
    return out;
}

std::string linkDraftError(const std::string &name, int memberLimit, bool createsJoinRequest) {
    if ((int)name.size() > kLinkNameMax) return "The link name can't be longer than 32 characters.";
    if (memberLimit < 0 || memberLimit > kLinkMemberLimitMax) return "The usage limit must be 1–99999.";
    if (createsJoinRequest && memberLimit > 0)
        return "Links that need admin approval can't have a usage limit.";
    return {};
}

void sortLinks(std::vector<InviteLink> &links) {
    std::stable_sort(links.begin(), links.end(), [](const InviteLink &a, const InviteLink &b) {
        auto rank = [](const InviteLink &l) { return l.isPrimary && !l.isRevoked ? 0 : l.isRevoked ? 2 : 1; };
        if (rank(a) != rank(b)) return rank(a) < rank(b);
        return a.date > b.date;
    });
}

void applyRevoke(std::vector<InviteLink> &links, const Json &j) {
    for (const InviteLink &n : parseLinks(j)) {
        bool found = false;
        for (InviteLink &l : links)
            if (l.link == n.link) {
                l = n;
                found = true;
            }
        if (!found) links.push_back(n);
    }
    sortLinks(links);
}

LinkPreview parseLinkPreview(const Json &info) {
    LinkPreview p;
    p.chatId = gInt(info, "chat_id");
    p.title = gStr(info, "title");
    p.description = gStr(info, "description");
    p.memberCount = (int)gInt(info, "member_count");
    p.isPublic = gBool(info, "is_public");
    p.createsJoinRequest = gBool(info, "creates_join_request");
    if (const Json *t = info.find("type")) {
        const std::string tt = t->tdType();
        if (tt == "inviteLinkChatTypeChannel") p.type = "Channel";
        else if (tt == "inviteLinkChatTypeSupergroup") p.type = "Group";
        else p.type = "Group";
    }
    if (const Json *ids = info.find("member_user_ids"); ids && ids->isArray())
        for (const Json &x : ids->arr) p.memberIds.push_back(x.asInt());
    return p;
}

std::string normalizeInviteLink(const std::string &raw) {
    std::string s = raw;
    while (!s.empty() && std::isspace((unsigned char)s.back())) s.pop_back();
    while (!s.empty() && std::isspace((unsigned char)s.front())) s.erase(0, 1);
    std::string hash;
    auto after = [&](const std::string &prefix) -> bool {
        size_t p = s.find(prefix);
        if (p == std::string::npos) return false;
        hash = s.substr(p + prefix.size());
        return true;
    };
    if (!(after("t.me/+") || after("telegram.me/+") || after("t.me/joinchat/") ||
          after("telegram.me/joinchat/") || after("tg://join?invite="))) {
        if (!s.empty() && s[0] == '+') hash = s.substr(1);
        else return {};
    }
    size_t cut = hash.find_first_of("/?#& ");
    if (cut != std::string::npos) hash = hash.substr(0, cut);
    if (hash.size() < 8) return {};
    for (char c : hash)
        if (!(std::isalnum((unsigned char)c) || c == '_' || c == '-')) return {};
    return "https://t.me/+" + hash;
}

std::string joinButtonLabel(const LinkPreview &p) {
    if (p.createsJoinRequest) return "Request to join";
    return p.type == "Channel" ? "Join channel" : "Join group";
}

// ------------------------------------------------------ join requests
std::vector<data::JoinRequest> parseJoinRequests(const Json &j, const data::Session &session) {
    std::vector<data::JoinRequest> out;
    if (const Json *a = j.find("requests"); a && a->isArray())
        for (const Json &x : a->arr) {
            data::JoinRequest r;
            r.userId = gInt(x, "user_id");
            r.date = gInt(x, "date");
            r.bio = gStr(x, "bio");
            r.name = peerName(session, r.userId);
            out.push_back(r);
        }
    return out;
}

Pending parsePending(const Json &info) {
    Pending p;
    if (info.isNull()) return p;
    p.count = (int)gInt(info, "total_count");
    if (const Json *ids = info.find("user_ids"); ids && ids->isArray())
        for (const Json &x : ids->arr) p.userIds.push_back(x.asInt());
    return p;
}

std::string pendingBarText(const Pending &p, const data::Session &session) {
    if (p.count <= 0) return {};
    if (p.count == 1 && !p.userIds.empty())
        return peerName(session, p.userIds[0]) + " wants to join";
    return plural(p.count, "request to join", "requests to join");
}

// ---------------------------------------------------------- admin log
const char *eventKindLabel(EventKind k) {
    switch (k) {
        case EventKind::Edits: return "Edited messages";
        case EventKind::Deletions: return "Deleted messages";
        case EventKind::Pins: return "Pinned messages";
        case EventKind::Joins: return "New members";
        case EventKind::Leaves: return "Members left";
        case EventKind::Invites: return "Invites";
        case EventKind::Promotions: return "Admin rights";
        case EventKind::Restrictions: return "Restrictions";
        case EventKind::Info: return "Chat info";
        case EventKind::Settings: return "Settings";
        case EventKind::Links: return "Invite links";
        case EventKind::VideoChats: return "Video chats";
        case EventKind::Other: return "Other";
    }
    return "Other";
}

Event parseEvent(const Json &e, const data::Session &session) {
    Event ev;
    ev.id = gInt(e, "id");
    ev.date = gInt(e, "date");
    ev.actorId = senderId(e.find("member_id"));
    ev.actorName = ev.actorId ? peerName(session, ev.actorId) : std::string("Someone");
    const Json *a = e.find("action");
    if (!a) return ev;
    ev.type = a->tdType();
    const std::string &t = ev.type;
    const std::string who = ev.actorName;
    auto set = [&](EventKind k, std::string text, std::string detail = {}) {
        ev.kind = k;
        ev.text = std::move(text);
        ev.detail = std::move(detail);
    };
    auto linkName = [&](const char *k) {
        const Json *l = a->find(k);
        return l ? linkTitle(parseLink(*l)) : std::string("a link");
    };
    if (t == "chatEventMessageEdited") {
        set(EventKind::Edits, who + " edited a message", messageText(a->find("new_message")));
    } else if (t == "chatEventMessageDeleted") {
        set(EventKind::Deletions, who + " deleted a message", messageText(a->find("message")));
    } else if (t == "chatEventMessagePinned") {
        set(EventKind::Pins, who + " pinned a message", messageText(a->find("message")));
    } else if (t == "chatEventMessageUnpinned") {
        set(EventKind::Pins, who + " unpinned a message", messageText(a->find("message")));
    } else if (t == "chatEventPollStopped") {
        set(EventKind::Edits, who + " stopped a poll", messageText(a->find("message")));
    } else if (t == "chatEventMemberJoined") {
        set(EventKind::Joins, who + " joined the chat");
    } else if (t == "chatEventMemberJoinedByInviteLink") {
        set(EventKind::Joins, who + " joined via " + linkName("invite_link"));
    } else if (t == "chatEventMemberJoinedByRequest") {
        set(EventKind::Joins, who + " was accepted by " +
                                  peerName(session, gInt(*a, "approver_user_id")));
    } else if (t == "chatEventMemberLeft") {
        set(EventKind::Leaves, who + " left the chat");
    } else if (t == "chatEventMemberInvited") {
        set(EventKind::Invites, who + " added " + peerName(session, gInt(*a, "user_id")));
    } else if (t == "chatEventMemberPromoted") {
        const std::string target = peerName(session, gInt(*a, "user_id"));
        const std::string oldS = statusWord(a->find("old_status"));
        const std::string newS = statusWord(a->find("new_status"));
        if (newS == "admin" && oldS != "admin")
            set(EventKind::Promotions, who + " made " + target + " an admin");
        else if (oldS == "admin" && newS != "admin")
            set(EventKind::Promotions, who + " dismissed " + target + " as admin");
        else
            set(EventKind::Promotions, who + " changed " + target + "\xE2\x80\x99s admin rights");
    } else if (t == "chatEventMemberRestricted") {
        const std::string target = peerName(session, senderId(a->find("member_id")));
        const std::string newS = statusWord(a->find("new_status"));
        const std::string oldS = statusWord(a->find("old_status"));
        if (newS == "banned") set(EventKind::Restrictions, who + " removed " + target);
        else if (oldS == "banned") set(EventKind::Restrictions, who + " unbanned " + target);
        else if (newS == "restricted") set(EventKind::Restrictions, who + " restricted " + target);
        else set(EventKind::Restrictions, who + " lifted restrictions for " + target);
    } else if (t == "chatEventMemberTagChanged") {
        set(EventKind::Promotions, who + " changed the title of " +
                                       peerName(session, gInt(*a, "user_id")),
            gStr(*a, "new_tag"));
    } else if (t == "chatEventTitleChanged") {
        set(EventKind::Info, who + " changed the title to " + quote(gStr(*a, "new_title")),
            "Was " + quote(gStr(*a, "old_title")));
    } else if (t == "chatEventDescriptionChanged") {
        set(EventKind::Info, who + " changed the description", gStr(*a, "new_description"));
    } else if (t == "chatEventPhotoChanged") {
        const Json *np = a->find("new_photo");
        set(EventKind::Info, who + ((np && !np->isNull()) ? " changed the photo" : " removed the photo"));
    } else if (t == "chatEventUsernameChanged") {
        std::string nu = gStr(*a, "new_username");
        set(EventKind::Info, nu.empty() ? who + " made the chat private"
                                        : who + " changed the link to t.me/" + nu);
    } else if (t == "chatEventLinkedChatChanged") {
        set(EventKind::Info, gInt(*a, "new_linked_chat_id")
                                 ? who + " linked a discussion chat"
                                 : who + " unlinked the discussion chat");
    } else if (t == "chatEventPermissionsChanged") {
        set(EventKind::Settings, who + " changed default permissions");
    } else if (t == "chatEventSlowModeDelayChanged") {
        set(EventKind::Settings, who + " set slow mode to " +
                                     slowModeLabel((int)gInt(*a, "new_slow_mode_delay")));
    } else if (t == "chatEventAvailableReactionsChanged") {
        set(EventKind::Settings, who + " changed the allowed reactions");
    } else if (t == "chatEventHasProtectedContentToggled") {
        set(EventKind::Settings, who + (gBool(*a, "has_protected_content")
                                            ? " restricted saving content"
                                            : " allowed saving content"));
    } else if (t == "chatEventIsAllHistoryAvailableToggled") {
        set(EventKind::Settings, who + (gBool(*a, "is_all_history_available")
                                            ? " made history visible to new members"
                                            : " hid history from new members"));
    } else if (t == "chatEventSignMessagesToggled") {
        set(EventKind::Settings, who + (gBool(*a, "sign_messages") ? " enabled signatures"
                                                                    : " disabled signatures"));
    } else if (t == "chatEventInvitesToggled") {
        set(EventKind::Settings, who + (gBool(*a, "can_invite_users")
                                            ? " let members add members"
                                            : " stopped members adding members"));
    } else if (t == "chatEventInviteLinkEdited") {
        set(EventKind::Links, who + " edited " + linkName("new_invite_link"));
    } else if (t == "chatEventInviteLinkRevoked") {
        set(EventKind::Links, who + " revoked " + linkName("invite_link"));
    } else if (t == "chatEventInviteLinkDeleted") {
        set(EventKind::Links, who + " deleted " + linkName("invite_link"));
    } else if (t == "chatEventVideoChatCreated") {
        set(EventKind::VideoChats, who + " started a video chat");
    } else if (t == "chatEventVideoChatEnded") {
        set(EventKind::VideoChats, who + " ended the video chat");
    } else {
        // Anything else (forum topics, colours, stickers…) keeps a
        // readable fallback built from the type name.
        std::string name = t.rfind("chatEvent", 0) == 0 ? t.substr(9) : t;
        std::string words;
        for (char c : name) {
            if (std::isupper((unsigned char)c) && !words.empty()) words += ' ';
            words += (char)std::tolower((unsigned char)c);
        }
        set(EventKind::Other, who + ": " + words);
    }
    return ev;
}

std::vector<Event> parseEvents(const Json &j, const data::Session &session) {
    std::vector<Event> out;
    if (const Json *a = j.find("events"); a && a->isArray())
        for (const Json &x : a->arr) out.push_back(parseEvent(x, session));
    return out;
}

LogFilter::LogFilter() {
    for (bool &b : kinds) b = true;
}

bool LogFilter::all() const {
    for (bool b : kinds)
        if (!b) return false;
    return true;
}

Json logFiltersJson(const LogFilter &f) {
    if (f.all()) return Json();
    auto on = [&](EventKind k) { return Json::makeBool(f.kinds[(int)k]); };
    Json j = obj("chatEventLogFilters");
    j.set("message_edits", on(EventKind::Edits));
    j.set("message_deletions", on(EventKind::Deletions));
    j.set("message_pins", on(EventKind::Pins));
    j.set("member_joins", on(EventKind::Joins));
    j.set("member_leaves", on(EventKind::Leaves));
    j.set("member_invites", on(EventKind::Invites));
    j.set("member_promotions", on(EventKind::Promotions));
    j.set("member_restrictions", on(EventKind::Restrictions));
    j.set("member_tag_changes", on(EventKind::Promotions));
    j.set("info_changes", on(EventKind::Info));
    j.set("setting_changes", on(EventKind::Settings));
    j.set("invite_link_changes", on(EventKind::Links));
    j.set("video_chat_changes", on(EventKind::VideoChats));
    j.set("forum_changes", on(EventKind::Other));
    j.set("subscription_extensions", on(EventKind::Other));
    return j;
}

std::vector<Event> filterEvents(const std::vector<Event> &events, const LogFilter &f) {
    std::vector<Event> out;
    for (const Event &e : events) {
        if (!f.kinds[(int)e.kind]) continue;
        if (!f.admins.empty() &&
            std::find(f.admins.begin(), f.admins.end(), e.actorId) == f.admins.end())
            continue;
        out.push_back(e);
    }
    return out;
}

// --------------------------------------------------------- confirms
ConfirmText confirmText(Confirm c, const std::string &s, int count) {
    switch (c) {
        case Confirm::DismissAdmin:
            return {"Dismiss admin?", s + " will lose all admin rights in this chat.", "Dismiss"};
        case Confirm::RemoveUser:
            return {"Remove " + s + "?",
                    s + " will be removed and can't rejoin by invite link until unbanned.", "Remove"};
        case Confirm::Unban:
            return {"Unban " + s + "?", s + " will be able to rejoin the chat by invite link.",
                    "Unban", false};
        case Confirm::LiftRestrictions:
            return {"Lift restrictions?", s + " gets the chat\xE2\x80\x99s default permissions back.",
                    "Lift", false};
        case Confirm::RevokeLink:
            return {"Revoke link?",
                    quote(s) + " stops working for everyone. People who already joined stay.",
                    "Revoke"};
        case Confirm::DeleteLink:
            return {"Delete link?", quote(s) + " is removed from the revoked list.", "Delete"};
        case Confirm::DeleteAllRevoked:
            return {"Delete all revoked links?",
                    "All " + plural(count, "revoked link is", "revoked links are") + " removed.",
                    "Delete all"};
        case Confirm::ApproveAll:
            return {"Accept all requests?",
                    "All " + plural(count, "person", "people") + " waiting will join " + s + ".",
                    "Accept all", false};
        case Confirm::DeclineAll:
            return {"Dismiss all requests?",
                    "All " + plural(count, "request", "requests") + " to join " + s + " are declined.",
                    "Dismiss all"};
        case Confirm::MakePrivate:
            return {"Make private?",
                    "The public link t.me/" + s + " is released and others can take it.",
                    "Make private"};
        case Confirm::DiscardChanges:
            return {"Discard changes?", "Your changes to " + s + " aren\xE2\x80\x99t saved.",
                    "Discard"};
        case Confirm::None: break;
    }
    return {};
}

// ---------------------------------------------------------- requests
#define CHAT_REQ(name, type)                          \
    Json r = obj(type);                               \
    r.set("chat_id", Json::makeInt(chatId));

Json setTitleRequest(int64_t chatId, const std::string &title) {
    CHAT_REQ(r, "setChatTitle");
    r.set("title", Json::makeStr(title));
    return r;
}
Json setDescriptionRequest(int64_t chatId, const std::string &d) {
    CHAT_REQ(r, "setChatDescription");
    r.set("description", Json::makeStr(d));
    return r;
}
Json setPhotoRequest(int64_t chatId, const std::string &path) {
    CHAT_REQ(r, "setChatPhoto");
    Json f = obj("inputFileLocal");
    f.set("path", Json::makeStr(path));
    Json p = obj("inputChatPhotoStatic");
    p.set("photo", std::move(f));
    r.set("photo", std::move(p));
    return r;
}
Json setUsernameRequest(int64_t supergroupId, const std::string &u) {
    Json r = obj("setSupergroupUsername");
    r.set("supergroup_id", Json::makeInt(supergroupId));
    r.set("username", Json::makeStr(u));
    return r;
}
Json checkUsernameRequest(int64_t chatId, const std::string &u) {
    CHAT_REQ(r, "checkChatUsername");
    r.set("username", Json::makeStr(u));
    return r;
}
Json setPermissionsRequest(int64_t chatId, const Permissions &p) {
    CHAT_REQ(r, "setChatPermissions");
    r.set("permissions", permissionsJson(p));
    return r;
}
Json setSlowModeRequest(int64_t chatId, int s) {
    CHAT_REQ(r, "setChatSlowModeDelay");
    r.set("slow_mode_delay", Json::makeInt(s));
    return r;
}
Json setReactionsRequest(int64_t chatId, Reactions mode, const std::vector<std::string> &emoji) {
    CHAT_REQ(r, "setChatAvailableReactions");
    Json a;
    if (mode == Reactions::All) {
        a = obj("chatAvailableReactionsAll");
    } else {
        a = obj("chatAvailableReactionsSome");
        Json list = Json::makeArr();
        if (mode == Reactions::Some)
            for (const std::string &e : emoji) {
                Json x = obj("reactionTypeEmoji");
                x.set("emoji", Json::makeStr(e));
                list.push(std::move(x));
            }
        a.set("reactions", std::move(list));
    }
    a.set("max_reaction_count", Json::makeInt(11));
    r.set("available_reactions", std::move(a));
    return r;
}
Json setDiscussionGroupRequest(int64_t chatId, int64_t discussionChatId) {
    CHAT_REQ(r, "setChatDiscussionGroup");
    r.set("discussion_chat_id", Json::makeInt(discussionChatId));
    return r;
}
Json suitableDiscussionChatsRequest() { return obj("getSuitableDiscussionChats"); }
Json signMessagesRequest(int64_t supergroupId, bool sign, bool showAuthor) {
    Json r = obj("toggleSupergroupSignMessages");
    r.set("supergroup_id", Json::makeInt(supergroupId));
    r.set("sign_messages", Json::makeBool(sign));
    r.set("show_message_sender", Json::makeBool(showAuthor));
    return r;
}
Json protectedContentRequest(int64_t chatId, bool on) {
    CHAT_REQ(r, "toggleChatHasProtectedContent");
    r.set("has_protected_content", Json::makeBool(on));
    return r;
}
Json allHistoryRequest(int64_t supergroupId, bool available) {
    Json r = obj("toggleSupergroupIsAllHistoryAvailable");
    r.set("supergroup_id", Json::makeInt(supergroupId));
    r.set("is_all_history_available", Json::makeBool(available));
    return r;
}
Json getChatRequest(int64_t chatId) {
    CHAT_REQ(r, "getChat");
    return r;
}
Json getSupergroupRequest(int64_t supergroupId) {
    Json r = obj("getSupergroup");
    r.set("supergroup_id", Json::makeInt(supergroupId));
    return r;
}
Json supergroupFullInfoRequest(int64_t supergroupId) {
    Json r = obj("getSupergroupFullInfo");
    r.set("supergroup_id", Json::makeInt(supergroupId));
    return r;
}
Json basicGroupFullInfoRequest(int64_t basicGroupId) {
    Json r = obj("getBasicGroupFullInfo");
    r.set("basic_group_id", Json::makeInt(basicGroupId));
    return r;
}

namespace {
Json memberStatusRequest(int64_t chatId, int64_t userId, Json status) {
    CHAT_REQ(r, "setChatMemberStatus");
    r.set("member_id", userSender(userId));
    r.set("status", std::move(status));
    return r;
}
}  // namespace

Json promoteRequest(int64_t chatId, int64_t userId, const AdminRights &rights) {
    Json s = obj("chatMemberStatusAdministrator");
    s.set("can_be_edited", Json::makeBool(true));
    s.set("rights", rightsJson(rights));
    return memberStatusRequest(chatId, userId, std::move(s));
}
Json dismissAdminRequest(int64_t chatId, int64_t userId) {
    Json s = obj("chatMemberStatusMember");
    s.set("member_until_date", Json::makeInt(0));
    return memberStatusRequest(chatId, userId, std::move(s));
}
Json setAdminTitleRequest(int64_t chatId, int64_t userId, const std::string &title) {
    CHAT_REQ(r, "setChatMemberTag");
    r.set("user_id", Json::makeInt(userId));
    r.set("tag", Json::makeStr(title));
    return r;
}
Json membersRequest(int64_t chatId, const char *filterType, const std::string &q, int limit) {
    CHAT_REQ(r, "searchChatMembers");
    r.set("query", Json::makeStr(q));
    r.set("limit", Json::makeInt(limit));
    r.set("filter", obj(filterType));
    return r;
}
Json banRequest(int64_t chatId, int64_t userId, int64_t untilDate) {
    Json s = obj("chatMemberStatusBanned");
    s.set("banned_until_date", Json::makeInt(untilDate));
    return memberStatusRequest(chatId, userId, std::move(s));
}
Json unbanRequest(int64_t chatId, int64_t userId) {
    return memberStatusRequest(chatId, userId, obj("chatMemberStatusLeft"));
}
Json restrictRequest(int64_t chatId, int64_t userId, const Permissions &p, int64_t untilDate) {
    Json s = obj("chatMemberStatusRestricted");
    s.set("is_member", Json::makeBool(true));
    s.set("restricted_until_date", Json::makeInt(untilDate));
    s.set("permissions", permissionsJson(p));
    return memberStatusRequest(chatId, userId, std::move(s));
}
Json liftRestrictionsRequest(int64_t chatId, int64_t userId) {
    Json s = obj("chatMemberStatusMember");
    s.set("member_until_date", Json::makeInt(0));
    return memberStatusRequest(chatId, userId, std::move(s));
}

Json linksRequest(int64_t chatId, int64_t creatorUserId, bool revoked, int limit) {
    CHAT_REQ(r, "getChatInviteLinks");
    r.set("creator_user_id", Json::makeInt(creatorUserId));
    r.set("is_revoked", Json::makeBool(revoked));
    r.set("offset_date", Json::makeInt(0));
    r.set("offset_invite_link", Json::makeStr(""));
    r.set("limit", Json::makeInt(limit));
    return r;
}
Json createLinkRequest(int64_t chatId, const std::string &name, int64_t exp, int limit,
                       bool req) {
    CHAT_REQ(r, "createChatInviteLink");
    r.set("name", Json::makeStr(name));
    r.set("expiration_date", Json::makeInt(exp));
    r.set("member_limit", Json::makeInt(req ? 0 : limit));
    r.set("creates_join_request", Json::makeBool(req));
    return r;
}
Json editLinkRequest(int64_t chatId, const std::string &link, const std::string &name,
                     int64_t exp, int limit, bool req) {
    CHAT_REQ(r, "editChatInviteLink");
    r.set("invite_link", Json::makeStr(link));
    r.set("name", Json::makeStr(name));
    r.set("expiration_date", Json::makeInt(exp));
    r.set("member_limit", Json::makeInt(req ? 0 : limit));
    r.set("creates_join_request", Json::makeBool(req));
    return r;
}
Json revokeLinkRequest(int64_t chatId, const std::string &link) {
    CHAT_REQ(r, "revokeChatInviteLink");
    r.set("invite_link", Json::makeStr(link));
    return r;
}
Json deleteRevokedLinkRequest(int64_t chatId, const std::string &link) {
    CHAT_REQ(r, "deleteRevokedChatInviteLink");
    r.set("invite_link", Json::makeStr(link));
    return r;
}
Json deleteAllRevokedRequest(int64_t chatId, int64_t creatorUserId) {
    CHAT_REQ(r, "deleteAllRevokedChatInviteLinks");
    r.set("creator_user_id", Json::makeInt(creatorUserId));
    return r;
}
Json linkMembersRequest(int64_t chatId, const std::string &link, int limit) {
    CHAT_REQ(r, "getChatInviteLinkMembers");
    r.set("invite_link", Json::makeStr(link));
    r.set("only_with_expired_subscription", Json::makeBool(false));
    r.set("offset_member", Json());
    r.set("limit", Json::makeInt(limit));
    return r;
}
Json checkLinkRequest(const std::string &link) {
    Json r = obj("checkChatInviteLink");
    r.set("invite_link", Json::makeStr(link));
    return r;
}
Json joinByLinkRequest(const std::string &link) {
    Json r = obj("joinChatByInviteLink");
    r.set("invite_link", Json::makeStr(link));
    return r;
}
Json joinRequestsRequest(int64_t chatId, const std::string &link, const std::string &q,
                         int limit) {
    CHAT_REQ(r, "getChatJoinRequests");
    r.set("invite_link", Json::makeStr(link));
    r.set("query", Json::makeStr(q));
    r.set("offset_request", Json());
    r.set("limit", Json::makeInt(limit));
    return r;
}
Json processRequest(int64_t chatId, int64_t userId, bool approve) {
    CHAT_REQ(r, "processChatJoinRequest");
    r.set("user_id", Json::makeInt(userId));
    r.set("approve", Json::makeBool(approve));
    return r;
}
Json processAllRequest(int64_t chatId, const std::string &link, bool approve) {
    CHAT_REQ(r, "processChatJoinRequests");
    r.set("invite_link", Json::makeStr(link));
    r.set("approve", Json::makeBool(approve));
    return r;
}
Json eventLogRequest(int64_t chatId, const std::string &q, int64_t fromEventId,
                     const LogFilter &f, int limit) {
    CHAT_REQ(r, "getChatEventLog");
    r.set("query", Json::makeStr(q));
    r.set("from_event_id", Json::makeInt(fromEventId));
    r.set("limit", Json::makeInt(limit));
    r.set("filters", logFiltersJson(f));
    Json ids = Json::makeArr();
    for (int64_t u : f.admins) ids.push(Json::makeInt(u));
    r.set("user_ids", std::move(ids));
    return r;
}
#undef CHAT_REQ

// -------------------------------------------------------------- mock
MockWorld mockWorld(const data::Chat &chat, const data::Session &session, int64_t now) {
    MockWorld w;
    ChatSettings &s = w.settings;
    s.chatId = chat.id;
    s.title = chat.title;
    s.kind = chat.kind == "Channel" ? ChatKind::Channel : ChatKind::Supergroup;
    s.supergroupId = 900000 + (chat.id < 0 ? -chat.id : chat.id);
    s.hasPhoto = chat.hasPhoto;
    const bool channel = isChannel(s);
    s.description = channel ? "News and updates, every weekday."
                            : "Weekend plans, hikes and board games. Be kind.";
    s.username = channel ? "" : "";
    s.permissions = Permissions{};
    s.permissions.pinMessages = false;
    s.permissions.changeInfo = false;
    s.slowModeDelay = channel ? 0 : 30;
    s.reactions = channel ? Reactions::Some : Reactions::All;
    if (channel) s.reactionEmoji = {defaultReactions()[0], defaultReactions()[2], defaultReactions()[3]};
    s.signMessages = channel;
    s.allHistoryAvailable = true;
    s.isOwner = true;
    s.myRights = defaultRights(channel);
    s.myRights.promoteMembers = true;
    s.myRights.restrictMembers = !channel;
    s.myRights.pinMessages = !channel;
    s.primaryLink = "https://t.me/+Wk3nd" + std::string(channel ? "Nws" : "Clb") + "PrM1x";
    s.loaded = true;

    std::vector<data::Member> members = session.members(chat.id);
    auto nameOf = [&](int64_t id, const char *fb) {
        for (const auto &m : members)
            if (m.userId == id && !m.name.empty()) return m.name;
        if (const data::Peer *p = session.peer(id); p && !p->name.empty()) return p->name;
        return std::string(fb);
    };
    // Admins: the viewer (owner) plus the session's admins.
    AdminEntry owner;
    owner.userId = 100;
    owner.name = "You";
    owner.isOwner = true;
    owner.rights = s.myRights;
    w.admins.push_back(owner);
    for (const auto &m : members) {
        if (m.role != data::Member::Role::Admin) continue;
        AdminEntry a;
        a.userId = m.userId;
        a.name = m.name;
        a.customTitle = m.customRank;
        a.canBeEdited = true;
        a.rights = defaultRights(channel);
        if (!m.customRank.empty()) a.rights.promoteMembers = true;
        w.admins.push_back(a);
    }
    if (w.admins.size() == 1) {
        AdminEntry a;
        a.userId = 101;
        a.name = nameOf(101, "Alex Morgan");
        a.canBeEdited = true;
        a.rights = defaultRights(channel);
        w.admins.push_back(a);
    }
    s.adminCount = (int)w.admins.size();
    s.memberCount = members.empty() ? (channel ? 1240 : 8) : (int)members.size();

    RestrictedEntry ban;
    ban.userId = 120;
    ban.name = "Spam Bot 3000";
    ban.banned = true;
    ban.isMember = false;
    w.removed.push_back(ban);
    RestrictedEntry ban2;
    ban2.userId = 121;
    ban2.name = "Jordan Price";
    ban2.banned = true;
    ban2.isMember = false;
    ban2.untilDate = now + 3 * 86400;
    w.removed.push_back(ban2);
    if (!channel) {
        RestrictedEntry r;
        r.userId = 108;
        r.name = nameOf(108, "Noah Silva");
        r.untilDate = now + 86400;
        r.permissions = s.permissions;
        r.permissions.sendPhotos = r.permissions.sendVideos = r.permissions.sendOther = false;
        r.permissions.addLinkPreviews = false;
        w.restricted.push_back(r);
    }
    s.bannedCount = (int)w.removed.size();
    s.restrictedCount = (int)w.restricted.size();

    InviteLink primary;
    primary.link = s.primaryLink;
    primary.creatorUserId = 100;
    primary.date = now - 40 * 86400;
    primary.isPrimary = true;
    primary.memberCount = 5;
    w.links.push_back(primary);
    InviteLink hike;
    hike.link = "https://t.me/+H1keSat2026qa";
    hike.name = "Saturday hike";
    hike.creatorUserId = 100;
    hike.date = now - 2 * 86400;
    hike.expirationDate = now + 5 * 86400;
    hike.memberLimit = 20;
    hike.memberCount = 3;
    w.links.push_back(hike);
    InviteLink approve;
    approve.link = "https://t.me/+Appr0veMe77zz";
    approve.name = "Friends of friends";
    approve.creatorUserId = 100;
    approve.date = now - 86400;
    approve.createsJoinRequest = true;
    approve.pendingRequests = 3;
    w.links.push_back(approve);
    InviteLink old;
    old.link = "https://t.me/+0ldL1nkRevkd";
    old.name = "Spring meetup";
    old.creatorUserId = 100;
    old.date = now - 90 * 86400;
    old.isRevoked = true;
    old.memberCount = 12;
    w.links.push_back(old);
    sortLinks(w.links);
    w.linkMembers[primary.link] = {
        {102, nameOf(102, "Maya Patel"), now - 30 * 86400, 0},
        {103, nameOf(103, "Emma Wilson"), now - 21 * 86400, 0},
        {104, nameOf(104, "Oliver James"), now - 12 * 86400, 0},
        {107, nameOf(107, "Ruby Chen"), now - 6 * 86400, 0},
        {108, nameOf(108, "Noah Silva"), now - 2 * 86400, 0},
    };
    w.linkMembers[hike.link] = {
        {130, "Sam Taylor", now - 40 * 3600, 0},
        {131, "Priya Nair", now - 20 * 3600, 0},
        {132, "Leo Martin", now - 3 * 3600, 0},
    };

    w.requests = {
        {140, "Hannah Lee", "Climber and board game fan, friend of Maya.", now - 3 * 3600, false},
        {141, "Marco Rossi", "", now - 26 * 3600, false},
        {142, "Aiko Tanaka", "Moved here last month, looking for hiking buddies.", now - 50 * 3600, false},
    };

    auto ev = [&](int64_t id, int64_t ago, int64_t actor, const char *actorName, EventKind k,
                  const char *type, std::string text, std::string detail = {}) {
        Event e;
        e.id = id;
        e.date = now - ago;
        e.actorId = actor;
        e.actorName = actorName;
        e.kind = k;
        e.type = type;
        e.text = std::move(text);
        e.detail = std::move(detail);
        w.events.push_back(e);
    };
    const std::string alex = nameOf(101, "Alex Morgan");
    const std::string liam = nameOf(109, "Liam Brooks");
    ev(12, 600, 101, alex.c_str(), EventKind::Pins, "chatEventMessagePinned",
       alex + " pinned a message", "Saturday hike: meet at the trailhead at 8:00");
    ev(11, 2 * 3600, 100, "You", EventKind::Settings, "chatEventSlowModeDelayChanged",
       "You set slow mode to 30s");
    ev(10, 5 * 3600, 109, liam.c_str(), EventKind::Restrictions, "chatEventMemberRestricted",
       liam + " restricted " + nameOf(108, "Noah Silva"));
    ev(9, 9 * 3600, 132, "Leo Martin", EventKind::Joins, "chatEventMemberJoinedByInviteLink",
       "Leo Martin joined via Saturday hike");
    ev(8, 26 * 3600, 101, alex.c_str(), EventKind::Deletions, "chatEventMessageDeleted",
       alex + " deleted a message", "Buy cheap followers here!!");
    ev(7, 30 * 3600, 100, "You", EventKind::Info, "chatEventTitleChanged",
       "You changed the title to \xE2\x80\x9C" + chat.title + "\xE2\x80\x9D",
       "Was \xE2\x80\x9CWeekend crew\xE2\x80\x9D");
    ev(6, 2 * 86400, 100, "You", EventKind::Links, "chatEventInviteLinkRevoked",
       "You revoked Spring meetup");
    ev(5, 3 * 86400, 100, "You", EventKind::Promotions, "chatEventMemberPromoted",
       "You made " + liam + " an admin");
    ev(4, 3 * 86400 + 600, 109, liam.c_str(), EventKind::Edits, "chatEventMessageEdited",
       liam + " edited a message", "Board games night moved to Friday 19:00");
    ev(3, 4 * 86400, 120, "Spam Bot 3000", EventKind::Leaves, "chatEventMemberLeft",
       "Spam Bot 3000 left the chat");
    ev(2, 5 * 86400, 101, alex.c_str(), EventKind::Invites, "chatEventMemberInvited",
       alex + " added " + nameOf(107, "Ruby Chen"));
    ev(1, 6 * 86400, 100, "You", EventKind::Settings, "chatEventHasProtectedContentToggled",
       "You allowed saving content");
    return w;
}

}  // namespace telim::admin
