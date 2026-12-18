// Telim — batch 10 tests: translation, transcription, sponsored
// messages and bots. Pure logic, request shapes and frame routing; no
// display, no network, no Telegram account.
#include <cstdio>
#include <string>
#include <vector>

#include "data/model.h"
#include "json.h"
#include "ui/bots.h"
#include "ui/chat_helpers.h"
#include "ui/inline_bots.h"
#include "ui/msg_extras.h"

static int failures = 0;
static int checks = 0;
#define CHECK(cond) do { \
    checks++; \
    if (!(cond)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } \
} while (0)

namespace {

using telim::Json;
namespace mx = telim::msgx;
namespace bt = telim::bots;
namespace ib = telim::inline_bots;

Json parse(const std::string &s) {
    Json j;
    if (!telim::JsonParser(s).parse(j)) std::printf("bad json: %s\n", s.c_str());
    return j;
}
std::string str(const Json &j, const char *k) {
    const Json *v = j.find(k);
    return v ? v->asString() : std::string();
}
int64_t num(const Json &j, const char *k) {
    const Json *v = j.find(k);
    return v ? v->asInt() : -999;
}
bool boolean(const Json &j, const char *k) {
    const Json *v = j.find(k);
    return v && v->asBool();
}

// Records every request and hands out @extra values from 100.
struct Recorder {
    std::vector<Json> sent;
    int64_t next = 100;
    mx::Sender sender() {
        return [this](const Json &r) -> int64_t {
            sent.push_back(r);
            return next++;
        };
    }
};

telim::data::Message textMsg(int64_t id, const std::string &text, bool mine = false) {
    telim::data::Message m;
    m.id = id;
    m.text = text;
    m.mine = mine;
    return m;
}

telim::data::Chat spanishChannel() {
    telim::data::Chat c;
    c.id = -100;
    c.kind = "Channel";
    c.historyLoaded = true;
    int64_t id = 1;
    for (const std::string &t : mx::mockSpanishPosts()) c.messages.push_back(textMsg(id++, t));
    return c;
}

telim::data::Message voiceMsg(int64_t id, const char *kind = "voice") {
    telim::data::Message m;
    m.id = id;
    m.media.kind = kind;
    m.media.duration = 12;
    return m;
}

// ------------------------------------------------------------ language
void testLanguageDetection() {
    CHECK(mx::detectLanguage("Hola a todos, ya est\xC3\xA1 disponible la nueva versi\xC3\xB3n") == "es");
    CHECK(mx::detectLanguage("The quick brown fox and the lazy dog are here") == "en");
    CHECK(mx::detectLanguage("Der Hund und die Katze sind nicht hier") == "de");
    CHECK(mx::detectLanguage("Le chat est sur la table avec les enfants") == "fr");
    CHECK(mx::detectLanguage("Il gatto non \xC3\xA8 della casa, ma anche questo") == "it");
    CHECK(mx::detectLanguage("Voc\xC3\xAA n\xC3\xA3o est\xC3\xA1 em casa para o jantar") == "pt");
    // Cyrillic: Russian vs Ukrainian letters.
    CHECK(mx::detectLanguage("\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82 \xD0\xBC\xD0\xB8\xD1\x80") == "ru");
    CHECK(mx::detectLanguage("\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD1\x96\xD1\x82 \xD1\x81\xD0\xB2\xD1\x96\xD1\x82") == "uk");
    // Arabic script: Persian by its letters (\xDA\xAF = gaf, \xDB\x8C = ye).
    CHECK(mx::detectLanguage("\xD8\xB3\xD9\x84\xD8\xA7\xD9\x85 \xD8\xAF\xD9\x86\xDB\x8C\xD8\xA7") == "fa");
    CHECK(mx::detectLanguage("\xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7 \xD8\xA8\xD8\xA7\xD9\x84\xD8\xB9\xD8\xA7\xD9\x84\xD9\x85") == "ar");
    CHECK(mx::detectLanguage("\xE3\x81\x93\xE3\x82\x93\xE3\x81\xAB\xE3\x81\xA1\xE3\x81\xAF\xE4\xB8\x96\xE7\x95\x8C") == "ja");
    CHECK(mx::detectLanguage("\xE4\xBD\xA0\xE5\xA5\xBD\xE4\xB8\x96\xE7\x95\x8C\xE6\x9C\x8B\xE5\x8F\x8B") == "zh-CN");
    CHECK(mx::detectLanguage("\xEC\x95\x88\xEB\x85\x95\xED\x95\x98\xEC\x84\xB8\xEC\x9A\x94") == "ko");
    CHECK(mx::detectLanguage("\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D \xD7\xA2\xD7\x95\xD7\x9C\xD7\x9D") == "he");
    // Not sure: too short, digits, emoji, no common words, a tie.
    CHECK(mx::detectLanguage("ok") == "");
    CHECK(mx::detectLanguage("12345 !!! 678") == "");
    CHECK(mx::detectLanguage("\xF0\x9F\x98\x80\xF0\x9F\x98\x80\xF0\x9F\x98\x80") == "");
    CHECK(mx::detectLanguage("Xylophone quartz zebra") == "");
    CHECK(mx::detectLanguage("") == "");
    // Invalid UTF-8 must not crash.
    CHECK(mx::detectLanguage(std::string("\xFF\xFE\xC3", 3)).empty());

    telim::data::Chat c = spanishChannel();
    CHECK(mx::chatLanguage(c) == "es");
    // Own messages are ignored when there are incoming ones.
    c.messages.push_back(textMsg(99, "This is my reply in English and it is long", true));
    CHECK(mx::chatLanguage(c) == "es");
    telim::data::Chat empty;
    CHECK(mx::chatLanguage(empty) == "");

    CHECK(mx::languageName("es") == "Spanish");
    CHECK(mx::languageName("xx") == "xx");
    CHECK(mx::encodeLanguageList({"es", "", "fr"}) == "es,fr");
    std::vector<std::string> d = mx::decodeLanguageList(" es, fr,,es ,de");
    CHECK(d.size() == 3 && d[0] == "es" && d[1] == "fr" && d[2] == "de");
    CHECK(mx::decodeLanguageList("").empty());
}

// ------------------------------------------------------------ translation
void testTranslateRequests() {
    Json r = mx::buildTranslateMessageText(-5, 42, "en");
    CHECK(r.tdType() == "translateMessageText");
    CHECK(num(r, "chat_id") == -5 && num(r, "message_id") == 42);
    CHECK(str(r, "to_language_code") == "en" && str(r, "tone") == "");
    r = mx::buildTranslateText("Hola", "fr");
    CHECK(r.tdType() == "translateText");
    const Json *t = r.find("text");
    CHECK(t && t->tdType() == "formattedText" && str(*t, "text") == "Hola");
    CHECK(t && t->find("entities") && t->find("entities")->isArray());
    CHECK(str(r, "to_language_code") == "fr" && r.find("tone"));
    r = mx::buildToggleChatIsTranslatable(7, false);
    CHECK(r.tdType() == "toggleChatIsTranslatable" && num(r, "chat_id") == 7 &&
          r.find("is_translatable") && !boolean(r, "is_translatable"));
}

void testTranslateBarRules() {
    mx::State s;
    telim::data::Chat c = spanishChannel();
    // Unknown translatable flag: no bar.
    CHECK(!mx::barVisible(s, c));
    // The server's chat object marks it translatable.
    CHECK(!mx::applyFrame(s, parse(R"({"@type":"chat","id":-100,"is_translatable":true})")));
    CHECK(s.chats[-100].known && s.chats[-100].translatable);
    CHECK(mx::barVisible(s, c));
    // Target language equal to the chat language: no bar.
    s.settings.target = "es";
    CHECK(!mx::barVisible(s, c));
    s.settings.target = "en";
    // Don't-translate list.
    mx::addDoNotTranslate(s, "es");
    mx::addDoNotTranslate(s, "es");
    CHECK(s.settings.doNotTranslate.size() == 1);
    CHECK(!mx::barVisible(s, c));
    s.settings.doNotTranslate.clear();
    // The bar switch in Settings.
    s.settings.showBar = false;
    CHECK(!mx::barVisible(s, c));
    s.settings.showBar = true;
    // updateChatIsTranslatable turns it off (and translation with it).
    s.chats[-100].enabled = true;
    mx::applyFrame(s, parse(R"({"@type":"updateChatIsTranslatable","chat_id":-100,"is_translatable":false})"));
    CHECK(!s.chats[-100].translatable && !s.chats[-100].enabled);
    CHECK(!mx::barVisible(s, c));
    // updateNewChat carries the flag too.
    mx::applyFrame(s, parse(R"({"@type":"updateNewChat","chat":{"@type":"chat","id":-100,"is_translatable":true}})"));
    CHECK(mx::barVisible(s, c));
    // While translated, the bar stays (Show original) even if the
    // language guess would hide it.
    s.chats[-100].enabled = true;
    s.settings.target = "es";
    CHECK(mx::barVisible(s, c));
    // Per-chat target override.
    s.chats[-100].target = "de";
    CHECK(mx::targetFor(s, -100) == "de");
    CHECK(mx::targetFor(s, -1) == "es");
}

void testTranslateFlowLive() {
    mx::State s;
    Recorder rec;
    telim::data::Chat c = spanishChannel();
    c.messages.push_back(textMsg(10, "Already in English and that is fine for you"));
    c.messages.push_back(textMsg(11, "mine", true));
    s.chats[c.id].translatable = true;
    mx::setChatTranslated(s, c, true, rec.sender(), false);
    // 4 Spanish posts requested, the English one and own message skipped.
    CHECK(rec.sent.size() == 4);
    for (const Json &r : rec.sent) CHECK(r.tdType() == "translateMessageText");
    CHECK(num(rec.sent[0], "message_id") == 4);  // newest first
    CHECK(s.pendingTranslate.size() == 4);
    // Nothing new on a second pass.
    CHECK(mx::requestVisibleTranslations(s, c, rec.sender(), false) == 0);
    // Extras: pending -> no replacement yet.
    CHECK(!mx::extrasFor(s, c.id, c.messages[3]).replaceText);
    // Answer for message 4 (@extra 100) and an error for message 3.
    CHECK(mx::applyFrame(s, parse(R"({"@type":"formattedText","text":"Voice messages can now be transcribed","entities":[],"@extra":100})")));
    CHECK(mx::applyFrame(s, parse(R"({"@type":"error","code":400,"message":"TRANSLATE_REQ_FAILED","@extra":101})")));
    telim::history::MessageExtras ex = mx::extrasFor(s, c.id, c.messages[3]);
    CHECK(ex.replaceText && ex.text == "Voice messages can now be transcribed");
    CHECK(!mx::extrasFor(s, c.id, c.messages[2]).replaceText);  // failed: original stays
    CHECK(s.translations[mx::translationKey(c.id, 3, "en")].failed);
    // Show original: no replacement while off.
    s.chats[c.id].enabled = false;
    CHECK(!mx::extrasFor(s, c.id, c.messages[3]).replaceText);
    // A foreign frame with an unknown @extra is not consumed.
    CHECK(!mx::applyFrame(s, parse(R"({"@type":"formattedText","text":"x","@extra":555})")));
    // Another language: new requests with the new code.
    rec.sent.clear();
    mx::setChatTarget(s, c, "fr", rec.sender(), false);
    CHECK(rec.sent.size() == 5);  // the English post too, now that fr is the target
    CHECK(str(rec.sent[0], "to_language_code") == "fr");
    CHECK(s.chats[c.id].enabled && mx::targetFor(s, c.id) == "fr");
    // A sender that cannot send leaves nothing pending.
    mx::State s2;
    mx::Sender none = [](const Json &) -> int64_t { return 0; };
    CHECK(mx::requestVisibleTranslations(s2, c, none, false) == 0);
    CHECK(s2.translations.empty());
}

void testTranslateMock() {
    mx::State s;
    telim::data::Chat c = spanishChannel();
    mx::setChatTranslated(s, c, true, nullptr, true);
    telim::history::MessageExtras ex = mx::extrasFor(s, c.id, c.messages[0]);
    CHECK(ex.replaceText && ex.text == "Hi everyone, the new version of the app is now available.");
    CHECK(mx::mockTranslate("something else", "de") == "[MOCK de] something else");
    CHECK(mx::mockTranslate(mx::mockSpanishPosts()[1], "en").find("design") != std::string::npos);
}

// ------------------------------------------------------------ transcription
void testSpeechParsing() {
    mx::Transcript t = mx::parseSpeechResult(parse(R"({"@type":"speechRecognitionResultPending","partial_text":"Hey"})"));
    CHECK(t.state == 2 && t.text == "Hey");
    t = mx::parseSpeechResult(parse(R"({"@type":"speechRecognitionResultText","text":"Hello there"})"));
    CHECK(t.state == 3 && t.text == "Hello there");
    t = mx::parseSpeechResult(parse(R"({"@type":"speechRecognitionResultError","error":{"@type":"error","code":400,"message":"MSG_VOICE_TOO_LONG"}})"));
    CHECK(t.state == 4 && t.text.find("MSG_VOICE_TOO_LONG") != std::string::npos);
    t = mx::parseSpeechResult(parse(R"({"@type":"somethingElse"})"));
    CHECK(t.state == 0);
    Json r = mx::buildRecognizeSpeech(-3, 77);
    CHECK(r.tdType() == "recognizeSpeech" && num(r, "chat_id") == -3 && num(r, "message_id") == 77);
}

void testTranscriptionFlow() {
    mx::State s;
    Recorder rec;
    telim::data::Message v = voiceMsg(5);
    telim::data::Message round = voiceMsg(6, "videoNote");
    telim::data::Message photo = voiceMsg(7, "photo");
    telim::data::Message unsent = voiceMsg(-3);
    CHECK(mx::canTranscribe(v) && mx::canTranscribe(round));
    CHECK(!mx::canTranscribe(photo) && !mx::canTranscribe(unsent));
    // Button only before a request.
    CHECK(mx::extrasFor(s, 1, v).transcribe == 1);
    CHECK(mx::extrasFor(s, 1, photo).transcribe == 0);
    mx::requestTranscription(s, 1, v, rec.sender(), false);
    CHECK(rec.sent.size() == 1 && rec.sent[0].tdType() == "recognizeSpeech");
    CHECK(mx::extrasFor(s, 1, v).transcribe == 2);
    // A second click while pending sends nothing.
    mx::requestTranscription(s, 1, v, rec.sender(), false);
    CHECK(rec.sent.size() == 1);
    // recognizeSpeech answers Ok (consumed); the text comes as updates.
    CHECK(mx::applyFrame(s, parse(R"({"@type":"ok","@extra":100})")));
    CHECK(mx::extrasFor(s, 1, v).transcribe == 2);
    mx::applyFrame(s, parse(R"({"@type":"updateMessageContent","chat_id":1,"message_id":5,"new_content":{"@type":"messageVoiceNote","voice_note":{"@type":"voiceNote","duration":12,"speech_recognition_result":{"@type":"speechRecognitionResultPending","partial_text":"Hey, just"}}}})"));
    telim::history::MessageExtras ex = mx::extrasFor(s, 1, v);
    CHECK(ex.transcribe == 2 && ex.transcript == "Hey, just");
    mx::applyFrame(s, parse(R"({"@type":"updateMessageContent","chat_id":1,"message_id":5,"new_content":{"@type":"messageVoiceNote","voice_note":{"@type":"voiceNote","speech_recognition_result":{"@type":"speechRecognitionResultText","text":"Hey, just landed."}}}})"));
    ex = mx::extrasFor(s, 1, v);
    CHECK(ex.transcribe == 3 && ex.transcript == "Hey, just landed." && ex.expanded);
    // Click on the done button collapses / expands without a request.
    mx::requestTranscription(s, 1, v, rec.sender(), false);
    CHECK(!mx::extrasFor(s, 1, v).expanded && rec.sent.size() == 1);
    mx::toggleTranscript(s, 1, 5);
    CHECK(mx::extrasFor(s, 1, v).expanded);
    // A later content update keeps the expanded state.
    mx::toggleTranscript(s, 1, 5);
    mx::applyFrame(s, parse(R"({"@type":"updateMessageContent","chat_id":1,"message_id":5,"new_content":{"@type":"messageVoiceNote","voice_note":{"@type":"voiceNote","speech_recognition_result":{"@type":"speechRecognitionResultText","text":"Hey, just landed!"}}}})"));
    CHECK(!mx::extrasFor(s, 1, v).expanded && mx::extrasFor(s, 1, v).transcript == "Hey, just landed!");
    // Round video: the result arrives with the message itself.
    mx::applyFrame(s, parse(R"({"@type":"updateNewMessage","message":{"@type":"message","id":6,"chat_id":1,"content":{"@type":"messageVideoNote","video_note":{"@type":"videoNote","speech_recognition_result":{"@type":"speechRecognitionResultText","text":"Hi from the trail"}}}}})"));
    CHECK(mx::extrasFor(s, 1, round).transcribe == 3 && mx::extrasFor(s, 1, round).transcript == "Hi from the trail");
    // getChatHistory pages (messages) are observed too; null results ignored.
    mx::applyFrame(s, parse(R"({"@type":"messages","total_count":2,"messages":[{"@type":"message","id":8,"chat_id":1,"content":{"@type":"messageVoiceNote","voice_note":{"@type":"voiceNote","speech_recognition_result":{"@type":"speechRecognitionResultError","error":{"@type":"error","code":500,"message":"TIMEOUT"}}}}},{"@type":"message","id":9,"chat_id":1,"content":{"@type":"messageVoiceNote","voice_note":{"@type":"voiceNote","speech_recognition_result":null}}}]})"));
    CHECK(mx::extrasFor(s, 1, voiceMsg(8)).transcribe == 4);
    CHECK(mx::extrasFor(s, 1, voiceMsg(9)).transcribe == 1);
    // An error answer to recognizeSpeech: the error state, premium wording.
    telim::data::Message v2 = voiceMsg(20);
    mx::requestTranscription(s, 1, v2, rec.sender(), false);
    int64_t ex2 = rec.next - 1;
    CHECK(mx::applyFrame(s, parse("{\"@type\":\"error\",\"code\":400,\"message\":\"PREMIUM_ACCOUNT_REQUIRED\",\"@extra\":" + std::to_string(ex2) + "}")));
    ex = mx::extrasFor(s, 1, v2);
    CHECK(ex.transcribe == 4 && ex.transcript.find("Premium") != std::string::npos);
    // Trial info.
    mx::applyFrame(s, parse(R"({"@type":"updateSpeechRecognitionTrial","max_media_duration":30,"weekly_count":2,"left_count":0,"next_reset_date":1767000000})"));
    CHECK(s.trial.known && s.trial.maxMediaDuration == 30 && s.trial.weeklyCount == 2 &&
          s.trial.leftCount == 0 && s.trial.nextResetDate == 1767000000);
    // Trial used up and the message is longer than the free limit: the
    // error is shown locally, nothing is sent.
    telim::data::Message longVoice = voiceMsg(21);
    longVoice.media.duration = 90;
    size_t before = rec.sent.size();
    mx::requestTranscription(s, 1, longVoice, rec.sender(), false);
    CHECK(rec.sent.size() == before && mx::extrasFor(s, 1, longVoice).transcribe == 4);
    // Mock mode: canned text at once.
    mx::State m;
    mx::requestTranscription(m, 2, round, nullptr, true);
    CHECK(mx::extrasFor(m, 2, round).transcribe == 3 &&
          mx::extrasFor(m, 2, round).transcript == mx::mockTranscript(round));
    CHECK(mx::mockTranscript(v) != mx::mockTranscript(round));
}

// ------------------------------------------------------------ sponsored
void testSponsored() {
    Json r = mx::buildGetChatSponsoredMessages(-9);
    CHECK(r.tdType() == "getChatSponsoredMessages" && num(r, "chat_id") == -9);
    r = mx::buildViewSponsoredMessages(-9, {3});
    CHECK(r.tdType() == "viewMessages" && r.find("message_ids")->arr.size() == 1 &&
          r.find("message_ids")->arr[0].asInt() == 3 && !boolean(r, "force_read"));
    CHECK(r.find("source") && r.find("source")->tdType() == "messageSourceChatHistory");
    r = mx::buildClickChatSponsoredMessage(-9, 3, false);
    CHECK(r.tdType() == "clickChatSponsoredMessage" && num(r, "message_id") == 3 &&
          r.find("is_media_click") && r.find("from_fullscreen"));
    r = mx::buildReportChatSponsoredMessage(-9, 3, "AQI=");
    CHECK(r.tdType() == "reportChatSponsoredMessage" && str(r, "option_id") == "AQI=");

    mx::State s;
    Recorder rec;
    telim::data::Chat ch;
    ch.id = -9;
    ch.kind = "Channel";
    telim::data::Chat group;
    group.id = -8;
    group.kind = "Group";
    CHECK(mx::wantsSponsored(s, ch) && !mx::wantsSponsored(s, group));
    mx::requestSponsored(s, ch, rec.sender());
    mx::requestSponsored(s, ch, rec.sender());
    CHECK(rec.sent.size() == 1 && !mx::wantsSponsored(s, ch));
    CHECK(mx::sponsoredFor(s, -9) == nullptr);
    CHECK(mx::applyFrame(s, parse(R"({"@type":"sponsoredMessages","messages_between":10,"messages":[{"@type":"sponsoredMessage","message_id":3,"is_recommended":false,"can_be_reported":true,"content":{"@type":"messageText","text":{"@type":"formattedText","text":"Try our app","entities":[]}},"sponsor":{"@type":"advertisementSponsor","url":"https://t.me/example","info":"Example Inc."},"title":"Example","button_text":"Open","accent_color_id":1,"background_custom_emoji_id":"0","additional_info":"Ad info"}],"@extra":100})")));
    const mx::SponsoredMessage *m = mx::sponsoredFor(s, -9);
    CHECK(m && m->messageId == 3 && m->title == "Example" && m->text == "Try our app" &&
          m->buttonText == "Open" && m->url == "https://t.me/example" &&
          m->sponsorInfo == "Example Inc." && m->additionalInfo == "Ad info" && m->canBeReported);
    CHECK(s.sponsored[-9].messagesBetween == 10);
    // Viewed once.
    CHECK(mx::markSponsoredViewed(s, -9, rec.sender(), false));
    CHECK(!mx::markSponsoredViewed(s, -9, rec.sender(), false));
    CHECK(rec.sent.size() == 2 && rec.sent[1].tdType() == "viewMessages");
    // Photo ad: the caption is its text.
    mx::SponsoredMessage pm = mx::parseSponsoredMessage(parse(R"({"@type":"sponsoredMessage","message_id":4,"is_recommended":true,"content":{"@type":"messagePhoto","caption":{"@type":"formattedText","text":"Look"}},"title":"T"})"));
    CHECK(pm.recommended && pm.text == "Look" && !pm.canBeReported);
    // Hidden locally.
    s.sponsored[-9].hidden = true;
    CHECK(mx::sponsoredFor(s, -9) == nullptr);
    s.sponsored[-9].hidden = false;
    // Error answer: loaded, nothing to show.
    mx::State e;
    mx::requestSponsored(e, ch, rec.sender());
    CHECK(mx::applyFrame(e, parse("{\"@type\":\"error\",\"code\":400,\"message\":\"x\",\"@extra\":" + std::to_string(rec.next - 1) + "}")));
    CHECK(e.sponsored[-9].loaded && mx::sponsoredFor(e, -9) == nullptr);
    // Report flow: options, then ok hides it.
    s.report.open = true;
    s.report.chatId = -9;
    s.report.messageId = 3;
    s.reportExtra = 300;
    CHECK(mx::applyFrame(s, parse(R"({"@type":"reportSponsoredResultOptionRequired","title":"Why?","options":[{"@type":"reportOption","id":"AQ==","text":"Spam"},{"@type":"reportOption","id":"Ag==","text":"Other"}],"@extra":300})")));
    CHECK(s.report.title == "Why?" && s.report.options.size() == 2 && s.report.options[1].second == "Other");
    mx::applyReportResult(s, parse(R"({"@type":"reportSponsoredResultOk"})"));
    CHECK(!s.report.result.empty() && mx::sponsoredFor(s, -9) == nullptr);
    mx::applyReportResult(s, parse(R"({"@type":"reportSponsoredResultPremiumRequired"})"));
    CHECK(s.report.result.find("Premium") != std::string::npos);
    // Mock seed.
    mx::State ms;
    mx::seedMockSponsored(ms, -14);
    CHECK(mx::sponsoredFor(ms, -14) && !mx::wantsSponsored(ms, ch) == false);
    CHECK(mx::markSponsoredViewed(ms, -14, nullptr, true));
}

// ------------------------------------------------------------ bots
void testStartLinks() {
    bt::StartLink l = bt::parseStartLink("https://t.me/examplebot?start=ref_42");
    CHECK(l.valid && l.isStart && l.username == "examplebot" && l.parameter == "ref_42");
    l = bt::parseStartLink("t.me/examplebot?start=");
    CHECK(l.valid && l.isStart && l.parameter.empty());
    l = bt::parseStartLink("http://telegram.me/ExampleBot/?start=a%2Bb");
    CHECK(l.valid && l.isStart && l.username == "ExampleBot" && l.parameter == "a+b");
    l = bt::parseStartLink("tg://resolve?domain=examplebot&start=xyz");
    CHECK(l.valid && l.isStart && l.username == "examplebot" && l.parameter == "xyz");
    l = bt::parseStartLink("tg://resolve?domain=examplebot");
    CHECK(l.valid && !l.isStart);
    l = bt::parseStartLink("https://t.me/durov");
    CHECK(l.valid && !l.isStart);
    l = bt::parseStartLink("https://t.me/examplebot?startgroup=1");
    CHECK(l.valid && !l.isStart);
    CHECK(!bt::parseStartLink("https://example.org/?start=1").valid);
    CHECK(!bt::parseStartLink("https://t.me/a?start=1").valid);   // too short
    CHECK(!bt::parseStartLink("https://t.me/+abcdef").valid);     // invite link
    CHECK(!bt::parseStartLink("tg://resolve?domain=1bad&start=1").valid);
    CHECK(!bt::parseStartLink("").valid);
}

void testBotRequestsAndInfo() {
    Json r = bt::buildGetUserFullInfo(55);
    CHECK(r.tdType() == "getUserFullInfo" && num(r, "user_id") == 55);
    r = bt::buildSendBotStartMessage(55, 55, "ref");
    CHECK(r.tdType() == "sendBotStartMessage" && num(r, "bot_user_id") == 55 &&
          num(r, "chat_id") == 55 && str(r, "parameter") == "ref");
    r = bt::buildGetCallbackQueryAnswer(55, 9, "aGVsbG8=");
    CHECK(r.tdType() == "getCallbackQueryAnswer" && num(r, "message_id") == 9);
    CHECK(r.find("payload") && r.find("payload")->tdType() == "callbackQueryPayloadData" &&
          str(*r.find("payload"), "data") == "aGVsbG8=");
    r = bt::buildSearchPublicChat("gif");
    CHECK(r.tdType() == "searchPublicChat" && str(r, "username") == "gif");

    bt::State s;
    Recorder rec;
    telim::data::Chat bot;
    bot.id = 55;
    bot.kind = "Bot";
    bot.historyLoaded = true;
    telim::data::Chat person;
    person.id = 56;
    person.kind = "Chat";
    CHECK(bt::isBotChat(bot) && !bt::isBotChat(person));
    CHECK(bt::botUserIdOf(bot) == 55 && bt::botUserIdOf(person) == 0);
    bt::ensureInfo(s, bot, rec.sender());
    bt::ensureInfo(s, bot, rec.sender());
    bt::ensureInfo(s, person, rec.sender());
    CHECK(rec.sent.size() == 1 && rec.sent[0].tdType() == "getUserFullInfo");
    CHECK(bt::infoFor(s, 55) == nullptr);
    CHECK(bt::applyFrame(s, parse(R"({"@type":"userFullInfo","bot_info":{"@type":"botInfo","short_description":"Short","description":"Long description","menu_button":{"@type":"botMenuButton","text":"Open app","url":"https://example.org/app"},"commands":[{"@type":"botCommand","command":"start","description":"Start"},{"@type":"botCommand","command":"help","description":"Help"},{"@type":"botCommand","command":"","description":"bad"}],"privacy_policy_url":"https://example.org/p"},"@extra":100})"), 0));
    const bt::BotInfo *info = bt::infoFor(s, 55);
    CHECK(info && info->loaded && info->description == "Long description" &&
          info->shortDescription == "Short" && info->menuText == "Open app" &&
          info->menuUrl == "https://example.org/app" && info->commands.size() == 2 &&
          info->commands[1].command == "help" && info->commands[0].botId == 55 &&
          info->privacyPolicyUrl == "https://example.org/p");
    // A user (no bot_info): loaded, empty.
    bt::State s2;
    telim::data::Chat bot2 = bot;
    bot2.id = 57;
    bt::ensureInfo(s2, bot2, rec.sender());
    CHECK(bt::applyFrame(s2, parse("{\"@type\":\"userFullInfo\",\"bot_info\":null,\"@extra\":" + std::to_string(rec.next - 1) + "}"), 0));
    CHECK(bt::infoFor(s2, 57) && bt::infoFor(s2, 57)->loaded && bt::infoFor(s2, 57)->commands.empty());
    // updateUserFullInfo refreshes it (observed, not consumed).
    CHECK(!bt::applyFrame(s, parse(R"({"@type":"updateUserFullInfo","user_id":55,"user_full_info":{"@type":"userFullInfo","bot_info":{"@type":"botInfo","description":"New","commands":[],"menu_button":null}}})"), 0));
    CHECK(bt::infoFor(s, 55)->description == "New" && bt::infoFor(s, 55)->menuUrl.empty());
    // Commands feed the "/" popup through chathelpers::suggest.
    std::vector<telim::chathelpers::BotCommand> cmds(2);
    cmds[0].command = "start";
    cmds[0].description = "Start the bot";
    cmds[1].command = "settings";
    cmds[1].description = "Preferences";
    auto ac = telim::chathelpers::suggest("/se", 3, {}, {}, cmds);
    CHECK(ac.kind == telim::chathelpers::TriggerKind::BotCommand && !ac.matches.empty() &&
          ac.matches[0].insertText == "/settings");
    ac = telim::chathelpers::suggest("/", 1, {}, {}, cmds);
    CHECK(ac.kind == telim::chathelpers::TriggerKind::BotCommand && ac.matches.size() == 2);
}

void testStartButton() {
    bt::State s;
    Recorder rec;
    telim::data::Session session;
    telim::data::Chat bot;
    bot.id = 55;
    bot.kind = "Bot";
    bot.title = "Helper";
    bot.historyLoaded = true;
    session.addChat(bot);
    CHECK(bt::showStartButton(s, *session.chat(55)));
    telim::data::Chat notLoaded = bot;
    notLoaded.historyLoaded = false;
    CHECK(!bt::showStartButton(s, notLoaded));  // unknown yet: no button
    // Live: sendBotStartMessage with an empty parameter.
    int64_t ex = bt::pressStart(s, session, *session.chat(55), rec.sender(), false);
    CHECK(ex == 100 && rec.sent.back().tdType() == "sendBotStartMessage" &&
          str(rec.sent.back(), "parameter").empty());
    // A deep link left a parameter: the button shows even with history,
    // and the parameter is sent once.
    session.addMessage(55, textMsg(1, "hello", false));
    CHECK(!bt::showStartButton(s, *session.chat(55)));
    telim::data::Peer p;
    p.id = 55;
    p.username = "HelperBot";
    p.isBot = true;
    session.upsertPeer(p);
    CHECK(bt::openStartLink(s, bt::parseStartLink("https://t.me/helperbot?start=promo"), session,
                            rec.sender()));
    CHECK(s.openChatRequest == 55 && s.startParameter[55] == "promo");
    CHECK(bt::showStartButton(s, *session.chat(55)));
    bt::pressStart(s, session, *session.chat(55), rec.sender(), false);
    CHECK(str(rec.sent.back(), "parameter") == "promo" && !s.startParameter.count(55));
    // Unknown bot: resolved with searchPublicChat, then opened.
    size_t n = rec.sent.size();
    CHECK(bt::openStartLink(s, bt::parseStartLink("tg://resolve?domain=otherbot&start=x1"),
                            session, rec.sender()));
    CHECK(rec.sent.size() == n + 1 && rec.sent.back().tdType() == "searchPublicChat" &&
          str(rec.sent.back(), "username") == "otherbot");
    int64_t rex = rec.next - 1;
    CHECK(bt::applyFrame(s, parse("{\"@type\":\"chat\",\"id\":77,\"type\":{\"@type\":\"chatTypePrivate\",\"user_id\":77},\"@extra\":" + std::to_string(rex) + "}"), 0));
    CHECK(s.openChatRequest == 77 && s.startParameter[77] == "x1");
    // Unknown username: a toast.
    bt::openStartLink(s, bt::parseStartLink("https://t.me/nosuchbot?start=1"), session, rec.sender());
    CHECK(bt::applyFrame(s, parse("{\"@type\":\"error\",\"code\":400,\"message\":\"USERNAME_NOT_OCCUPIED\",\"@extra\":" + std::to_string(rec.next - 1) + "}"), 0));
    CHECK(!s.toast.empty());
    // Not a start link: not handled.
    CHECK(!bt::openStartLink(s, bt::parseStartLink("https://t.me/durov"), session, rec.sender()));
    // Mock: an echo pair, the reply with the inline keyboard.
    bt::State ms;
    telim::data::Session msess;
    msess.addChat(bot);
    bt::pressStart(ms, msess, *msess.chat(55), nullptr, true);
    const telim::data::Chat *mc = msess.chat(55);
    CHECK(mc->messages.size() == 2 && mc->messages[0].text == "/start" && mc->messages[0].mine);
    CHECK(telim::chathelpers::replyMarkupKind(mc->messages[1].replyMarkupJson) == "inline");
    telim::chathelpers::InlineKeyboard kb =
        telim::chathelpers::parseReplyMarkup(mc->messages[1].replyMarkupJson);
    CHECK(kb.rows.size() == 2 && kb.rows[0][0].type == "callback" &&
          kb.rows[1][0].type == "url" && kb.rows[1][1].type == "switchInline" &&
          kb.rows[1][1].data == "cats");
    telim::chathelpers::InlineKeyboard rk =
        telim::chathelpers::parseReplyMarkup(bt::mockReplyKeyboardJson());
    CHECK(rk.rows.size() == 2 && rk.rows[0].size() == 3 && rk.rows[1][0].type == "webApp" &&
          rk.rows[1][0].url == "https://example.org/app");
    CHECK(telim::chathelpers::replyMarkupKind(bt::mockReplyKeyboardJson()) == "keyboard");
}

void testCallbacks() {
    bt::State s;
    Recorder rec;
    telim::chathelpers::InlineButton b;
    b.type = "callback";
    b.text = "Go";
    b.data = "Z28=";
    int64_t ex = bt::pressCallback(s, 55, 9, b, rec.sender(), false);
    CHECK(ex == 100 && rec.sent[0].tdType() == "getCallbackQueryAnswer" &&
          str(*rec.sent[0].find("payload"), "data") == "Z28=");
    // Toast answer.
    CHECK(bt::applyFrame(s, parse(R"({"@type":"callbackQueryAnswer","text":"Done","show_alert":false,"url":"","@extra":100})"), 0));
    CHECK(s.toast == "Done" && !s.alert.open);
    // Alert answer.
    s.toast.clear();
    bt::pressCallback(s, 55, 9, b, rec.sender(), false);
    CHECK(bt::applyFrame(s, parse(R"({"@type":"callbackQueryAnswer","text":"Careful!","show_alert":true,"url":"","@extra":101})"), 0));
    CHECK(s.alert.open && s.alert.text == "Careful!" && s.toast.empty());
    // URL answer (games): open after a confirm.
    bt::pressCallback(s, 55, 9, b, rec.sender(), false);
    CHECK(bt::applyFrame(s, parse(R"({"@type":"callbackQueryAnswer","text":"","show_alert":false,"url":"https://example.org/game","@extra":102})"), 0));
    CHECK(s.confirm.open && s.confirm.url == "https://example.org/game" && !s.confirm.webApp);
    // Empty answer: nothing shown; error answer: a toast.
    bt::State e;
    bt::pressCallback(e, 55, 9, b, rec.sender(), false);
    CHECK(bt::applyFrame(e, parse("{\"@type\":\"callbackQueryAnswer\",\"text\":\"\",\"show_alert\":false,\"url\":\"\",\"@extra\":" + std::to_string(rec.next - 1) + "}"), 0));
    CHECK(e.toast.empty() && !e.alert.open && !e.confirm.open);
    bt::pressCallback(e, 55, 9, b, rec.sender(), false);
    CHECK(bt::applyFrame(e, parse("{\"@type\":\"error\",\"code\":400,\"message\":\"BOT_RESPONSE_TIMEOUT\",\"@extra\":" + std::to_string(rec.next - 1) + "}"), 0));
    CHECK(e.toast == "The bot didn't respond");
    // Mock answers locally.
    bt::State m;
    bt::pressCallback(m, 55, 9, b, nullptr, true);
    CHECK(m.toast.find("Go") != std::string::npos);
    b.data = "YWxlcnQ=";
    bt::pressCallback(m, 55, 9, b, nullptr, true);
    CHECK(m.alert.open);
    // Unknown @extra: not consumed.
    CHECK(!bt::applyFrame(m, parse(R"({"@type":"callbackQueryAnswer","text":"x","@extra":999})"), 0));
}

void testInlineMode() {
    bt::State s;
    Recorder rec;
    // Not inline: no "@", or no space after the username yet.
    CHECK(!bt::pumpInline(s, "hello", 1, rec.sender(), 0, false));
    CHECK(!bt::pumpInline(s, "@wiki", 1, rec.sender(), 0, false));
    CHECK(rec.sent.empty());
    // "@wiki " resolves the bot first.
    CHECK(bt::pumpInline(s, "@wiki ", 1, rec.sender(), 1000, false));
    CHECK(rec.sent.size() == 1 && rec.sent[0].tdType() == "searchPublicChat" &&
          str(rec.sent[0], "username") == "wiki");
    CHECK(s.inl.open && s.inl.q.loading);
    // Resolving again does not re-send.
    bt::pumpInline(s, "@wiki c", 1, rec.sender(), 1100, false);
    CHECK(rec.sent.size() == 1);
    CHECK(bt::applyFrame(s, parse(R"({"@type":"chat","id":42,"type":{"@type":"chatTypePrivate","user_id":42},"@extra":100})"), 1200));
    CHECK(s.inl.resolved["wiki"] == 42);
    // Debounce: query typed at 1100, nothing before 1500.
    bt::pumpInline(s, "@wiki cats", 1, rec.sender(), 1300, false);
    CHECK(rec.sent.size() == 1);
    bt::pumpInline(s, "@wiki cats", 1, rec.sender(), 1800, false);
    CHECK(rec.sent.size() == 2);
    const Json &q = rec.sent[1];
    CHECK(q.tdType() == "getInlineQueryResults" && num(q, "bot_user_id") == 42 &&
          num(q, "chat_id") == 1 && str(q, "query") == "cats" && str(q, "offset") == "");
    // In flight: not re-sent.
    bt::pumpInline(s, "@wiki cats", 1, rec.sender(), 2500, false);
    CHECK(rec.sent.size() == 2 && s.inl.q.loading);
    CHECK(bt::applyFrame(s, parse(R"({"@type":"inlineQueryResults","inline_query_id":"9001","button":null,"results":[{"@type":"inlineQueryResultArticle","id":"a1","url":"https://e.org/1","title":"Cat","description":"A small animal","thumbnail":null},{"@type":"inlineQueryResultArticle","id":"a2","url":"","title":"Cats musical","description":"","thumbnail":null}],"next_offset":"2","@extra":101})"), 2600));
    const ib::InlineResults *res = bt::currentResults(s);
    CHECK(res && res->results.size() == 2 && res->inlineQueryId == 9001 && res->hasMore());
    CHECK(!s.inl.q.loading);
    // Cached: no new request.
    bt::pumpInline(s, "@wiki cats", 1, rec.sender(), 5000, false);
    CHECK(rec.sent.size() == 2);
    // Next page: offset "2", appended.
    CHECK(bt::requestNextPage(s, 1, rec.sender(), false));
    CHECK(!bt::requestNextPage(s, 1, rec.sender(), false));  // in flight
    CHECK(rec.sent.size() == 3 && str(rec.sent[2], "offset") == "2");
    CHECK(bt::applyFrame(s, parse(R"({"@type":"inlineQueryResults","inline_query_id":"9002","results":[{"@type":"inlineQueryResultArticle","id":"a3","url":"","title":"Catnip","description":""}],"next_offset":"","@extra":102})"), 3000));
    res = bt::currentResults(s);
    CHECK(res && res->results.size() == 3 && res->results[2].id == "a3" && !res->hasMore() &&
          res->inlineQueryId == 9002);
    CHECK(!bt::requestNextPage(s, 1, rec.sender(), false));  // no more pages
    // The send request for a chosen result.
    Json send = ib::buildSendInlineQueryResultMessage(1, res->inlineQueryId, "a3", false);
    CHECK(send.tdType() == "sendInlineQueryResultMessage" && num(send, "query_id") == 9002 &&
          str(send, "result_id") == "a3");
    // An error answer clears loading silently.
    bt::pumpInline(s, "@wiki dogs", 1, rec.sender(), 10000, false);
    bt::pumpInline(s, "@wiki dogs", 1, rec.sender(), 10500, false);
    CHECK(rec.sent.back().tdType() == "getInlineQueryResults" && str(rec.sent.back(), "query") == "dogs");
    CHECK(bt::applyFrame(s, parse("{\"@type\":\"error\",\"code\":400,\"message\":\"BOT_INLINE_DISABLED\",\"@extra\":" + std::to_string(rec.next - 1) + "}"), 11000));
    CHECK(!s.inl.q.loading && bt::currentResults(s) == nullptr);
    // A username that is not a user: the panel says so, no query.
    size_t n = rec.sent.size();
    bt::pumpInline(s, "@somechannel hi", 1, rec.sender(), 12000, false);
    CHECK(bt::applyFrame(s, parse("{\"@type\":\"chat\",\"id\":-100,\"type\":{\"@type\":\"chatTypeSupergroup\",\"supergroup_id\":5,\"is_channel\":true},\"@extra\":" + std::to_string(rec.next - 1) + "}"), 12100));
    CHECK(s.inl.resolved["somechannel"] == 0);
    bt::pumpInline(s, "@somechannel hi", 1, rec.sender(), 13000, false);
    CHECK(rec.sent.size() == n + 1 && s.inl.open && !s.inl.q.loading);
    // Esc dismisses the panel for this exact draft only.
    s.inl.dismissedFor = "@somechannel hi";
    CHECK(!bt::pumpInline(s, "@somechannel hi", 1, rec.sender(), 13100, false));
    CHECK(bt::pumpInline(s, "@somechannel hi!", 1, rec.sender(), 13200, false));
    // Clearing the draft closes it.
    CHECK(!bt::pumpInline(s, "", 1, rec.sender(), 14000, false) && !s.inl.open);
    // Mock: results at once, paged locally.
    bt::State m;
    CHECK(bt::pumpInline(m, "@telimhelperbot cats", 1, nullptr, 0, true));
    res = bt::currentResults(m);
    CHECK(res && res->results.size() == 5 && res->hasMore());
    CHECK(bt::requestNextPage(m, 1, nullptr, true));
    res = bt::currentResults(m);
    CHECK(res && res->results.size() == 10 && !res->hasMore());
}

// The switch-inline / url / callback button payloads come from the
// keyboard parser main.cpp hands to the bots module.
void testKeyboardParsing() {
    telim::chathelpers::InlineKeyboard kb =
        telim::chathelpers::parseReplyMarkup(bt::mockInlineKeyboardJson());
    CHECK(kb.rows.size() == 2 && kb.rows[0].size() == 2);
    CHECK(kb.rows[0][1].data == "YWxlcnQ=" && kb.rows[1][0].url == "https://telegram.org");
}

}  // namespace

int main() {
    testLanguageDetection();
    testTranslateRequests();
    testTranslateBarRules();
    testTranslateFlowLive();
    testTranslateMock();
    testSpeechParsing();
    testTranscriptionFlow();
    testSponsored();
    testStartLinks();
    testBotRequestsAndInfo();
    testStartButton();
    testCallbacks();
    testInlineMode();
    testKeyboardParsing();
    std::printf("translate_bots: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
