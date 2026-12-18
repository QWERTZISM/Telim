// Telim — scheduled messages, the pinned-messages list and reply
// threads / comments (batch 5).
//
// Behaviour reference: tdesktop `history/view/history_view_scheduled_
// section`, `history_view_pinned_section`, `history_view_replies_
// section` as documented behaviour only (tdesktop is GPLv3, no code
// copied). Fluid (COMPONENT_ACTIONS "Chat header": the pinned strip
// jumps to the message or opens the pinned list; "History": context
// menu actions where allowed; Dialogs use the shared tokens, empty /
// loading / error states and confirmations with explicit scope).
//
// TDLib (td_api.tl master, checked 18 Dec 2026):
//   getChatScheduledMessages chat_id = Messages
//   editMessageSchedulingState chat_id message_id scheduling_state = Ok
//       (scheduling_state null = send the message now)
//   messageSchedulingStateSendAtDate send_date repeat_period
//   messageSchedulingStateSendWhenOnline
//   editMessageText chat_id message_id reply_markup
//       input_message_content = Message           (works on scheduled)
//   deleteMessages chat_id message_ids revoke = Ok
//   updateChatHasScheduledMessages chat_id has_scheduled_messages
//   searchChatMessages ... filter:searchMessagesFilterPinned
//   unpinChatMessage chat_id message_id = Ok
//   unpinAllChatMessages chat_id = Ok
//   getMessageThread chat_id message_id = MessageThreadInfo
//       messageThreadInfo chat_id message_thread_id reply_info
//       unread_message_count messages draft_message
//   getMessageThreadHistory chat_id message_id from_message_id offset
//       limit = Messages
//   sendMessage chat_id topic_id:messageTopicThread(message_thread_id)

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <cui/cui.h>

#include "apiwrap/api_wrap.h"
#include "data/model.h"
#include "json.h"
#include "ui/completion.h"
#include "ui/history.h"

