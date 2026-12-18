// Telim — forum topics and Saved Messages topics, screens (batch 7).
//
// A forum supergroup shows its topic list in the chat column in place
// of the history (header with the group, a topic search, New topic);
// a topic opens in the batch 5 thread view (sections::Thread with
// forumTopicId). Right-click on a topic row opens its menu (pin /
// unpin / move, edit, close / reopen, hide General, delete…). The
// create / edit box takes a name, an icon colour (create only: TDLib's
// editForumTopic can't recolour, only change the custom emoji) and an
// optional custom emoji id.
//
// Saved Messages show as sub-chats by source chat with a tag bar
// (savedMessagesTag chips filter, right-click renames a tag); each
// sub-chat opens read-only in the same thread view. "View as messages"
// returns to the plain Saved Messages history.
//
// Logic, parsing and request shapes live in forum.h (unit-tested);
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
#include "ui/forum.h"
#include "ui/sections.h"

namespace telim::forum {

struct View {
    // ---- forum topic lists, per chat
    std::map<int64_t, TopicList> lists;
    std::map<int64_t, int64_t> pageExtra;  // chat -> getForumTopics in flight
    char search[128] = "";
    std::string lastQuery;
    // Row menu (right click) and the delete confirmation.
    int64_t menuChat = 0;
    int32_t menuTopic = 0;
    bool menuPending = false;  // open the popover this frame
    int pendingAction = 0;     // TopicAction chosen this frame (run in drawOverlays)
    int32_t pendingTopic = 0;
    bool confirmOpen = false;
    int64_t confirmChat = 0;
    int32_t confirmTopic = 0;
    int64_t confirmSaved = 0;  // delete a Saved Messages sub-chat
    // Create / edit topic box.
    bool boxOpen = false;
    bool boxEdit = false;
    int64_t boxChat = 0;
    int32_t boxTopic = 0;
    char boxName[kTopicNameMax * 4 + 1] = "";
    int boxColor = 0;
    char boxEmoji[24] = "";     // custom emoji id, digits
    std::string boxError;
    bool boxBusy = false;

    // ---- Saved Messages topics
    SavedList saved;
    std::vector<Tag> tags;
    bool savedRequested = false;
    bool viewAsMessages = false;  // plain history instead of sub-chats
    int64_t tagsExtra = 0;
    int64_t savedMenu = 0;        // sub-chat whose menu is open
    bool savedMenuPending = false;
    bool tagEditOpen = false;
    int tagEditIndex = -1;
    char tagBuf[kTagLabelMax * 4 + 1] = "";
    bool mockSeeded = false;
    MockSaved mock;

    // ---- requests that only need ok / error
    struct Op {
        std::string label;     // "pin the topic" (error toast)
        int64_t chatId = 0;
        int32_t topicId = 0;
        int kind = 0;          // 1 create (answer is forumTopicInfo)
    };
    std::map<int64_t, Op> ops;
    std::string toast;  // one-shot, the caller shows it
    bool singlePane = false;  // the caller's layout: show Back in headers
};

// The chat shows a topic list (supergroup.is_forum).
bool showsTopics(const data::Chat &chat);
// The chat is Saved Messages (shown as sub-chats unless the viewer
// chose View as messages).
bool isSavedChat(const data::Chat &chat, const data::Session &session);
bool showsSavedTopics(const View &v, const data::Chat &chat, const data::Session &session);

// The member ids the mock uses as senders.
std::vector<int64_t> mockSenders(const data::Session &session, int64_t chatId);

// Start (or keep) the topic list of `chat` (mock: the offline forum).
void ensureTopics(View &v, const data::Chat &chat, data::Session &session, ApiWrap &api,
                  bool mock);
void ensureSaved(View &v, const data::Chat &chat, data::Session &session, ApiWrap &api,
                 bool mock);

// Open a topic / a Saved Messages sub-chat (or a tag across all of
// them: savedTopicId 0, tagIndex >= 0) in the thread view.
void openTopic(sections::State &st, View &v, const data::Chat &chat, int32_t topicId,
               data::Session &session, ApiWrap &api, bool mock);
void openSaved(sections::State &st, View &v, const data::Chat &chat, int64_t savedTopicId,
               int tagIndex, data::Session &session, ApiWrap &api, bool mock);
void openCreateBox(View &v, int64_t chatId);
void openEditBox(View &v, int64_t chatId, int32_t topicId);

// Route a TDLib frame: answers to our requests are consumed (true);
// topic / saved updates are read and not consumed (false).
bool applyFrame(View &v, data::Session &session, const Json &frame);

struct Action {
    int32_t openTopic = 0;
    int64_t openSaved = 0;
    int openTag = -1;          // tag filter across Saved Messages
    bool manage = false;       // open Edit group
    bool back = false;         // single pane: back to the chat list
};
// The topic list in the chat column (header + search + rows).
Action drawTopics(cui_ctx *ui, View &v, const data::Chat &chat, data::Session &session,
                  ApiWrap &api, bool mock, bool dark, bool canManage);
// Saved Messages sub-chats (header + tag bar + rows).
Action drawSaved(cui_ctx *ui, View &v, const data::Chat &chat, data::Session &session,
                 ApiWrap &api, bool mock, bool dark);
// Menus, the create / edit box, confirmations, the tag label box.
void drawOverlays(cui_ctx *ui, View &v, sections::State &st, data::Session &session,
                  ApiWrap &api, bool mock);
// While a forum topic is open in the thread view: keep the header's
// closed state and the row preview in step with the thread.
void syncThread(View &v, sections::State &st);

}  // namespace telim::forum
