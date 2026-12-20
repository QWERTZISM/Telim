// Telim — context menus (menu/ tranche).
//
// A generic popup-menu model plus the specific builders for the chat and
// message context menus and the composer's send-options menu.
//
// Behaviour reference: tdesktop `Telegram/SourceFiles/menu/` as
// documented in ~/workspace/analysis/tdesktop-review/menu.md (own words;
// no tdesktop code copied, tdesktop is GPLv3). Two things that note
// establishes and this module follows:
//   * menu/ itself owns no standalone menu: the big message/chat context
//     menus are assembled by callers (history/, dialogs/) from small
//     building blocks. Telim follows the same shape — the builders here
//     return a Menu; main.cpp (the caller) renders it and executes the
//     chosen action. This module NEVER calls ApiWrap itself.
//   * The send menu is data-driven by its Details (menu_send.cpp
//     FillSendMenu): rows appear/disappear with the send type. The
//     Telim send-options builder takes the same kind of flags.
//
// TDLib facts verified by grep against td_api.tl (16 Dec 2026):
//   * Archiving is `addChatToList chat_id chat_list:chatListArchive`
//     and unarchiving the same call with chatListMain (TDLib removes
//     the chat from the other list itself). An earlier note here said
//     TDLib had no archive function because it looked for
//     toggleChatIsArchived / setChatPosition; that was wrong — the
//     Archive / Unarchive rows are live now (chat-list batch 1).
//   * Mark as unread is toggleChatIsMarkedAsUnread; clear history and
//     delete chat are deleteChatHistory (remove_from_chat_list, revoke);
//     deleting a group/channel for everyone is deleteChat; leaving is
//     leaveChat; pinned order is setPinnedChats.
//   * Silent send / send-when-online / scheduling are messageSendOptions
//     fields (disableNotification, messageSchedulingStateSendWhenOnline,
//     messageSchedulingStateSendAtDate — td_api.tl:6876-6879, 14036).
//     The SCHEDULE action opens the schedule-date picker (completion
//     tranche): choosing it never schedules without a picked date.

#pragma once

#include <cui/cui.h>

#include <string>
#include <vector>

#include "data/model.h"