namespace telim::sections {

// ------------------------------------------------------------ requests
Json scheduledMessagesRequest(int64_t chatId);
// send now: scheduling_state null.
Json sendNowRequest(int64_t chatId, int64_t messageId);
Json rescheduleRequest(int64_t chatId, int64_t messageId, int32_t date,
                       bool whenOnline = false);
Json deleteMessagesRequest(int64_t chatId, const std::vector<int64_t> &ids);
Json editTextRequest(int64_t chatId, int64_t messageId, const std::string &text);
Json pinnedListRequest(int64_t chatId, int64_t fromMessageId, int limit);
Json unpinRequest(int64_t chatId, int64_t messageId);
Json unpinAllRequest(int64_t chatId);
Json messageThreadRequest(int64_t chatId, int64_t messageId);
Json threadHistoryRequest(int64_t chatId, int64_t messageId,
                          int64_t fromMessageId, int limit);
// Batch 7: topic histories.
Json forumTopicHistoryRequest(int64_t chatId, int32_t forumTopicId,
                              int64_t fromMessageId, int limit);
Json savedTopicHistoryRequest(int64_t savedTopicId, int64_t fromMessageId, int limit);
// searchSavedMessages (tag filter; topic 0 = all Saved Messages).
Json searchSavedRequest(int64_t savedTopicId, const Json &tag, const std::string &query,
                        int64_t fromMessageId, int limit);
// The page request the open thread needs next (any mode).
struct Thread;
Json threadPageRequest(const Thread &t, int64_t fromMessageId, int limit);

// --------------------------------------------------------- scheduled
// "Today at 18:00" / "Tomorrow at 09:00" / "Mon, 22 Dec at 09:00" /
// "When online" for one scheduled message (local time).
std::string scheduledWhen(const data::Message &m, int64_t now);
// Day header for grouping the list ("Today", "Tomorrow", "22 December",
// "When online").
std::string scheduledDayLabel(const data::Message &m, int64_t now);
// Preview text of a scheduled / pinned row (media and polls get their
// label; no newlines).
std::string previewText(const data::Message &m);

// ------------------------------------------------------------- thread
struct Thread {
    bool open = false;
    int64_t sourceChatId = 0;     // chat the entry was clicked in
    int64_t sourceMessageId = 0;  // post / message the thread hangs on
    int64_t chatId = 0;           // discussion chat (comments) or the chat
    int64_t threadId = 0;         // message_thread_id
    bool comments = false;        // channel comments vs group replies
    data::Message root;           // the post / root message
    bool hasRoot = false;
    std::vector<data::Message> messages;  // oldest first, root excluded
    int replyCount = 0;
    bool loading = false;
    bool atStart = false;  // the oldest reply is loaded
    std::string error;
    int64_t infoExtra = 0;
    int64_t historyExtra = 0;
    char draft[4097] = "";
    // Batch 7: the same view shows a forum topic (forumTopicId; sends
    // with messageTopicForum, pages with getForumTopicHistory) or a
    // Saved Messages topic (savedTopicId; read-only, pages with
    // getSavedMessagesTopicHistory, or searchSavedMessages when a tag
    // filter is set). `title` / `subtitle` replace "Replies".
    int32_t forumTopicId = 0;
    int64_t savedTopicId = 0;
    bool savedMode = false;      // a Saved Messages topic / tag view
    Json savedTag;               // ReactionType filter (null = none)
    std::string title;
    std::string subtitle;
    bool closed = false;         // closed forum topic
    bool canSendClosed = false;  // admins / the creator may still post
    bool readOnly = false;
    // The list view state (a history::HistoryState of its own, so the
    // chat's scroll position is untouched while the thread is open).
    history::HistoryState view;
};
// Title for the thread header: "Comments" / "Replies" with the count.
std::string threadTitle(const Thread &t);
// messageThreadInfo: fills chatId / threadId / root / reply count and
// the messages it carries.
void applyThreadInfo(Thread &t, data::Session &session, const Json &info);
// A Messages page (newest first, as TDLib returns it): merged oldest
// first, the root dropped, duplicates ignored. An empty page marks the
// start.
void applyThreadHistory(Thread &t, data::Session &session, const Json &messages);
// A live message (updateNewMessage): appended when it belongs to the
// open thread. Returns true when appended.
bool observeThreadMessage(Thread &t, data::Session &session, const Json &message);
// The synthetic chat the thread list is drawn from.
data::Chat threadChat(const Thread &t, const data::Session &session);

// --------------------------------------------------------------- state
struct State {
    // Scheduled messages section
    bool scheduledOpen = false;
    int64_t scheduledChatId = 0;
    int64_t scheduledExtra = 0;
    bool scheduledLoading = false;
    std::string scheduledError;
    int64_t editId = 0;            // scheduled message being edited
    char editBuf[4097] = "";
    int64_t deleteId = 0;          // delete confirmation
    completion::SchedulePickerState reschedule;  // picker for one message
    int64_t rescheduleId = 0;
    // Pinned messages section
    bool pinnedOpen = false;
    int64_t pinnedChatId = 0;
    int64_t pinnedExtra = 0;
    bool pinnedLoading = false;
    std::string pinnedError;
    std::vector<data::Message> pinned;  // newest first
    int64_t unpinId = 0;           // unpin one (confirm)
    bool unpinAllOpen = false;     // unpin all (confirm)
    // Thread / comments view
    Thread thread;
    // Requests in flight that only need an ok/error (@extra -> label)
    std::vector<std::pair<int64_t, std::string>> ops;
    // One-shot toast for the caller (then cleared).
    std::string toast;
};

void openScheduled(State &st, int64_t chatId, data::Session &session,
                   ApiWrap &api, bool mock);
void openPinned(State &st, int64_t chatId, data::Session &session,
                ApiWrap &api, bool mock);
// Open the thread of `messageId` in `chatId` (live: getMessageThread,
// then the history; mock: built from the Session's mock replies).
void openThread(State &st, int64_t chatId, int64_t messageId,
                data::Session &session, ApiWrap &api, bool mock);
void closeThread(State &st);

// Route a TDLib frame: responses to our @extras are consumed (true);
// updates the views observe (new thread messages, scheduled changes)
// are read and not consumed (false).
bool applyFrame(State &st, data::Session &session, const Json &frame);

// What a section asks the caller to do this frame.
struct Result {
    int64_t jumpToMessageId = 0;    // pinned row clicked: jump in the chat
    bool unpinnedAll = false;       // the bar must clear
    std::vector<int64_t> unpinned;  // ids the bar must drop
    history::HistoryAction threadAction;  // from the thread list
};
// Draw the scheduled and pinned sections (dialogs). `mock` applies
// changes to the Session instead of sending requests.
Result drawSections(cui_ctx *ui, State &st, data::Session &session,
                    ApiWrap &api, bool mock);
// Draw the open thread in the chat column (header with Back, the
// messages, a composer). Returns its actions; Back closes the thread.
Result drawThread(cui_ctx *ui, State &st, data::Session &session,
                  ApiWrap &api, bool mock, bool dark);

// Mock helpers (debug hooks): seed a chat's scheduled list / a
// thread's replies without a server.
void seedMockScheduled(data::Session &session, int64_t chatId, int64_t now);
std::vector<data::Message> mockThreadReplies(int64_t chatId, int64_t rootId,
                                             int count, int64_t now,
                                             const std::vector<int64_t> &senders);

}  // namespace telim::sections
