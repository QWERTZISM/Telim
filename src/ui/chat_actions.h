// Telim — chat-list actions (chat-list batch 1).
//
// Archive / unarchive, mark read / unread, clear history, delete chat,
// leave, delete for everyone, pin / unpin / pinned reorder and mute
// durations, for the dialogs row menu (menu::chatContextMenu).
//
// Behaviour reference: tdesktop `dialogs/` + `window/window_peer_menu`
// as observed in the running app (behaviour only — tdesktop is GPLv3,
// no code copied). Telim's shape, as everywhere in ui/:
//   * menu.h decides WHAT is offered (ChatActionRights);
//   * this module turns a chosen action into a PLAN — the list of TDLib
//     requests to send, one Step per request — and can apply the same
//     plan to the Session locally;
//   * main.cpp executes the plan: live through ApiWrap (the Session then
//     follows TDLib's updateChatPosition / updateChatIsMarkedAsUnread /
//     updateChatReadInbox / updateChatNotificationSettings echoes), and
//     in --mock mode through applyPlan(), so every action is visible
//     offline.
// Destructive actions never run from the menu: they open a Fluid
// confirmation (ConfirmState + drawConfirm) that names the chat and the
// exact scope, and only the confirmed state produces a plan.
//
// TDLib functions used (all present in td_api.tl, verified 16 Dec 2026):
// addChatToList, toggleChatIsMarkedAsUnread, viewMessages,
// readAllChatMentions, readAllChatReactions, readAllChatPollVotes,
// deleteChatHistory, deleteChat, leaveChat, toggleChatIsPinned,
// setPinnedChats, setChatNotificationSettings.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <cui/cui.h>

#include "data/model.h"
#include "ui/menu.h"

namespace telim::chat_actions {

// ------------------------------------------------------------- plan steps
enum class StepKind {
    AddToArchive,        // addChatToList chatListArchive
    AddToMain,           // addChatToList chatListMain
    SetMarkedUnread,     // toggleChatIsMarkedAsUnread (flag)
    ViewMessages,        // viewMessages [value] force_read
    ReadAllMentions,     // readAllChatMentions
    ReadAllReactions,    // readAllChatReactions
    ReadAllPollVotes,    // readAllChatPollVotes
    DeleteHistory,       // deleteChatHistory (flag = remove_from_chat_list,
                         //                    flag2 = revoke)
    DeleteChat,          // deleteChat
    LeaveChat,           // leaveChat
    TogglePinned,        // toggleChatIsPinned (flag = pinned, flag2 = archive)
    SetPinnedChats,      // setPinnedChats ids (flag2 = archive list)
    SetMute,             // setChatNotificationSettings; value = seconds
                         // (0 unmute, -1 forever)
};

struct Step {
    StepKind kind = StepKind::AddToMain;
    int64_t chatId = 0;
    bool flag = false;
    bool flag2 = false;
    int64_t value = 0;
    std::vector<int64_t> ids;
};

using Plan = std::vector<Step>;

// Plan for a non-destructive menu action (archive, unarchive, mark
// read/unread, pin, unpin, move up/down, unmute). Destructive actions
// and the mute picker return an empty plan — see confirmKindFor and
// planMute. Unknown chat -> empty plan.
Plan planMenuAction(const data::Session &session, int64_t chatId,
                    menu::MenuAction action);

// Plan for a picked mute duration (seconds: -1 forever, 0 unmute, > 0).
Plan planMute(int64_t chatId, int64_t seconds);

// Apply a plan to the Session (mock mode). `now` is unix seconds (mute
// expiry). Rows that leave every list are hidden via
// Chat::removedFromLists, exactly as TDLib's order-0 positions hide them
// live. Returns the number of steps applied.
int applyPlan(data::Session &session, const Plan &plan, int64_t now);

// Mock / safety net: unmute chats whose timed mute has run out (TDLib
// sends updateChatNotificationSettings for this live). Returns how many
// chats were unmuted.
int expireMutes(data::Session &session, int64_t now);

// One short past-tense line for the toast after a plan ran ("Chat
// archived", "Marked as unread", "Muted for 8 hours", …); "" when the
// action needs no toast.
std::string toastFor(menu::MenuAction action, const data::Chat &chat);

// ------------------------------------------------------------ pinned order
// Pinned chat ids of one list (Main when archive == false) in display
// order (pinned order desc, ties by id — the dialogs sort). Hidden
// (removedFromLists) chats are skipped.
std::vector<int64_t> pinnedOrder(const data::Session &session, bool archive);

// Move chatId by `delta` places (-1 up, +1 down) inside `order`.
// Returns false (order unchanged) when the chat is absent or already
// at that edge.
bool movePinned(std::vector<int64_t> &order, int64_t chatId, int delta);

// Menu context (Move up / Move down availability) for one chat.
menu::ChatMenuContext menuContextFor(const data::Session &session,
                                     const data::Chat &chat);

// ---------------------------------------------------------- confirmation
enum class ConfirmKind { None, ClearHistory, DeleteChat, Leave,
                         DeleteForEveryone };

// The menu row that opens each confirmation (kClearHistory,
// kDeleteChat, kLeaveChat, kDeleteForEveryone); None for any other.
ConfirmKind confirmKindFor(menu::MenuAction action);

struct ConfirmState {
    bool open = false;
    ConfirmKind kind = ConfirmKind::None;
    int64_t chatId = 0;
    bool revokeOffered = false;  // the "also delete for …" checkbox shows
    bool revoke = false;         // its value (starts unchecked)
};

// Open a confirmation for `chat`. Returns a closed state when the kind
// is not allowed for this chat by menu::chatActionRights (so a stale or
// forged action can never reach TDLib).
ConfirmState openConfirm(const data::Chat &chat, ConfirmKind kind);

struct ConfirmText {
    std::string title;          // "Delete chat with Alice?"
    std::string body;           // the exact consequence
    std::string confirmLabel;   // "Delete chat"
    std::string checkboxLabel;  // "Also delete for Alice" ("" = none)
};
ConfirmText confirmText(const ConfirmState &state, const data::Chat &chat);

// Plan for a confirmed state:
//   ClearHistory      -> deleteChatHistory(remove=false, revoke)
//   DeleteChat        -> deleteChatHistory(remove=true,  revoke)
//   Leave             -> leaveChat (+ deleteChatHistory(remove=true,
//                        revoke=false) when TDLib allows deleting the
//                        history for self — basic groups, which stay in
//                        the list after leaving otherwise)
//   DeleteForEveryone -> deleteChat
// revoke is forced false unless the checkbox was offered.
Plan planConfirmed(const data::Chat &chat, const ConfirmState &state);

// Draw the confirmation (Fluid modal: title, body, optional checkbox,
// Cancel + destructive button). Returns 1 on confirm (state closes),
// -1 on cancel / Esc / scrim (state closes), 0 while open. A missing
// chat closes the dialog (-1).
int drawConfirm(cui_ctx *ui, ConfirmState &state, const data::Chat *chat);

}  // namespace telim::chat_actions
