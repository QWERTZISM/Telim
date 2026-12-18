// Telim — batch 10: chat translation, voice / round-video transcription
// and sponsored messages in channels.
//
// Behaviour reference: tdesktop history/view/history_view_translate_bar,
// history_view_transcribe_button, history/view/history_view_sponsored
// (behaviour only; tdesktop is GPLv3, no code copied). TDLib names were
// checked against td_api.tl before use:
//   * chat.is_translatable / updateChatIsTranslatable :12035,
//     toggleChatIsTranslatable :15521, translateMessageText :13953 and
//     translateText :13939 (tone "" = default).
//   * recognizeSpeech :14015 (answers Ok; the text arrives as
//     updateMessageContent with voiceNote / videoNote
//     speech_recognition_result = speechRecognitionResultPending
//     partial_text | Text text | Error error, :8557-8563),
//     updateSpeechRecognitionTrial :12564.
//   * getChatSponsoredMessages :13796 (sponsoredMessage :4221 with an
//     advertisementSponsor :4206), viewMessages :15195 (sponsored
//     messages are marked viewed through it, per its doc comment),
//     clickChatSponsoredMessage :13803, reportChatSponsoredMessage
//     :13809 (reportSponsoredResult* :4269-4281).
// TDLib does not report a message's language, so the chat language
// for the translate bar is guessed locally from the script and common
// words of recent incoming messages (detectLanguage below); the bar is
// only offered when the server marks the chat is_translatable.
//
// Same split as the other batch modules: pure helpers + request
// builders + a frame router (unit-tested), draw functions that return
// actions, and main.cpp sends the requests through a Sender.

#pragma once

#include <cui/cui.h>

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "data/model.h"
#include "json.h"
#include "ui/history.h"

