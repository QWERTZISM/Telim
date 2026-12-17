// Telim — stories strip (chat list) + own-story management (batch 4).
//
// Behaviour reference: tdesktop `dialogs/ui/dialogs_stories_list.*`,
// `media/stories/` and `boxes/send_story_box` as documented behaviour
// only (tdesktop is GPLv3, no code copied). Fluid spec
// (DESIGN_SYSTEM.md "Story"): 49px circle, 2px ring for unseen, neutral
// ring for seen, segmented ring for multiple stories, a create button,
// "View all". COMPONENT_ACTIONS "Stories": Add opens a media picker and
// privacy selection; a story click opens the viewer.
//
// TDLib (td_api.tl master, checked 18 Dec 2026):
//   loadActiveStories story_list            -> updateChatActiveStories
//   chatActiveStories chat_id list order max_read_story_id
//                     stories:vector<storyInfo{story_id,date,...}>
//   setChatActiveStoriesList chat_id story_list   (hide = storyListArchive)
//   postStory chat_id content areas caption music privacy_settings
//             album_ids active_period from_story_full_id
//             is_posted_to_chat_page protect_content = Story
//   deleteStory story_poster_chat_id story_id
//   toggleStoryIsPostedToChatPage story_poster_chat_id story_id
//             is_posted_to_chat_page         (pin to profile / archive)
//   getChatStoryInteractions story_poster_chat_id story_id reaction_type
//             prefer_forwards offset limit = StoryInteractions (viewers)
//   getChatArchivedStories chat_id from_story_id limit = Stories
//   openStory story_poster_chat_id story_id   (marks it viewed)
//
// The pure helpers below are unit-tested (tests/test_stories_inspector);
// the draw functions are thin CUI adapters over them. Nothing here
// calls TDLib directly: requests are built as Json and sent by the
// caller (main.cpp) through ApiWrap::client(), responses come back
// through applyStoriesResponse.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <cui/cui.h>

#include "apiwrap/api_wrap.h"
#include "data/model.h"
#include "json.h"

