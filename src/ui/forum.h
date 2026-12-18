// Telim — forum topics and Saved Messages topics (batch 7).
//
// Forum supergroups show a topic list in place of the chat history;
// a topic opens in the batch 5 thread view (sections::Thread with
// forumTopicId) and sends with topic_id messageTopicForum. Topic
// management: create, edit, close / reopen, pin / unpin and reorder
// pinned, delete (confirmed), hide / show General. Saved Messages are
// shown as sub-chats by source chat (savedMessagesTopic), each opening
// read-only in the same view, with pin and delete-history; saved
// message tags (savedMessagesTag) filter and get labels.
//
// Behaviour reference: tdesktop `dialogs/dialogs_forum_topic`,
// `data/data_forum_topic`, `boxes/peers/edit_forum_topic_box`,
// `info/saved/info_saved_sublists_widget`, `data/data_saved_sublist`
// as documented behaviour only (tdesktop is GPLv3, no code copied).
// Fluid (COMPONENT_ACTIONS "Chat row": click opens, context menu
// pin/mute/archive/delete; "Dialogs": confirmation with explicit
// scope; every mutation has pending/success/failure).
//
// This file is the logic half (parsing, ordering, labels, validation,
// request shapes, mock data; no drawing). forum_view.cpp draws.
// Unit-tested by tests/test_forum_topics.cpp.
//
// TDLib (td_api.tl master, checked 18 Dec 2026):
//   getForumTopics chat_id query icon_custom_emoji_id exclude_open
//       exclude_closed offset_date offset_message_id
//       offset_forum_topic_id limit = ForumTopics
//   forumTopics total_count topics next_offset_date
//       next_offset_message_id next_offset_forum_topic_id
//   forumTopic info last_message order is_pinned unread_count
//       last_read_inbox_message_id last_read_outbox_message_id
//       unread_mention_count unread_reaction_count ... draft_message
//   forumTopicInfo chat_id forum_topic_id name icon creation_date
//       creator_id is_general is_outgoing is_closed is_hidden
//       is_name_implicit
//   forumTopicIcon color:int32 custom_emoji_id:int64
//   createForumTopic chat_id name is_name_implicit icon = ForumTopicInfo
//   editForumTopic chat_id forum_topic_id name edit_icon_custom_emoji
//       icon_custom_emoji_id = Ok   (the colour can't change after
//       creation; only the custom emoji can)
//   toggleForumTopicIsClosed chat_id forum_topic_id is_closed
//   toggleGeneralForumTopicIsHidden chat_id is_hidden
//   toggleForumTopicIsPinned chat_id forum_topic_id is_pinned
//   setPinnedForumTopics chat_id forum_topic_ids
//   deleteForumTopic chat_id forum_topic_id
//   getForumTopicHistory chat_id forum_topic_id from_message_id offset limit
//   updateForumTopicInfo info; updateForumTopic chat_id forum_topic_id
//       is_pinned last_read_inbox_message_id ... unread_mention_count
//   toggleSupergroupIsForum supergroup_id is_forum has_forum_tabs
//       has_forum_sidebar
//   loadSavedMessagesTopics limit = Ok (topics arrive as
//       updateSavedMessagesTopic topic:savedMessagesTopic)
//   savedMessagesTopic id type is_pinned order last_message draft_message
//       type: savedMessagesTopicTypeMyNotes | AuthorHidden |
//             SavedFromChat chat_id
//   getSavedMessagesTopicHistory saved_messages_topic_id from_message_id
//       offset limit = Messages
//   toggleSavedMessagesTopicIsPinned saved_messages_topic_id is_pinned
//   setPinnedSavedMessagesTopics saved_messages_topic_ids
//   deleteSavedMessagesTopicHistory saved_messages_topic_id
//   getSavedMessagesTags saved_messages_topic_id = SavedMessagesTags
//   savedMessagesTag tag:ReactionType label count
//   setSavedMessagesTagLabel tag label
//   searchSavedMessages saved_messages_topic_id tag query from_message_id
//       offset limit = FoundChatMessages
//   updateSavedMessagesTags saved_messages_topic_id tags

#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "data/model.h"
#include "json.h"

