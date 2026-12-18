// Telim — batch 10: bots in the chat view.
//
// Behaviour reference: tdesktop history/history_widget (bot start
// button, bot about card, menu button, keyboard), inline_bots/ (the
// inline results panel) and boxes/url_auth / "Open this link?" confirm
// — behaviour only, tdesktop is GPLv3, no code copied. TDLib names were
// checked against td_api.tl before use:
//   * getUserFullInfo :13097 -> userFullInfo.bot_info :3290 (botInfo
//     :3250: short_description, description, menu_button, commands),
//     updateUserFullInfo :12211; botMenuButton text url :884;
//     botCommand command description :876. (getMenuButton :17093 is the
//     bot owner's API, not what a user's client reads.)
//   * sendBotStartMessage bot_user_id chat_id parameter :14070.
//   * getCallbackQueryAnswer chat_id message_id payload :15063
//     (callbackQueryPayloadData data:bytes) -> callbackQueryAnswer
//     text show_alert url :8949.
//   * searchPublicChat (resolves "@bot" for inline mode),
//     getInlineQueryResults :14942 (paged by next_offset),
//     sendInlineQueryResultMessage :14080.
// There is no webview: a web-app menu button / keyboard button opens
// its URL in the system browser after a confirm (the Mini App gets no
// Telegram bridge that way, and the UI says so).

#pragma once

#include <cui/cui.h>

#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "data/model.h"
#include "json.h"
#include "ui/chat_helpers.h"
#include "ui/inline_bots.h"