namespace telim::msgx {

// Sends one TDLib request and returns its @extra (0 = not sent).
using Sender = std::function<int64_t(const Json &request)>;

// ---------------------------------------------------------------- language
// Best-effort language of a text: script first (Persian vs Arabic by
// the Persian-only letters, Ukrainian vs Russian by its letters), then
// common-word scoring for Latin-script languages. "" = not sure
// (too short, mixed, digits / emoji only).
std::string detectLanguage(const std::string &text);
// Language of a chat from its newest incoming texts (up to 20).
std::string chatLanguage(const data::Chat &chat);
// "Spanish" for "es"; the code itself when unknown.
std::string languageName(const std::string &code);
// "es,fr" <-> {"es","fr"} (settings persistence).
std::string encodeLanguageList(const std::vector<std::string> &codes);
std::vector<std::string> decodeLanguageList(const std::string &s);

// ---------------------------------------------------------------- state
struct TranslateSettings {
    std::string target = "en";                // translate-to language
    std::vector<std::string> doNotTranslate;  // never offer for these
    bool showBar = true;                      // "Translate chats" switch
};

struct ChatTranslate {
    bool known = false;         // is_translatable seen for this chat
    bool translatable = false;  // chat.is_translatable
    bool enabled = false;       // showing translated text
    std::string target;         // per-chat target ("" = settings.target)
};

struct Translation {
    std::string text;
    bool pending = false;
    bool failed = false;
    bool mock = false;
};

struct Transcript {
    int state = 0;  // 0 none, 2 pending, 3 text, 4 error
    std::string text;
    bool expanded = true;
    bool mock = false;
};

struct SpeechTrial {
    bool known = false;
    int maxMediaDuration = 0;
    int weeklyCount = 0;
    int leftCount = 0;
    int64_t nextResetDate = 0;
};

struct SponsoredMessage {
    int64_t messageId = 0;
    bool recommended = false;
    bool canBeReported = false;
    std::string title;
    std::string text;
    std::string buttonText;
    std::string url;         // sponsor.url
    std::string sponsorInfo; // sponsor.info
    std::string additionalInfo;
    bool viewed = false;
};

struct ChatSponsored {
    bool requested = false;
    bool loaded = false;
    bool hidden = false;  // hidden for this session (local)
    int messagesBetween = 0;
    std::vector<SponsoredMessage> messages;
};

struct SponsoredReport {
    bool open = false;
    int64_t chatId = 0;
    int64_t messageId = 0;
    std::string title;
    std::vector<std::pair<std::string, std::string>> options;  // id, text
    std::string result;  // final line ("" while choosing)
    bool loading = false;
};

struct State {
    TranslateSettings settings;
    std::map<int64_t, ChatTranslate> chats;
    std::map<std::string, Translation> translations;  // "chat:msg:lang"
    std::map<int64_t, std::string> pendingTranslate;  // extra -> key
    std::map<std::string, Transcript> transcripts;    // "chat:msg"
    std::map<int64_t, std::string> pendingTranscribe;  // extra -> key
    SpeechTrial trial;
    std::map<int64_t, ChatSponsored> sponsored;
    std::map<int64_t, int64_t> pendingSponsored;  // extra -> chat
    SponsoredReport report;
    int64_t reportExtra = 0;
    bool langPickerOpen = false;
    int64_t langPickerChat = 0;
    std::string toast;  // one-shot message for main.cpp ("" = none)
};

std::string messageKey(int64_t chatId, int64_t messageId);
std::string translationKey(int64_t chatId, int64_t messageId, const std::string &lang);
// The target language for a chat (its override, else the setting).
std::string targetFor(const State &s, int64_t chatId);

// ---------------------------------------------------------------- requests
Json buildTranslateMessageText(int64_t chatId, int64_t messageId, const std::string &lang);
Json buildTranslateText(const std::string &text, const std::string &lang);
Json buildToggleChatIsTranslatable(int64_t chatId, bool translatable);
Json buildRecognizeSpeech(int64_t chatId, int64_t messageId);
Json buildGetChatSponsoredMessages(int64_t chatId);
Json buildViewSponsoredMessages(int64_t chatId, const std::vector<int64_t> &ids);
Json buildClickChatSponsoredMessage(int64_t chatId, int64_t messageId, bool media);
Json buildReportChatSponsoredMessage(int64_t chatId, int64_t messageId,
                                     const std::string &optionId);

// ---------------------------------------------------------------- parsing
// speechRecognitionResult* -> Transcript (state 0 for null / unknown).
Transcript parseSpeechResult(const Json &result);
SponsoredMessage parseSponsoredMessage(const Json &j);

// ---------------------------------------------------------------- frames
// Observes chat / updateNewChat / updateChatIsTranslatable (translatable
// flag), message / messages / updateNewMessage / updateMessageContent
// (speech_recognition_result of voice + round video), and
// updateSpeechRecognitionTrial; consumes the answers to its own requests
// (formattedText / sponsoredMessages / reportSponsoredResult* / error /
// ok by @extra). Returns true when the frame was one of its answers.
bool applyFrame(State &s, const Json &frame);

// ---------------------------------------------------------------- translation
// The translate bar is offered when the server marks the chat
// translatable, the bar setting is on, the chat language is known, it
// differs from the target and is not in the don't-translate list.
bool barVisible(const State &s, const data::Chat &chat);
// Turn translation on (requests what is missing) / off.
void setChatTranslated(State &s, const data::Chat &chat, bool on, const Sender &send,
                       bool mock);
// Request translations for the newest messages (up to `limit`) that
// have text in another language and no translation yet. Mock mode fills
// labelled mock results instead. Returns the number requested.
int requestVisibleTranslations(State &s, const data::Chat &chat, const Sender &send,
                               bool mock, int limit = 40);
// Change the chat's target language (clears its pending state).
void setChatTarget(State &s, const data::Chat &chat, const std::string &lang,
                   const Sender &send, bool mock);
// Add a language to the don't-translate list (deduped); turns the chat's
// translation off when it was on.
void addDoNotTranslate(State &s, const std::string &lang);
// Canned mock translation of the seeded mock texts; anything else gets
// a "[MOCK lang]" prefix — never a claimed real translation.
std::string mockTranslate(const std::string &text, const std::string &lang);
// The seeded Spanish channel posts mockTranslate knows.
const std::vector<std::string> &mockSpanishPosts();

// ---------------------------------------------------------------- transcription
bool canTranscribe(const data::Message &m);
// Ask for a transcription (recognizeSpeech). A transcript that is
// already there just toggles expanded. Mock mode fills a canned text.
void requestTranscription(State &s, int64_t chatId, const data::Message &m,
                          const Sender &send, bool mock);
void toggleTranscript(State &s, int64_t chatId, int64_t messageId);
std::string mockTranscript(const data::Message &m);

// The per-message extras the history view draws.
history::MessageExtras extrasFor(const State &s, int64_t chatId, const data::Message &m);

// ---------------------------------------------------------------- sponsored
// Channels only, once per chat per session (mock: seeded).
bool wantsSponsored(const State &s, const data::Chat &chat);
void requestSponsored(State &s, const data::Chat &chat, const Sender &send);
// First not-hidden sponsored message of the chat, or nullptr.
const SponsoredMessage *sponsoredFor(const State &s, int64_t chatId);
// Marks it viewed once (viewMessages); returns true when sent now.
bool markSponsoredViewed(State &s, int64_t chatId, const Sender &send, bool mock);
void seedMockSponsored(State &s, int64_t chatId);

// ---------------------------------------------------------------- UI
struct BarAction {
    bool toggle = false;        // translate on / show original
    std::string pickLanguage;   // new target
    std::string doNotTranslate; // language added to the list
    bool hide = false;          // toggleChatIsTranslatable false
};
BarAction drawTranslateBar(cui_ctx *ui, State &s, const data::Chat &chat, bool dark);

struct SponsoredAction {
    bool click = false;   // the button / title: open the sponsor link
    bool hide = false;
    bool report = false;
    bool about = false;
    int64_t messageId = 0;
    std::string url;
};
SponsoredAction drawSponsoredCard(cui_ctx *ui, State &s, int64_t chatId, bool dark);
// Report flow dialog. Returns the option id chosen ("" = none yet).
std::string drawSponsoredReport(cui_ctx *ui, State &s);
// Apply a reportChatSponsoredMessage answer (also via applyFrame).
void applyReportResult(State &s, const Json &result);

}  // namespace telim::msgx
