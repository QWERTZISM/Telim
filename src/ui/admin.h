// Telim — groups and channels administration (batch 6): create a basic
// group / supergroup / channel, edit chat settings, administrators,
// removed and restricted users, invite links, join requests and the
// admin log.
//
// Behaviour reference: tdesktop `boxes/peers/edit_peer_info_box`,
// `edit_peer_permissions_box`, `edit_participant_box`,
// `edit_peer_invite_links`, `edit_peer_requests_box`, `add_contact_box`
// (group/channel creation), `history/admin_log/` as documented
// behaviour only (tdesktop is GPLv3, no code copied). Fluid
// (DESIGN_SYSTEM "Inspector": members/permissions; COMPONENT_ACTIONS
// "Inspector": edit info calls the permitted edit flow; "Dialogs":
// new group/channel, edit, confirmation; destructive actions confirm
// with explicit scope; every mutation has pending/success/failure).
//
// This file is the logic half (parsing, labels, validation, request
// shapes; no drawing, unit-tested by tests/test_groups_admin.cpp).
// admin_view.cpp draws the screens.
//
// TDLib (td_api.tl master, checked 18 Dec 2026):
//   createNewBasicGroupChat user_ids title message_auto_delete_time
//       = CreatedBasicGroupChat (chat_id failed_to_add_members)
//   createNewSupergroupChat title is_forum is_channel description
//       location message_auto_delete_time for_import = Chat
//   setChatTitle / setChatDescription / setChatPhoto(inputChatPhotoStatic)
//   setSupergroupUsername supergroup_id username ("" = private)
//   checkChatUsername chat_id username = CheckChatUsernameResult
//   setChatPermissions chat_id permissions:chatPermissions
//   setChatSlowModeDelay chat_id slow_mode_delay
//   setChatAvailableReactions chat_id available_reactions
//       (chatAvailableReactionsAll | chatAvailableReactionsSome)
//   setChatDiscussionGroup chat_id discussion_chat_id; getSuitableDiscussionChats
//   toggleSupergroupSignMessages supergroup_id sign_messages show_message_sender
//   toggleChatHasProtectedContent chat_id has_protected_content
//   toggleSupergroupIsAllHistoryAvailable supergroup_id is_all_history_available
//   setChatMemberStatus chat_id member_id status
//       (chatMemberStatusAdministrator can_be_edited rights /
//        chatMemberStatusMember / chatMemberStatusRestricted is_member
//        restricted_until_date permissions / chatMemberStatusBanned)
//   setChatMemberTag chat_id user_id tag     (admin custom title)
//   searchChatMembers chat_id query limit filter
//       (chatMembersFilterAdministrators | Banned | Restricted)
//   getChatInviteLinks chat_id creator_user_id is_revoked offset_date
//       offset_invite_link limit = ChatInviteLinks
//   createChatInviteLink / editChatInviteLink chat_id [invite_link] name
//       expiration_date member_limit creates_join_request = ChatInviteLink
//   revokeChatInviteLink chat_id invite_link = ChatInviteLinks
//   deleteRevokedChatInviteLink chat_id invite_link
//   deleteAllRevokedChatInviteLinks chat_id creator_user_id
//   getChatInviteLinkMembers chat_id invite_link
//       only_with_expired_subscription offset_member limit
//   checkChatInviteLink invite_link = ChatInviteLinkInfo
//   joinChatByInviteLink invite_link = ChatJoinResult
//   getChatJoinRequests chat_id invite_link query offset_request limit
//   processChatJoinRequest chat_id user_id approve
//   processChatJoinRequests chat_id invite_link approve
//   updateChatPendingJoinRequests chat_id pending_join_requests
//   getChatEventLog chat_id query from_event_id limit filters user_ids

#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "data/model.h"
#include "json.h"