namespace telim::bots {

using Sender = std::function<int64_t(const Json &request)>;

struct BotInfo {
    bool loaded = false;
    std::string shortDescription;
    std::string description;
    std::string menuText;  // botMenuButton.text ("" = commands menu)
    std::string menuUrl;   // botMenuButton.url (web app)
    std::vector<chathelpers::BotCommand> commands;
    std::string privacyPolicyUrl;
};

// A deep link that starts a bot: t.me/<bot>?start=<p>,
// telegram.me/..., tg://resolve?domain=<bot>&start=<p>. startgroup /
// startapp links are recognised but not handled here (isStart false).
struct StartLink {
    bool valid = false;  // a link to a public username
    bool isStart = false;
    std::string username;
    std::string parameter;
};
StartLink parseStartLink(const std::string &url);

struct InlinePanel {
    inline_bots::InlineQueryState q;  // cache, debounce, selection
    std::string username;             // current "@bot" (lowercase)
    std::map<std::string, int64_t> resolved;  // username -> bot user id (0 = not a bot)
    std::map<int64_t, std::string> resolving; // extra -> username
    std::map<int64_t, std::string> queries;   // extra -> query text
    std::map<int64_t, bool> pageRequest;      // extra -> was a next page
    std::string dismissedFor;  // Esc closes the panel for this draft
    bool open = false;
};

struct UrlConfirm {
    bool open = false;
    std::string url;
    bool webApp = false;  // web app opened outside Telegram: say so
};

struct Alert {
    bool open = false;
    std::string text;
};

struct State {
    std::map<int64_t, BotInfo> info;          // bot user id -> info
    std::map<int64_t, int64_t> pendingInfo;   // extra -> bot user id
    std::set<int64_t> infoRequested;
    std::map<int64_t, std::string> startParameter;  // chat -> pending /start parameter
    std::map<int64_t, int64_t> pendingCallback;     // extra -> message id
    std::map<int64_t, std::string> pendingResolveStart;  // extra -> start parameter
    int64_t openChatRequest = 0;  // chat main.cpp should open (deep link)
    InlinePanel inl;
    UrlConfirm confirm;
    Alert alert;
    std::string toast;
};

// ---------------------------------------------------------------- requests
Json buildGetUserFullInfo(int64_t userId);
Json buildSendBotStartMessage(int64_t botUserId, int64_t chatId, const std::string &parameter);
Json buildGetCallbackQueryAnswer(int64_t chatId, int64_t messageId, const std::string &data);
Json buildSearchPublicChat(const std::string &username);

// ---------------------------------------------------------------- parsing
BotInfo parseBotInfo(const Json &botInfo);

// ---------------------------------------------------------------- frames
// Consumes answers to its own requests (userFullInfo, callbackQueryAnswer,
// chat for an inline / deep-link username, inlineQueryResults, error) and
// observes updateUserFullInfo. Returns true when consumed.
bool applyFrame(State &s, const Json &frame, int64_t nowMs);

// ---------------------------------------------------------------- bot chat
bool isBotChat(const data::Chat &chat);
// A private chat's id is its user's id in TDLib.
int64_t botUserIdOf(const data::Chat &chat);
// Asks for the bot's info once per session.
void ensureInfo(State &s, const data::Chat &chat, const Sender &send);
const BotInfo *infoFor(const State &s, int64_t botUserId);
// The Start button shows in a bot chat with no messages, or when a
// deep link left a start parameter for it.
bool showStartButton(const State &s, const data::Chat &chat);
// Press Start: sendBotStartMessage with the pending parameter (or
// "/start" for an empty chat without one). Mock: a local echo pair.
// Returns the request @extra (0 in mock mode).
int64_t pressStart(State &s, data::Session &session, const data::Chat &chat,
                   const Sender &send, bool mock);
// Callback button: sends getCallbackQueryAnswer; mock answers with a
// toast at once. Returns the @extra (0 in mock mode).
int64_t pressCallback(State &s, int64_t chatId, int64_t messageId,
                      const chathelpers::InlineButton &b, const Sender &send, bool mock);
// Handle a callbackQueryAnswer object (toast / alert / url confirm).
void applyCallbackAnswer(State &s, const Json &answer);
// A deep link: returns true when it was a bot start link and the bot
// chat lookup was sent (or, for a known chat, the parameter was set).
bool openStartLink(State &s, const StartLink &link, data::Session &session,
                   const Sender &send);

// ---------------------------------------------------------------- inline mode
// Drive the inline panel from the composer text: "@bot query".
// Resolves the bot once (searchPublicChat), then debounced
// getInlineQueryResults per query. Returns true while the panel
// should be shown. Mock mode serves @pic / @wiki style mock results.
bool pumpInline(State &s, const std::string &draft, int64_t chatId, const Sender &send,
                int64_t nowMs, bool mock);
// The next page (next_offset) for the current query.
bool requestNextPage(State &s, int64_t chatId, const Sender &send, bool mock);
// The cached results for the current query (nullptr = none yet).
const inline_bots::InlineResults *currentResults(const State &s);
void seedMockInline(State &s, const std::string &username, const std::string &query,
                    const std::string &offset);

// Mock bot keyboards (JSON as TDLib sends reply_markup).
std::string mockInlineKeyboardJson();
std::string mockReplyKeyboardJson();

// ---------------------------------------------------------------- UI
struct InlinePick {
    bool chosen = false;
    int64_t queryId = 0;
    std::string resultId;
    std::string title;  // for the mock echo
    bool loadMore = false;
    bool close = false;
    bool switchPm = false;  // the panel's "start the bot" button
};
InlinePick drawInlinePanel(cui_ctx *ui, State &s, bool dark);

// Empty bot chat: the "What can this bot do?" card. Returns true (it
// draws instead of the message list) when the chat has no messages.
bool drawInfoCard(cui_ctx *ui, State &s, const data::Chat &chat, bool dark);
// The Start button bar (instead of the composer). Returns true when
// pressed this frame.
bool drawStartBar(cui_ctx *ui, bool dark, bool restart);
// The menu button left of the field: "Menu" / the web app's text.
// Returns 1 = open the commands popup, 2 = open the web app.
int drawMenuButton(cui_ctx *ui, const BotInfo &info, bool dark);
// "Open this link?" confirm. Returns the URL to open ("" = none).
std::string drawUrlConfirm(cui_ctx *ui, State &s);
void drawAlert(cui_ctx *ui, State &s);

}  // namespace telim::bots
