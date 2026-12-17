// Telim — groups and channels administration, screens (batch 6).
//
// Settings-style list screens in a right-hand sheet over the inspector
// (Fluid DESIGN_SYSTEM "Inspector": members/permissions; COMPONENT_
// ACTIONS "Inspector": edit info calls the permitted edit flow;
// "Dialogs": new group/channel, edit, confirmation). Each screen pushes
// onto a stack with a Back button; destructive actions open a confirm
// modal naming what they affect; every request reports pending /
// success / failure (toast) and reloads what it changed.
//
// Logic, parsing and request shapes live in admin.h (unit-tested);
// this file only draws and routes.

#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include <cui/cui.h>

#include "apiwrap/api_wrap.h"
#include "data/model.h"
#include "json.h"
#include "ui/admin.h"

namespace telim::admin {

enum class Screen {
    Edit, ChatType, Permissions, Reactions, Linked, Admins, AdminEdit,
    Removed, Restricted, RestrictEdit, Links, LinkEdit, LinkMembers,
    Requests, Log,
};
const char *screenTitle(Screen s, bool channel);

// What a request in flight was for.
enum class Purpose {
    Chat, Supergroup, FullInfo, Admins, Removed, Restricted, Links,
    RevokedLinks, LinkMembers, Requests, Log, Create, Check, CheckLink,
    Join, LinkSaved, Revoked, Discussion, Op,
};
struct InFlight {
    Purpose purpose = Purpose::Op;
    int64_t chatId = 0;
    std::string label;  // ops: "save the changes" (for the error toast)
    std::string link;
};

struct View {
    // ---- manage sheet
    bool open = false;
    int64_t chatId = 0;
    std::vector<Screen> stack;
    std::map<int64_t, MockWorld> data;  // per chat (live fills it too)
    ChatSettings edit;                  // working copy on the Edit screen
    char titleBuf[kTitleMax * 4 + 1] = "";
    char descBuf[kDescriptionMax * 4 + 1] = "";
    char userBuf[kUsernameMax + 1] = "";
    char photoBuf[512] = "";
    bool wantPublic = false;           // Type screen choice
    std::string usernameStatus;        // server check result
    std::string lastCheckedUsername;
    double usernameEditedAt = 0;
    bool loading = false;
    std::string error;
    // Admin editor
    AdminEntry adminDraft;
    bool adminDraftNew = false;
    char adminTitle[kAdminTitleMax * 4 + 1] = "";
    char memberSearch[128] = "";
    bool pickingAdmin = false;  // choose a member to promote
    // Restriction editor
    RestrictedEntry restrictDraft;
    int restrictDuration = 4;   // index into restrictDurations()
    bool pickingRestrict = false;
    // Invite link editor
    InviteLink linkDraft;
    bool linkDraftNew = false;
    char linkName[kLinkNameMax * 4 + 1] = "";
    int expiryIndex = 3;        // expiryPresets(): Never
    int limitIndex = 3;         // usageLimitPresets(): No limit
    std::string linkMembersOf;  // the link whose members are listed
    // Join requests
    char requestSearch[128] = "";
    // Admin log
    char logSearch[128] = "";
    bool logFiltersOpen = false;
    LogFilter logFilter;
    // Linked chat picker (live: getSuitableDiscussionChats)
    std::vector<int64_t> discussionCandidates;
    // Confirm modal
    Confirm confirm = Confirm::None;
    std::string confirmSubject;
    int confirmCount = 0;
    int64_t confirmUserId = 0;
    std::string confirmLink;

    // ---- create group / channel
    bool createOpen = false;
    int createStep = 0;  // 0 members (groups), 1 details
    CreateDraft create;
    char createTitle[kTitleMax * 4 + 1] = "";
    char createDesc[kDescriptionMax * 4 + 1] = "";
    char createUser[kUsernameMax + 1] = "";
    char createPhoto[512] = "";
    char createSearch[128] = "";
    std::string createError;
    bool creating = false;
    CreateDraft createdDraft;  // follow-ups once the chat id arrives
    std::vector<Json> followUps;
    int64_t followChatId = 0;

    // ---- join by link
    bool joinOpen = false;
    char joinBuf[256] = "";
    std::string joinLink;
    bool previewLoaded = false;
    LinkPreview preview;
    std::string joinError;
    bool joining = false;

    // ---- pending join requests (bar in history)
    std::map<int64_t, Pending> pending;

    std::map<int64_t, InFlight> inflight;
    std::string toast;           // one-shot, the caller shows it
    int64_t openChatId = 0;      // one-shot: a created / joined chat
};

// The viewer may open the manage sheet: groups and channels where the
// viewer is the owner or an admin (Chat::memberStatus 3 / 2).
bool canManage(const data::Chat &chat);

void openManage(View &v, const data::Chat &chat, data::Session &session, ApiWrap &api,
                bool mock, Screen start = Screen::Edit);
void openCreate(View &v, ChatKind kind);
// Join by link: `link` may be empty (the box asks for one).
void openJoin(View &v, const std::string &link, data::Session &session, ApiWrap &api,
              bool mock);
// Mock: seed pending join requests for the bar.
void seedMockPending(View &v, const data::Session &session, int64_t chatId);

// Route a TDLib frame: answers to our requests are consumed (true);
// updateChatPendingJoinRequests / updateNewChat are read, not consumed.
bool applyFrame(View &v, data::Session &session, const Json &frame);

// Draw the open sheet / create box / join box / confirm modals.
void draw(cui_ctx *ui, View &v, data::Session &session, ApiWrap &api, bool mock);

// The join-requests bar under the chat header (admins only). Returns
// true when clicked (the caller opens the Requests screen).
bool drawRequestsBar(cui_ctx *ui, View &v, const data::Chat &chat,
                     const data::Session &session);
int pendingCount(const View &v, int64_t chatId);

}  // namespace telim::admin