namespace telim::admin {

// ------------------------------------------------------------ limits
constexpr int kTitleMax = 128;
constexpr int kDescriptionMax = 255;
constexpr int kUsernameMin = 5;
constexpr int kUsernameMax = 32;
constexpr int kAdminTitleMax = 16;
constexpr int kLinkNameMax = 32;
constexpr int kLinkMemberLimitMax = 99999;
constexpr int kBasicGroupMembersMax = 200;  // createNewBasicGroupChat cap

// ------------------------------------------------------- permissions
// chatPermissions, field for field.
struct Permissions {
    bool sendBasic = true;
    bool sendAudios = true;
    bool sendDocuments = true;
    bool sendPhotos = true;
    bool sendVideos = true;
    bool sendVideoNotes = true;
    bool sendVoiceNotes = true;
    bool sendPolls = true;
    bool sendOther = true;  // stickers, GIFs, games, inline bots
    bool addLinkPreviews = true;
    bool reactToMessages = true;
    bool editTag = false;
    bool changeInfo = false;
    bool inviteUsers = true;
    bool pinMessages = false;
    bool createTopics = false;
    bool operator==(const Permissions &o) const;
    bool operator!=(const Permissions &o) const { return !(*this == o); }
};
Permissions parsePermissions(const Json &j);
Json permissionsJson(const Permissions &p);

// One toggle row on the permissions screens. `media` rows are grouped
// under "Send media"; `field` points into the struct.
struct PermissionRow {
    const char *label;
    bool Permissions::*field;
    bool media;
};
// Rows for a supergroup (or basic group) in display order. Topics only
// for forums.
std::vector<PermissionRow> permissionRows(bool forum);
// "12/14" style count of what members may do (the Permissions row
// value on the edit screen).
int enabledCount(const Permissions &p, bool forum);
int totalCount(bool forum);
// Restricting a single user can never grant more than the chat
// defaults: the effective value is the AND of both.
Permissions clampToDefaults(const Permissions &user, const Permissions &defaults);

// ---------------------------------------------------- admin rights
// chatAdministratorRights (the subset Telim edits; the others are sent
// as false, or as true where Telegram grants them with the role).
struct AdminRights {
    bool manageChat = true;
    bool changeInfo = false;
    bool postMessages = false;    // channels
    bool editMessages = false;    // channels
    bool deleteMessages = false;
    bool inviteUsers = false;
    bool restrictMembers = false; // groups ("Ban users")
    bool pinMessages = false;     // groups
    bool manageTopics = false;    // forums
    bool promoteMembers = false;
    bool manageVideoChats = false;
    bool postStories = false;
    bool editStories = false;
    bool deleteStories = false;
    bool manageTags = false;      // groups (member tags / titles)
    bool isAnonymous = false;     // groups ("Remain anonymous")
    bool operator==(const AdminRights &o) const;
};
AdminRights parseRights(const Json &j);
Json rightsJson(const AdminRights &r);
struct RightRow {
    const char *label;
    bool AdminRights::*field;
};
// Rows for a group or channel in display order.
std::vector<RightRow> rightRows(bool channel, bool forum);
// Defaults for a new admin (tdesktop-like: everything except adding
// new admins and anonymity).
AdminRights defaultRights(bool channel);
// The editor may grant only rights it holds itself; the owner holds
// all. Rows outside `editor` are shown disabled.
bool canGrant(const AdminRights &editor, bool editorIsOwner,
              bool AdminRights::*field);
// "Can delete messages, ban users…" summary for an admin row
// ("Owner" for the owner, "No rights" when nothing is set).
std::string rightsSummary(const AdminRights &r, bool channel, bool owner);

// --------------------------------------------------------- members
struct AdminEntry {
    int64_t userId = 0;
    std::string name;
    std::string customTitle;
    bool isOwner = false;
    bool canBeEdited = false;
    AdminRights rights;
};
struct RestrictedEntry {
    int64_t userId = 0;
    std::string name;
    bool banned = false;      // removed (Banned) vs restricted (exception)
    bool isMember = true;
    int64_t untilDate = 0;    // 0 = forever
    Permissions permissions;  // restricted users only
};
// chatMembers -> admins (owner first). Names from the Session.
std::vector<AdminEntry> parseAdmins(const Json &chatMembers,
                                    const data::Session &session);
// chatMembers -> removed or restricted users (by status type).
std::vector<RestrictedEntry> parseRestricted(const Json &chatMembers,
                                             const data::Session &session);
// "Forever" / "Until 22 Dec 2026, 18:00" / "For 2 more days".
std::string untilLabel(int64_t untilDate, int64_t now);
// Restriction durations offered by the box (seconds, 0 = forever).
const std::vector<int> &restrictDurations();
std::string durationLabel(int seconds);

// -------------------------------------------------------- settings
enum class ChatKind { BasicGroup, Supergroup, Channel };
enum class Reactions { All, Some, None };
struct ChatSettings {
    int64_t chatId = 0;
    ChatKind kind = ChatKind::Supergroup;
    int64_t supergroupId = 0;
    int64_t basicGroupId = 0;
    bool forum = false;
    std::string title;
    std::string description;
    std::string username;  // "" = private
    bool hasPhoto = false;
    std::string photoPath;  // a new photo picked in the editor
    Permissions permissions;
    int slowModeDelay = 0;
    Reactions reactions = Reactions::All;
    std::vector<std::string> reactionEmoji;  // Some
    int64_t linkedChatId = 0;
    std::string linkedChatTitle;
    bool signMessages = false;      // channels
    bool showAuthorProfiles = false;  // channels (show_message_sender)
    bool protectedContent = false;
    bool allHistoryAvailable = true;  // supergroups
    int memberCount = 0;
    int adminCount = 0;
    int bannedCount = 0;
    int restrictedCount = 0;
    std::string primaryLink;
    bool isOwner = false;
    AdminRights myRights;  // the viewer's rights (owner: all)
    bool loaded = false;
};
bool isChannel(const ChatSettings &s);
// Fill from the TDLib `chat` object (title, permissions, protected
// content, type ids, available reactions).
void applyChat(ChatSettings &s, const Json &chat);
// supergroup (username, sign messages, member counts, my status).
void applySupergroup(ChatSettings &s, const Json &supergroup);
// supergroupFullInfo / basicGroupFullInfo (description, slow mode,
// linked chat, history visibility, primary invite link, counts).
void applyFullInfo(ChatSettings &s, const Json &fullInfo);
// The edits the user made, as the requests that apply them (only the
// fields that differ from `before`). Basic groups can't have a
// username, slow mode, linked chat or hidden history (TDLib would
// upgrade them first; Telim does not do that silently).
std::vector<Json> diffRequests(const ChatSettings &before, const ChatSettings &after);
// Batch 7: toggleSupergroupIsForum (supergroups only; a basic group
// must be upgraded first).
Json forumRequest(int64_t supergroupId, bool isForum);

// Slow mode steps (seconds) and labels ("Off", "10s", "1m", "1h").
const std::vector<int> &slowModeSteps();
std::string slowModeLabel(int seconds);
// Allowed reaction choices for "Some" (Telegram's default set).
const std::vector<std::string> &defaultReactions();
std::string reactionsLabel(const ChatSettings &s);

// Usernames: 5–32 of a–z, 0–9, _; starts with a letter; no "__"; not
// ending in "_". Returns "" when valid, else the reason.
std::string usernameError(const std::string &username);
// Map a checkChatUsernameResult* type to a message ("" = available).
std::string usernameCheckMessage(const std::string &resultType);

// --------------------------------------------------------- creation
struct CreateDraft {
    ChatKind kind = ChatKind::BasicGroup;
    std::string title;
    std::string description;  // supergroups and channels
    std::string photoPath;
    std::vector<int64_t> members;
    bool isPublic = false;    // channels and supergroups
    std::string username;
};
// "" when the draft can be created, else what to fix.
std::string createError(const CreateDraft &d);
// The first request (createNewBasicGroupChat / createNewSupergroupChat).
Json createRequest(const CreateDraft &d);
// Requests that follow once the chat id is known: photo, members for
// supergroups/channels (addChatMembers), username (setSupergroupUsername).
std::vector<Json> afterCreateRequests(const CreateDraft &d, int64_t chatId,
                                      int64_t supergroupId);
// The chat id in a createNewBasicGroupChat / createNewSupergroupChat
// answer (createdBasicGroupChat.chat_id or chat.id), and the
// supergroup id for a supergroup / channel.
int64_t createdChatId(const Json &answer);
int64_t createdSupergroupId(const Json &answer);

// ------------------------------------------------------ invite links
struct InviteLink {
    std::string link;
    std::string name;
    int64_t creatorUserId = 0;
    int64_t date = 0;
    int64_t expirationDate = 0;  // 0 = never
    int memberLimit = 0;         // 0 = unlimited
    int memberCount = 0;
    int pendingRequests = 0;
    bool createsJoinRequest = false;
    bool isPrimary = false;
    bool isRevoked = false;
};
InviteLink parseLink(const Json &j);
std::vector<InviteLink> parseLinks(const Json &chatInviteLinks);
bool isExpired(const InviteLink &l, int64_t now);
bool isExhausted(const InviteLink &l);  // usage limit reached
// Row title: the name, else the link without "https://".
std::string linkTitle(const InviteLink &l);
// Row subtitle: "3 joined · 2 requests · expires in 2 days" /
// "Expired" / "Revoked" / "No one joined yet".
std::string linkSubtitle(const InviteLink &l, int64_t now);
// Expiry presets (seconds from now, 0 = never) and usage limit presets
// (0 = unlimited).
const std::vector<int> &expiryPresets();
const std::vector<int> &usageLimitPresets();
struct LinkMember {
    int64_t userId = 0;
    std::string name;
    int64_t joinedDate = 0;
    int64_t approverUserId = 0;
};
std::vector<LinkMember> parseLinkMembers(const Json &chatInviteLinkMembers,
                                         const data::Session &session);
// Validate a link draft ("" = ok). A link that creates join requests
// can't have a usage limit (Telegram's rule).
std::string linkDraftError(const std::string &name, int memberLimit,
                           bool createsJoinRequest);
// Keep the list sorted: primary first, then active by date desc, then
// revoked.
void sortLinks(std::vector<InviteLink> &links);
// The link that replaces `old` after revoke (revokeChatInviteLink
// returns the revoked link, plus the new primary for a primary link):
// marks the old one revoked and inserts the new one.
void applyRevoke(std::vector<InviteLink> &links, const Json &chatInviteLinks);

// Join by link: preview from chatInviteLinkInfo.
struct LinkPreview {
    int64_t chatId = 0;  // 0 = not a member yet
    std::string title;
    std::string description;
    std::string type;    // "Group" / "Channel" / "Supergroup"
    int memberCount = 0;
    bool isPublic = false;
    bool createsJoinRequest = false;
    std::vector<int64_t> memberIds;
};
LinkPreview parseLinkPreview(const Json &info);
// t.me/+hash, t.me/joinchat/hash, tg://join?invite=hash, or a bare
// "+hash": normalised to https://t.me/+hash; "" when not an invite.
std::string normalizeInviteLink(const std::string &input);
std::string joinButtonLabel(const LinkPreview &p);  // "Join group" / "Request to join"

// ------------------------------------------------------ join requests
std::vector<data::JoinRequest> parseJoinRequests(const Json &chatJoinRequests,
                                                 const data::Session &session);
// Pending requests the chat object / update carries (count and the
// first requesters for the bar).
struct Pending {
    int count = 0;
    std::vector<int64_t> userIds;
};
Pending parsePending(const Json &chatJoinRequestsInfo);
// "3 requests to join" / "Alex wants to join".
std::string pendingBarText(const Pending &p, const data::Session &session);

// ---------------------------------------------------------- admin log
enum class EventKind {
    Edits, Deletions, Pins, Joins, Leaves, Invites, Promotions,
    Restrictions, Info, Settings, Links, VideoChats, Other,
};
constexpr int kEventKinds = 13;
const char *eventKindLabel(EventKind k);
struct Event {
    int64_t id = 0;
    int64_t date = 0;
    int64_t actorId = 0;
    std::string actorName;
    std::string type;  // the chatEvent* action type
    EventKind kind = EventKind::Other;
    std::string text;  // readable: "Alex changed the title to “Club”"
    std::string detail;  // quoted old/new text, message preview
};
Event parseEvent(const Json &chatEvent, const data::Session &session);
std::vector<Event> parseEvents(const Json &chatEvents, const data::Session &session);
struct LogFilter {
    bool kinds[kEventKinds];
    std::vector<int64_t> admins;  // empty = all
    LogFilter();
    bool all() const;
};
// chatEventLogFilters for the request (null when everything is on).
Json logFiltersJson(const LogFilter &f);
// Local filtering of already-loaded events (mock mode and quick
// toggling before the server answers).
std::vector<Event> filterEvents(const std::vector<Event> &events, const LogFilter &f);

// --------------------------------------------------------- confirms
enum class Confirm {
    None, DismissAdmin, RemoveUser, Unban, LiftRestrictions, RevokeLink,
    DeleteLink, DeleteAllRevoked, ApproveAll, DeclineAll, MakePrivate,
    DiscardChanges,
};
struct ConfirmText {
    std::string title;
    std::string body;
    std::string action;
    bool danger = true;
};
// Explicit scope: names the person / link / count it affects.
ConfirmText confirmText(Confirm c, const std::string &subject, int count = 0);

// ---------------------------------------------------------- requests
Json setTitleRequest(int64_t chatId, const std::string &title);
Json setDescriptionRequest(int64_t chatId, const std::string &description);
Json setPhotoRequest(int64_t chatId, const std::string &path);
Json setUsernameRequest(int64_t supergroupId, const std::string &username);
Json checkUsernameRequest(int64_t chatId, const std::string &username);
Json setPermissionsRequest(int64_t chatId, const Permissions &p);
Json setSlowModeRequest(int64_t chatId, int seconds);
Json setReactionsRequest(int64_t chatId, Reactions mode,
                         const std::vector<std::string> &emoji);
Json setDiscussionGroupRequest(int64_t chatId, int64_t discussionChatId);
Json suitableDiscussionChatsRequest();
Json signMessagesRequest(int64_t supergroupId, bool sign, bool showAuthor);
Json protectedContentRequest(int64_t chatId, bool on);
Json allHistoryRequest(int64_t supergroupId, bool available);
Json getChatRequest(int64_t chatId);
Json getSupergroupRequest(int64_t supergroupId);
Json supergroupFullInfoRequest(int64_t supergroupId);
Json basicGroupFullInfoRequest(int64_t basicGroupId);
// Admins.
Json promoteRequest(int64_t chatId, int64_t userId, const AdminRights &r);
Json dismissAdminRequest(int64_t chatId, int64_t userId);
Json setAdminTitleRequest(int64_t chatId, int64_t userId, const std::string &title);
Json membersRequest(int64_t chatId, const char *filterType, const std::string &query,
                    int limit = 200);
// Removed / restricted users.
Json banRequest(int64_t chatId, int64_t userId, int64_t untilDate = 0);
Json unbanRequest(int64_t chatId, int64_t userId);  // -> chatMemberStatusLeft
Json restrictRequest(int64_t chatId, int64_t userId, const Permissions &p,
                     int64_t untilDate);
Json liftRestrictionsRequest(int64_t chatId, int64_t userId);  // -> Member
// Invite links.
// creator_user_id: the viewer for non-owners, any admin for the owner.
Json linksRequest(int64_t chatId, int64_t creatorUserId, bool revoked, int limit = 100);
Json createLinkRequest(int64_t chatId, const std::string &name, int64_t expirationDate,
                       int memberLimit, bool createsJoinRequest);
Json editLinkRequest(int64_t chatId, const std::string &link, const std::string &name,
                     int64_t expirationDate, int memberLimit, bool createsJoinRequest);
Json revokeLinkRequest(int64_t chatId, const std::string &link);
Json deleteRevokedLinkRequest(int64_t chatId, const std::string &link);
Json deleteAllRevokedRequest(int64_t chatId, int64_t creatorUserId);
Json linkMembersRequest(int64_t chatId, const std::string &link, int limit = 100);
Json checkLinkRequest(const std::string &link);
Json joinByLinkRequest(const std::string &link);
// Join requests.
Json joinRequestsRequest(int64_t chatId, const std::string &link, const std::string &query,
                         int limit = 100);
Json processRequest(int64_t chatId, int64_t userId, bool approve);
Json processAllRequest(int64_t chatId, const std::string &link, bool approve);
// Admin log.
Json eventLogRequest(int64_t chatId, const std::string &query, int64_t fromEventId,
                     const LogFilter &f, int limit = 100);

// -------------------------------------------------------------- mock
// A consistent offline admin world for one chat (debug hooks, the mock
// build and the tests): settings, admins, removed/restricted users,
// links with members, join requests and log events.
struct MockWorld {
    ChatSettings settings;
    std::vector<AdminEntry> admins;
    std::vector<RestrictedEntry> removed;
    std::vector<RestrictedEntry> restricted;
    std::vector<InviteLink> links;
    std::map<std::string, std::vector<LinkMember>> linkMembers;
    std::vector<data::JoinRequest> requests;
    std::vector<Event> events;
};
MockWorld mockWorld(const data::Chat &chat, const data::Session &session, int64_t now);

}  // namespace telim::admin
