// Telim — inspector completeness (batch 4): members, add/invite,
// shared-media "View all", dangerous actions.
//
// Behaviour reference: tdesktop `info/profile/`, `boxes/peers/
// edit_participants_box`, `boxes/peers/add_participants_box` as
// documented behaviour only (tdesktop is GPLv3, no code copied). Fluid
// spec (DESIGN_SYSTEM "Inspector"; COMPONENT_ACTIONS "Inspector"): quick
// actions, members/permissions, media tabs, files/links/voice,
// dangerous actions at the bottom; hide unavailable actions based on
// capabilities; member row opens permission-sensitive actions;
// leave/block/delete open a confirmation.
//
// TDLib (td_api.tl master, checked 18 Dec 2026):
//   searchChatMembers chat_id query limit filter = ChatMembers
//   getChatAdministrators chat_id = ChatAdministrators
//       chatAdministrator user_id custom_title is_owner can_be_edited
//   banChatMember chat_id member_id:MessageSender banned_until_date
//       revoke_messages = Ok                              (kick)
//   setChatMemberStatus chat_id member_id status = Ok   (promote/demote:
//       chatMemberStatusAdministrator can_be_edited rights /
//       chatMemberStatusMember member_until_date)
//   addChatMembers chat_id user_ids = FailedToAddMembers
//   createChatInviteLink chat_id name expiration_date member_limit
//       creates_join_request = ChatInviteLink
//   setMessageSenderBlockList sender_id block_list = Ok  (block user)
//   searchChatMessages ... filter (shared media; ApiWrap::requestSharedMedia)

#pragma once

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

#include <cui/cui.h>

#include "apiwrap/api_wrap.h"
#include "data/model.h"
#include "json.h"

namespace telim::inspector {

using Role = data::Member::Role;

// ------------------------------------------------------------- members
// The viewer's own role in the chat, from Chat::memberStatus (a
// composer::Member value: 2 Admin, 3 Creator; anything else Member).
Role viewerRole(const data::Chat &chat);

struct MemberRights {
    bool canKick = false;
    bool canPromote = false;  // make admin
    bool canDemote = false;   // remove admin rights
};
// What the viewer may do to `target`. Owner: everything on anyone but
// the owner and themselves. Admin: kick plain members only. Member:
// nothing. Never on yourself, never on the owner.
MemberRights memberRights(Role viewer, const data::Member &target,
                          int64_t selfUserId);

// Owner first, then admins, then members; by name inside each group.
std::vector<data::Member> sortMembers(std::vector<data::Member> members);
// Badge text for a row: the admin's custom title when set, else
// "Owner" / "Admin"; "" for members.
std::string roleBadge(const data::Member &m);
// Members filter for the dialog: query (case-insensitive substring of
// the name) and admins-only.
std::vector<data::Member> filterMembers(const std::vector<data::Member> &all,
                                        const std::string &query,
                                        bool adminsOnly);

// Apply a chatAdministrators response to a member list: mark roles and
// titles; append admins that were not loaded yet.
void mergeAdministrators(std::vector<data::Member> &members, const Json &admins,
                         const data::Session &session);

Json banMemberRequest(int64_t chatId, int64_t userId);
// Default rights for a new admin. Channels post/edit; groups do not.
Json promoteRequest(int64_t chatId, int64_t userId, bool channel);
Json demoteRequest(int64_t chatId, int64_t userId);
Json addMembersRequest(int64_t chatId, const std::vector<int64_t> &userIds);
Json administratorsRequest(int64_t chatId);
Json createInviteLinkRequest(int64_t chatId);
Json blockUserRequest(int64_t userId, bool blocked);

// Candidates for "Add members": private chats (kind "Chat", positive or
// mock ids) not already in `members`, filtered by `query`.
struct Candidate {
    int64_t userId = 0;
    std::string name;
    std::string status;
};
std::vector<Candidate> addCandidates(const data::Session &session,
                                     int64_t chatId, const std::string &query);

// ------------------------------------------------------- shared media
constexpr int kGridColumns = 3;
constexpr int kInlineMediaMax = 6;  // two rows of three in the panel
// Rows needed for `count` cells in `columns` columns.
int gridRows(int count, int columns);
// The searchMessagesFilter* type behind each inspector tab.
const char *mediaTabFilter(int tab);

// ---------------------------------------------------- dangerous actions
enum class Danger { Leave, Delete, Block, Report };
struct DangerItem {
    Danger kind;
    std::string label;
};
// Grouped at the bottom of the panel, gated by the chat's kind and
// flags: Leave (groups/channels the viewer is in), Delete chat (private
// chats and groups that can be deleted), Block (private chats with a
// user or bot, never Saved), Report (chat.canBeReported).
std::vector<DangerItem> dangerousActions(const data::Chat &chat);

// Quick-action tiles (Fluid: Mute / Add / Search). Groups and channels
// with invite rights get Add; private chats with a user get Call
// instead; bots and Saved get two tiles.
enum class Tile { Mute, Add, Call, Search };
std::vector<Tile> quickTiles(const data::Chat &chat);

// ----------------------------------------------------------------- state
struct State {
    // Members dialog
    bool membersOpen = false;
    int64_t chatId = 0;
    char search[128] = "";
    std::string sentQuery = "\x01";  // last query sent (sentinel: none)
    double queryChangedAt = 0;
    int membersTab = 0;  // 0 All, 1 Admins
    int64_t searchExtra = 0;
    int64_t adminsExtra = 0;
    bool loading = false;
    std::string error;
    // Pending member operation (confirm modal, then request)
    enum class Op { None, Kick, Promote, Demote } op = Op::None;
    int64_t opUserId = 0;
    std::string opName;
    int64_t opExtra = 0;
    // Add members / invite link
    bool addOpen = false;
    char addSearch[128] = "";
    std::set<int64_t> addPicked;
    int64_t addExtra = 0;
    std::string inviteLink;
    int64_t inviteExtra = 0;
    // Shared media View all
    bool mediaOpen = false;
    // Block confirmation
    bool blockOpen = false;
    int64_t blockUserId = 0;
    std::string blockName;
    int64_t blockExtra = 0;
    // One-shot toast for main.cpp to show (then cleared).
    std::string toast;
};

void openMembers(State &st, int64_t chatId, bool adminsOnly = false);
void openAdd(State &st, int64_t chatId);
void openBlock(State &st, int64_t userId, const std::string &name);

// Route a TDLib frame for one of our @extras. Returns true when consumed.
bool applyResponse(State &st, data::Session &session, const Json &frame);

// Shared media entries for View all (the caller fills them like the
// panel's, without the inline cap).
struct MediaCell {
    int64_t messageId = 0;
    std::string kind;
    std::string title;
    int duration = 0;
    cui_texture thumb = 0;
};

// Draw the open dialogs (members, add, media View all, block). `mock`
// applies the change to the Session instead of sending requests.
// Returns a message id when a media cell was clicked (open the viewer).
int64_t drawDialogs(cui_ctx *ui, State &st, data::Session &session,
                    ApiWrap &api, bool mock, int &mediaTab,
                    const std::vector<MediaCell> &media, bool mediaLoading);

}  // namespace telim::inspector