namespace telim::ui::storystrip {

// ------------------------------------------------------------------ rings
// Ring of one chat's active stories, chronological (oldest first, the
// order the viewer plays them).
struct RingInfo {
    std::vector<bool> seen;  // one per story
    int segments() const { return (int)seen.size(); }
    int unseen() const;
    bool empty() const { return seen.empty(); }
};
enum class RingKind { None, Unseen, Seen };

RingInfo ringFor(const std::vector<data::Story> &stories);
RingKind ringKind(const RingInfo &ring);

// One arc of a ring, in radians, clockwise from 12 o'clock.
struct Arc {
    float a0 = 0, a1 = 0;
    bool seen = false;
};
// A single story is one closed ring; n > 1 stories are n equal arcs
// separated by `gap` radians (DESIGN_SYSTEM "segmented ring"). More
// than kMaxSegments stories draw kMaxSegments arcs (the newest decide
// the seen state of the last arc).
constexpr int kMaxSegments = 12;
std::vector<Arc> ringArcs(const RingInfo &ring, float gap);

// ------------------------------------------------------------------ strip
struct Entry {
    int64_t chatId = 0;
    std::string name;
    RingInfo ring;
    int64_t latestDate = 0;
    int64_t order = 0;  // chatActiveStories.order (0 in mock)
    bool hidden = false;
};

// Chats with active stories, without the own chat. `hidden` false: the
// main strip (stories not hidden); true: the hidden list. Order: chats
// with unseen stories first, then by order desc, then newest story
// desc, then chat id (deterministic).
std::vector<Entry> stripEntries(const data::Session &session,
                                int64_t selfChatId, bool hidden);

// Tiles that fit in `width` (the "Your story" tile included), at least 1.
int stripVisibleTiles(float width, float tileW, float gap);

// --------------------------------------------------------------- posting
enum class Privacy { Everyone, Contacts, CloseFriends };
const char *privacyLabel(Privacy p);

struct PostDraft {
    std::string mediaPath;
    std::string caption;
    Privacy privacy = Privacy::Everyone;
    int periodHours = 24;     // 6 / 12 / 24 / 48 (48 needs Premium)
    bool postToProfile = true;  // is_posted_to_chat_page
    bool protectContent = false;
    double videoDuration = 0;   // seconds, video only (0 = unknown)
};

// "photo" | "video" | "" by file extension (case-insensitive).
std::string storyMediaKind(const std::string &path);
// "" when the draft can be posted, else the reason shown to the user.
// `fileExists` is the caller's filesystem check; `premium` gates 48 h.
std::string validatePostDraft(const PostDraft &d, bool fileExists,
                              bool premium);

// Request builders (td_api shapes above).
Json postStoryRequest(int64_t chatId, const PostDraft &d);
Json deleteStoryRequest(int64_t chatId, int32_t storyId);
Json togglePostedToProfileRequest(int64_t chatId, int32_t storyId,
                                  bool posted);
Json setStoriesHiddenRequest(int64_t chatId, bool hidden);
Json storyViewersRequest(int64_t chatId, int32_t storyId,
                         const std::string &offset, int limit);
Json archivedStoriesRequest(int64_t chatId, int32_t fromStoryId, int limit);
Json openStoryRequest(int64_t chatId, int32_t storyId);
Json loadActiveStoriesRequest(bool archive);

// ---------------------------------------------------------------- viewers
struct Viewer {
    int64_t userId = 0;
    std::string name;
    int64_t date = 0;
    std::string reaction;  // emoji, "" = viewed only
};
struct ViewersPage {
    int total = 0;
    int reactions = 0;
    std::vector<Viewer> viewers;
    std::string nextOffset;
};
// storyInteractions -> page (names from the Session peer cache).
ViewersPage parseStoryInteractions(const Json &obj,
                                   const data::Session &session);

struct ArchivedStory {
    int32_t id = 0;
    int64_t date = 0;
    std::string kind;  // "Photo" | "Video" | ""
    std::string caption;
    bool postedToProfile = false;
};
// stories (getChatArchivedStories) -> list, newest first.
std::vector<ArchivedStory> parseStories(const Json &obj);

// ----------------------------------------------------------------- state
struct State {
    // Strip
    bool viewAllOpen = false;
    bool liveLoadRequested = false;
    // Post flow
    bool postOpen = false;
    char postPath[512] = "";
    char postCaption[1025] = "";
    int postPrivacy = 0;     // Privacy index
    int postPeriod = 2;      // index into kPeriods
    bool postToProfile = true;
    bool postProtect = false;
    std::string postError;
    int64_t postExtra = 0;   // in-flight postStory
    // Own-story sheets
    bool viewersOpen = false;
    int64_t viewersChatId = 0;
    int32_t viewersStoryId = 0;
    ViewersPage viewers;
    int64_t viewersExtra = 0;
    bool viewersLoading = false;
    std::string viewersError;
    bool archiveOpen = false;
    int64_t archiveChatId = 0;
    std::vector<ArchivedStory> archive;
    int64_t archiveExtra = 0;
    bool archiveLoading = false;
    std::string archiveError;
    // Delete confirmation
    bool deleteConfirmOpen = false;
    int64_t deleteChatId = 0;
    int32_t deleteStoryId = 0;
};
constexpr int kPeriods[4] = {6, 12, 24, 48};

// Route one TDLib frame (story posted / interactions / archive / error
// for one of our @extras). Returns true when consumed.
bool applyStoriesResponse(State &st, data::Session &session,
                          const Json &frame);

// What the strip / sheets ask the caller to do this frame.
struct Action {
    int64_t openChatId = 0;   // open the viewer on this chat's stories
    bool openOwn = false;     // open the own stories (viewer, own mode)
    int64_t hideChatId = 0;   // setChatActiveStoriesList(archive)
    int64_t unhideChatId = 0; // setChatActiveStoriesList(main)
    bool post = false;        // post the draft in State (validated)
    bool confirmDelete = false;  // delete State::deleteChatId/StoryId
    int32_t togglePostedId = 0;  // archive sheet: toggle pin of this id
    bool togglePostedTo = false;
};

// Draw the strip: "STORIES" label + "View all", the Your-story tile and
// one ringed avatar per chat. Right click on a tile offers Hide.
Action drawStrip(cui_ctx *ui, const data::Session &session, State &st,
                 int64_t selfChatId, const char *selfName, bool dark);

// Draw whichever story sheet is open (post box, View all, viewers,
// archive, delete confirmation). `premium` gates the 48 h period.
Action drawSheets(cui_ctx *ui, const data::Session &session, State &st,
                  int64_t selfChatId, bool premium, bool dark);

// Open the sheets (reset their state).
void openPost(State &st);
void openViewers(State &st, int64_t chatId, int32_t storyId);
void openArchive(State &st, int64_t chatId);
void openDeleteConfirm(State &st, int64_t chatId, int32_t storyId);
// The validated draft from the post form.
PostDraft draftFromState(const State &st);

// Mock seeds (TELIM_DEBUG_STORIES): viewers and archive rows with mock
// names; never used in live mode.
void seedMockViewers(State &st, const data::Session &session);
void seedMockArchive(State &st);

}  // namespace telim::ui::storystrip