namespace telim::menu {

// Actions returned by the builders / drawMenu. The int value is what
// goes into MenuItem::action and what drawMenu() returns (0 = none /
// dismissed). Keep the values stable: main.cpp switches on them.
enum class MenuAction {
    kNone = 0,
    kReply = 1,
    kForward = 2,
    kCopy = 3,
    kEdit = 4,
    kDelete = 5,
    kReact = 6,
    kMute = 7,
    kUnmute = 8,
    kMarkRead = 9,
    kPin = 10,
    kUnpin = 11,
    kArchive = 12,
    kSendSilent = 13,
    kSchedule = 14,       // NOT YET IMPLEMENTED — see sendActionNote()
    kSendWhenOnline = 15,
    kMuteForever = 16,
    kMute1Hour = 17,
    kMute8Hours = 18,
    kMute2Days = 19,
    kMuteCustom = 20,     // opens the custom-mute picker (completion)
    kUnmuteAction = 21,   // alias-safe unmute from the mute submenu
    kPinMessage = 22,     // pin one message (pin confirm box)
    kCloseSecretChat = 23,  // closeSecretChat (td_api.tl:17132)
    kUnpinMessage = 24,     // unpin one message (boxes-A: shown when
                            // the message is already pinned)
    kReportMessage = 25,    // report one message (boxes-A report box)
    kTranslate = 26,  // translate one message (translate box, Boxes B)
    kUnpinAllMessages = 27,  // unpin all (boxes tail-A, pinned msg menu)
    kReportPhoto = 28,       // report chat photo (boxes tail-A, chat menu)
    // Chat-list batch 1 (addChatToList, toggleChatIsMarkedAsUnread,
    // deleteChatHistory, deleteChat, leaveChat, setPinnedChats).
    kUnarchive = 29,
    kMarkUnread = 30,
    kClearHistory = 31,      // opens the clear-history confirmation
    kDeleteChat = 32,        // opens the delete-chat confirmation
    kLeaveChat = 33,         // opens the leave confirmation
    kDeleteForEveryone = 34, // owner: delete the group/channel (confirm)
    kMovePinnedUp = 35,      // pinned order: one place up (setPinnedChats)
    kMovePinnedDown = 36,    // pinned order: one place down
    // History batch 2.
    kCopyLink = 37,          // getMessageLink (supergroups / channels)
    kSelect = 38,            // enter multi-select with this message
    // Batch 5
    kViewReplies = 39,       // open the message's comments / reply thread
    kRetractVote = 40,       // setPollAnswer with no options
    kStopPoll = 41,          // stopPoll (confirm)
    kPollResults = 42,       // getPollVoters dialog
    // Batch 13: Premium / Stars / payments.
    kPayInvoice = 43,        // invoice message -> checkout
    kViewReceipt = 44,       // paid invoice -> getPaymentReceipt
    kSendStars = 45,         // paid reaction on a channel post
    kUnlockPaidMedia = 46,   // paid media -> Stars checkout
    kGiveawayInfo = 47,      // giveaway message -> getGiveawayInfo
    kUseGiftCode = 48,       // premium gift code message
    kBoosts = 49,            // chat menu: boost status / boost
};

// What the chat menu may offer for one chat, from its type and the
// TDLib capability flags (chat.can_be_deleted_only_for_self /
// can_be_deleted_for_all_users). Unavailable actions are omitted from
// the menu, never shown as disabled buttons that would fail.
//   * Private chats, bots, secret chats, Saved Messages: clear history
//     and delete chat (deleteChatHistory). "Also delete for <name>" is
//     offered only when can_be_deleted_for_all_users is set and the chat
//     is a real two-person chat (not Saved Messages, not secret).
//   * Groups: leave (leaveChat); clear history only when TDLib says the
//     history can be deleted for self (basic groups); delete for
//     everyone (deleteChat) only for the owner, i.e. when
//     can_be_deleted_for_all_users is set.
//   * Channels: leave; delete for everyone for the owner; no clear
//     history (channels have no per-user history to clear).
//   * Archive: every chat but Saved Messages (TDLib refuses to archive
//     the self chat). Mark read/unread: every chat.
// When TDLib sent neither capability flag (mock data, or an older chat
// object), private chats still get delete-for-self, because
// deleteChatHistory(revoke=false) is always allowed there.
struct ChatActionRights {
    bool canArchive = false;      // shows Archive (chat in Main)
    bool canUnarchive = false;    // shows Unarchive (chat in Archive)
    bool canMarkRead = false;     // something unread, or marked unread
    bool canMarkUnread = false;   // nothing unread and not marked
    bool canClearHistory = false;
    bool canDeleteChat = false;   // private-type chats
    bool canRevoke = false;       // "also delete for <name>" checkbox
    bool canLeave = false;        // groups and channels
    bool canDeleteForEveryone = false;  // owner: deleteChat
};
ChatActionRights chatActionRights(const data::Chat &chat);
// True when any of the four unread counters is set or the chat is
// marked as unread (the row shows a badge / dot).
bool chatHasUnread(const data::Chat &chat);

// Position context for the pinned-order rows, computed by the caller
// from the visible pinned list (menu.h stays Session-free).
struct ChatMenuContext {
    bool canMovePinnedUp = false;
    bool canMovePinnedDown = false;
};

struct MenuItem {
    std::string label;
    const char *icon = nullptr;  // CUI_ICON_* glyph, or nullptr
    // Fluid pack icon id (e.g. "pin"), or nullptr. When set and the pack
    // texture exists, the menu row renders the raster icon in the icon
    // slot; `icon` above stays the fallback (disabled rows and missing
    // art always render the glyph). See renderMenuItems() in menu.cpp.
    const char *packIcon = nullptr;
    bool enabled = true;
    bool destructive = false;
    const char *shortcut = nullptr;
    int action = 0;  // a MenuAction value; 0 = no action (separator rows use an empty label)
};

struct Menu {
    std::vector<MenuItem> items;
};

// --- pure builders (no CUI) --------------------------------------------
// Chat context menu (dialogs row right-click), in this order:
//   Mute… (opens the duration picker: 1h / 8h / 2d / 1w / forever /
//   custom) or Unmute; Mark as read or Mark as unread; Pin / Unpin and,
//   for a pinned chat, Move up / Move down (from `ctx`); Archive or
//   Unarchive; Report photo (when reportable); then the destructive
//   group: Clear history…, Delete chat…, Leave group/channel…, Delete
//   group/channel for everyone…, Close secret chat — each only when
//   chatActionRights() allows it. Every destructive row opens a
//   confirmation; nothing is deleted from the menu itself.
Menu chatContextMenu(const data::Chat &chat, const ChatMenuContext &ctx);
Menu chatContextMenu(const data::Chat &chat);  // ctx = {} (no move rows)

// Message context menu: Reply, Forward, Copy text, Edit (only when
// `mine` — the item is omitted, not disabled, for others' messages),
// Delete (destructive; the caller decides revoke/self-vs-all from the
// chat type — admin rules for deleting others' messages are NOT modelled
// here, see the comment on the item), React.
Menu messageContextMenu(const data::Message &msg, bool mine);
// Batch 2: the same menu plus "Select" (multi-select mode) and, when
// `canCopyLink` (supergroup / channel), "Copy message link".
Menu messageContextMenu(const data::Message &msg, bool mine,
                        bool canCopyLink);
// Batch 5 items (also added by the 3-argument form): "View comments" /
// "View replies" when the message has a thread, and for polls "Retract
// vote" (voted, open, not a quiz), "View results" (public poll with
// votes) and "Stop poll" (own open poll).

// Mute submenu (menu/menu_mute.cpp:323-371): mute-forever toggle, preset
// durations (default 8 hours, kMuteDurSecondsDefault = 8 * 3600), and a
// Custom row that opens the duration picker (completion tranche).
Menu muteDurationMenu(bool muted);

// Composers' send-options menu (menu/menu_send.cpp FillSendMenu, rows
// 1-3 of menu.md §3): Send silently, Schedule message, Send when
// online. Rows are only enabled when the corresponding capability flag
// is set. Choosing kSchedule opens the schedule-date picker in the
// caller (completion tranche); it never schedules without a date.
Menu sendOptionsMenu(bool canSchedule, bool canSendWhenOnline);

// --- helpers ------------------------------------------------------------
// Seconds for a mute action: -1 = forever, 0 = unmute, -2 = needs the
// duration picker (kMuteCustom), otherwise the preset duration.
int64_t muteActionSeconds(MenuAction action);

// Human-readable reason an item is disabled, or nullptr when the action
// is not a known-disabled one. Used by main.cpp for the toast shown when
// a disabled row is explained to the user (CUI cannot be clicked on a
// disabled row, so the reason is surfaced by the caller, not here).
const char *disabledReason(const Menu &menu, MenuAction action);

// Note for a send action that is not really available yet, or nullptr.
// All three send-options rows are implemented now (completion tranche:
// silent send, schedule picker, send-when-online), so this always
// returns nullptr — kept for callers that probe it.
const char *sendActionNote(MenuAction action);

// --- rendering ----------------------------------------------------------
// Render `menu` as a CUI context menu anchored to the previous component
// (cui_context_menu_begin: opens on right-click over it). Call once per
// frame while the menu should be available; returns the chosen action id
// (a MenuAction value) or 0 when nothing was chosen / the menu was
// dismissed. An item with an empty label renders as a separator.
// Disabled items are shown disabled; destructive items use the danger
// style. This function never executes an action.
int drawMenu(cui_ctx *ui, const char *id, const Menu &menu);

// Same menu, rendered as a CUI popover the caller opens itself with
// cui_popover_open(). For anchors that are NOT hoverable — CUI chat
// bubbles carry no CUI_NF_INTERACTIVE, so cui_context_menu_begin can
// never open on a bubble: history/ hit-tests the message's rect
// (cui_get_rect) against the mouse and opens this popover on
// right-click instead. Call once per frame, same id as the open call.
int drawPopoverMenu(cui_ctx *ui, const char *id, const Menu &menu);
// Batch 2: a context menu that opens at the pointer on right click over
// the previous component (cui_context_menu_begin). Returns the chosen
// MenuAction or 0.
int drawContextMenu(cui_ctx *ui, const char *id, const Menu &menu);

}  // namespace telim::menu