namespace telim::forum {

constexpr int kTopicNameMax = 128;
constexpr int kTagLabelMax = 12;
constexpr int kTopicsPage = 50;
constexpr int kPinnedSavedMax = 5;  // non-Premium pinned Saved topics

// ------------------------------------------------------------ icons
// The six colours Telegram offers for a new topic icon (RGB).
const std::vector<uint32_t> &iconColors();
// Index of `rgb` in iconColors(), or 0 when it is not one of them.
int colorIndex(uint32_t rgb);
// The fallback glyph drawn in the coloured circle: the first UTF-8
// character of the name, upper-cased when ASCII ("#" for General).
std::string iconLetter(const std::string &name, bool general);

// ----------------------------------------------------------- topics
struct Topic {
    int32_t id = 0;
    int64_t chatId = 0;
    std::string name;
    uint32_t color = 0x6FB9F0;
    int64_t customEmojiId = 0;  // drawn as the letter fallback
    bool isGeneral = false;
    bool isClosed = false;
    bool isHidden = false;      // General only
    bool isPinned = false;
    bool isOutgoing = false;    // created by the viewer
    int64_t order = 0;
    int64_t creationDate = 0;
    int64_t creatorId = 0;
    int unread = 0;
    int unreadMentions = 0;
    int unreadReactions = 0;
    int64_t lastMessageId = 0;
    int64_t lastDate = 0;
    std::string lastText;
    std::string lastSender;     // "" for own / service messages
    bool lastMine = false;
};
// forumTopicInfo -> the info fields of `t` (name, icon, flags).
void applyInfo(Topic &t, const Json &info);
// forumTopic -> Topic (info, order, pin, counters, last message).
Topic parseTopic(const Json &forumTopic, data::Session &session);

struct TopicList {
    int64_t chatId = 0;
    std::vector<Topic> topics;   // sorted: see sortTopics
    std::vector<int32_t> pinnedOrder;  // the server's pinned order
    int total = 0;
    int32_t nextOffsetDate = 0;
    int64_t nextOffsetMessageId = 0;
    int32_t nextOffsetTopicId = 0;
    bool loaded = false;   // the first page arrived
    bool atEnd = false;    // no more pages
    bool loading = false;
    std::string error;
};
// Merge one forumTopics page: new topics added, known ones replaced,
// offsets advanced; an empty page or one with no next offset ends.
void mergePage(TopicList &l, const Json &forumTopics, data::Session &session);
// Pinned first (in pinnedOrder, else by order), then by order desc
// (TDLib's order follows the last message), ties by id desc.
void sortTopics(TopicList &l);
// Topics to draw: hidden General is left out unless `showHidden`;
// `query` filters by name (case-insensitive ASCII).
std::vector<const Topic *> visibleTopics(const TopicList &l, const std::string &query,
                                         bool showHidden);
const Topic *findTopic(const TopicList &l, int32_t id);
Topic *findTopic(TopicList &l, int32_t id);
// updateForumTopicInfo / updateForumTopic / updateNewMessage for a
// topic of this chat. Returns true when the list changed.
bool applyUpdate(TopicList &l, const Json &update, data::Session &session);
// Pinned ids in display order.
std::vector<int32_t> pinnedIds(const TopicList &l);
// Move a pinned topic by `delta` (-1 up, +1 down) and return the new
// pinned order (unchanged when it can't move).
std::vector<int32_t> movePinned(const TopicList &l, int32_t id, int delta);
// Apply a pinned order locally (setPinnedForumTopics answer / mock).
void applyPinnedOrder(TopicList &l, const std::vector<int32_t> &ids);
// "Alex: Count me in" / "You: …" / "No messages yet" for the row.
std::string topicPreview(const Topic &t);
// "14:05" today, "Mon" this week, "12 Dec" earlier ("" for 0).
std::string shortTime(int64_t date, int64_t now);
// Header subtitle: "12 topics".
std::string topicsCountLabel(int total);

// ------------------------------------------------------------ rights
struct Rights {
    bool manage = false;  // owner, or admin with can_manage_topics
    bool create = false;  // manage, or chat permissions can_create_topics
};
// From the Chat (memberStatus 3 owner / 2 admin; can_create_topics).
Rights rightsFor(const data::Chat &chat);
bool canEdit(const Rights &r, const Topic &t);       // manage or own topic
bool canSend(const Rights &r, const Topic &t);       // open, or may edit
bool canDelete(const Rights &r, const Topic &t);     // not General
// One row of the topic context menu.
enum class TopicAction {
    None, Open, Pin, Unpin, MoveUp, MoveDown, Edit, Close, Reopen,
    HideGeneral, ShowGeneral, Delete,
};
struct MenuRow {
    std::string label;
    TopicAction action = TopicAction::None;
    bool danger = false;
};
// In order: Open; Pin/Unpin (+ Move up/down for pinned, manage only);
// Edit; Close/Reopen (not General); Hide/Show General (General); then
// Delete… (danger, confirmed). Only what `r` allows.
std::vector<MenuRow> topicMenu(const TopicList &l, const Topic &t, const Rights &r);

// ------------------------------------------------------------- drafts
struct TopicDraft {
    std::string name;
    int colorIndex = 0;
    int64_t customEmojiId = 0;
};
// "" when the name can be used, else what to fix.
std::string nameError(const std::string &name);
// Trimmed name.
std::string cleanName(const std::string &name);

// ----------------------------------------------------------- requests
Json topicsRequest(int64_t chatId, const std::string &query, int32_t offsetDate,
                   int64_t offsetMessageId, int32_t offsetTopicId, int limit = kTopicsPage);
// The next page for a list (its offsets).
Json nextPageRequest(const TopicList &l, int limit = kTopicsPage);
Json createTopicRequest(int64_t chatId, const std::string &name, uint32_t color,
                        int64_t customEmojiId = 0);
Json editTopicRequest(int64_t chatId, int32_t topicId, const std::string &name,
                      bool editIcon, int64_t customEmojiId);
Json toggleClosedRequest(int64_t chatId, int32_t topicId, bool closed);
Json togglePinnedRequest(int64_t chatId, int32_t topicId, bool pinned);
Json setPinnedRequest(int64_t chatId, const std::vector<int32_t> &ids);
Json deleteTopicRequest(int64_t chatId, int32_t topicId);
Json toggleGeneralHiddenRequest(int64_t chatId, bool hidden);
Json getTopicRequest(int64_t chatId, int32_t topicId);
Json toggleForumRequest(int64_t supergroupId, bool isForum);

// ------------------------------------------------------- confirmation
struct ConfirmText {
    std::string title;
    std::string body;
    std::string action;
};
ConfirmText deleteTopicConfirm(const std::string &name);
ConfirmText deleteSavedConfirm(const std::string &name);

// ------------------------------------------------ saved messages topics
enum class SavedKind { MyNotes, AuthorHidden, FromChat };
struct SavedTopic {
    int64_t id = 0;
    SavedKind kind = SavedKind::FromChat;
    int64_t sourceChatId = 0;   // FromChat
    std::string title;          // the source chat, "My Notes", "Author Hidden"
    bool isPinned = false;
    int64_t order = 0;
    int64_t lastMessageId = 0;
    int64_t lastDate = 0;
    std::string lastText;
};
SavedTopic parseSavedTopic(const Json &savedMessagesTopic, data::Session &session);
struct SavedList {
    std::vector<SavedTopic> topics;  // pinned first, then order desc
    bool loaded = false;
    bool loading = false;
    bool atEnd = false;
    std::string error;
};
// updateSavedMessagesTopic: add or replace; a topic whose order is 0
// (history deleted) is removed. Returns true when the list changed.
bool applySavedTopic(SavedList &l, const Json &savedMessagesTopic, data::Session &session);
void sortSaved(SavedList &l);
const SavedTopic *findSaved(const SavedList &l, int64_t id);
std::vector<int64_t> pinnedSavedIds(const SavedList &l);
// The pinned order after toggling `id` (pinned go to the top; capped
// at `maxPinned`: returns false when the cap is reached).
bool togglePinnedSaved(SavedList &l, int64_t id, int maxPinned = kPinnedSavedMax);
// Remove a topic after deleteSavedMessagesTopicHistory.
void removeSaved(SavedList &l, int64_t id);
std::string savedPreview(const SavedTopic &t);

Json loadSavedTopicsRequest(int limit = 100);
Json toggleSavedPinnedRequest(int64_t topicId, bool pinned);
Json setPinnedSavedRequest(const std::vector<int64_t> &ids);
Json deleteSavedHistoryRequest(int64_t topicId);

// --------------------------------------------------------------- tags
struct Tag {
    std::string emoji;          // reactionTypeEmoji
    int64_t customEmojiId = 0;  // reactionTypeCustomEmoji
    bool paid = false;          // reactionTypePaid
    std::string label;
    int count = 0;
};
std::vector<Tag> parseTags(const Json &savedMessagesTags);
Json tagReaction(const Tag &t);           // ReactionType object
bool sameTag(const Tag &a, const Tag &b);
// "👍 Ideas · 3" / "👍 3" for the chip.
std::string tagChip(const Tag &t);
// "" when the label is usable (0–12 characters).
std::string tagLabelError(const std::string &label);
Json tagsRequest(int64_t savedTopicId);
Json setTagLabelRequest(const Tag &t, const std::string &label);

// --------------------------------------------------------------- mock
// A consistent offline forum: "Trail Club" topics with unread counts,
// pinned (two), closed (one), hidden-able General; and each topic's
// messages from member ids `senders`.
TopicList mockTopics(int64_t chatId, int64_t now, const data::Session &session,
                     const std::vector<int64_t> &senders);
std::vector<data::Message> mockTopicMessages(int64_t chatId, const Topic &t, int64_t now,
                                             const std::vector<int64_t> &senders);
// Saved Messages sub-chats from the mock chats, their messages and
// tags. Message ids are unique across topics.
struct MockSaved {
    SavedList list;
    std::map<int64_t, std::vector<data::Message>> messages;  // topic -> oldest first
    std::vector<Tag> tags;
    std::map<int64_t, std::string> messageTag;  // message id -> tag emoji
};
MockSaved mockSaved(int64_t savedChatId, int64_t now, const data::Session &session);
// Messages of `m` carrying `tag` across all topics (or one topic).
std::vector<data::Message> mockTagged(const MockSaved &m, const Tag &tag, int64_t topicId = 0);

}  // namespace telim::forum
