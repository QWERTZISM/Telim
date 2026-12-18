// Telim — batch 10: translation, transcription, sponsored messages.
// See msg_extras.h for the design and the TDLib references.

#include "ui/msg_extras.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

#include "api/managers.h"
#include "ui/fluid/theme.h"

namespace telim::msgx {

namespace {

Json obj(const char *type) {
    Json j = Json::makeObj();
    j.set("@type", Json::makeStr(type));
    return j;
}

int64_t extraOf(const Json &frame) {
    const Json *e = frame.find("@extra");
    return e ? e->asInt() : 0;
}

std::string strOf(const Json &j, const char *k) {
    const Json *v = j.find(k);
    return v ? v->asString() : std::string();
}

int64_t intOf(const Json &j, const char *k) {
    const Json *v = j.find(k);
    return v ? v->asInt() : 0;
}

bool boolOf(const Json &j, const char *k) {
    const Json *v = j.find(k);
    return v && v->asBool();
}

// Decode one UTF-8 code point at i (advances i); invalid bytes -> 0xFFFD.
uint32_t nextCodepoint(const std::string &s, size_t &i) {
    unsigned char c = (unsigned char)s[i];
    uint32_t cp = 0;
    int extra = 0;
    if (c < 0x80) { cp = c; }
    else if ((c >> 5) == 6) { cp = c & 0x1F; extra = 1; }
    else if ((c >> 4) == 14) { cp = c & 0x0F; extra = 2; }
    else if ((c >> 3) == 30) { cp = c & 0x07; extra = 3; }
    else { i++; return 0xFFFD; }
    i++;
    for (int k = 0; k < extra; k++) {
        if (i >= s.size() || (((unsigned char)s[i]) & 0xC0) != 0x80) return 0xFFFD;
        cp = (cp << 6) | (((unsigned char)s[i]) & 0x3F);
        i++;
    }
    return cp;
}

bool inRange(uint32_t c, uint32_t a, uint32_t b) { return c >= a && c <= b; }

std::string lowerAscii(std::string s) {
    for (char &c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

struct Stopwords {
    const char *lang;
    std::vector<const char *> words;
};

const std::vector<Stopwords> &stopwords() {
    static const std::vector<Stopwords> k = {
        {"en", {"the", "and", "is", "are", "you", "to", "of", "in", "it", "for", "this",
                "that", "with", "on", "be", "have", "was", "what", "we", "will", "i", "my",
                "your", "not", "at", "see", "just", "new"}},
        {"es", {"el", "la", "los", "las", "que", "y", "es", "un", "una", "por", "para",
                "con", "del", "se", "no", "al", "lo", "como", "m\xC3\xA1s", "est\xC3\xA1",
                "todos", "pero", "os", "nos", "en", "de"}},
        {"de", {"der", "die", "das", "und", "ist", "nicht", "ich", "du", "sie", "ein",
                "eine", "mit", "auf", "f\xC3\xBCr", "zu", "den", "dem", "auch", "wir",
                "es", "sind", "noch"}},
        {"fr", {"le", "la", "les", "et", "est", "un", "une", "des", "du", "que", "pour",
                "pas", "avec", "dans", "sur", "vous", "je", "ce", "nous", "sont", "mais",
                "de"}},
        {"it", {"il", "la", "che", "di", "e", "\xC3\xA8", "un", "una", "per", "non", "con",
                "del", "della", "sono", "gli", "ma", "anche", "questo"}},
        {"pt", {"o", "a", "os", "as", "que", "e", "\xC3\xA9", "um", "uma", "para", "com",
                "n\xC3\xA3o", "do", "da", "em", "por", "mais", "voc\xC3\xAA", "de"}},
    };
    return k;
}

void setTranscriptFromResult(State &s, int64_t chatId, int64_t messageId, const Json &content) {
    const std::string t = content.tdType();
    const Json *media = nullptr;
    if (t == "messageVoiceNote") media = content.find("voice_note");
    else if (t == "messageVideoNote") media = content.find("video_note");
    if (!media) return;
    const Json *r = media->find("speech_recognition_result");
    if (!r || r->isNull()) return;
    Transcript tr = parseSpeechResult(*r);
    if (tr.state == 0) return;
    std::string key = messageKey(chatId, messageId);
    auto it = s.transcripts.find(key);
    if (it != s.transcripts.end()) tr.expanded = it->second.expanded;
    s.transcripts[key] = tr;
}

void observeMessage(State &s, const Json &m) {
    const Json *content = m.find("content");
    if (!content) return;
    setTranscriptFromResult(s, intOf(m, "chat_id"), intOf(m, "id"), *content);
}

void observeChat(State &s, const Json &chat) {
    const Json *t = chat.find("is_translatable");
    if (!t) return;
    ChatTranslate &c = s.chats[intOf(chat, "id")];
    c.known = true;
    c.translatable = t->asBool();
}

std::string speechErrorText(const State &s, const std::string &message) {
    std::string up = message;
    for (char &c : up) c = (char)std::toupper((unsigned char)c);
    if (up.find("PREMIUM") != std::string::npos ||
        (s.trial.known && s.trial.leftCount <= 0))
        return "Transcription needs Telegram Premium (this week's free tries are used up)";
    if (message.empty()) return "Couldn't transcribe this message";
    return "Couldn't transcribe: " + message;
}

void text(cui_ctx *ui, const char *s, cui_font font, float size, cui_color color, bool nowrap,
          cui_size width) {
    cui_text_opts o{};
    o.font = font;
    o.size = size;
    o.color = color;
    o.nowrap = nowrap;
    o.width = width;
    cui_text_ex(ui, s, &o);
}

}  // namespace

// ---------------------------------------------------------------- language
std::string detectLanguage(const std::string &textIn) {
    int latin = 0, cyr = 0, ukr = 0, arab = 0, fa = 0, heb = 0, greek = 0, hangul = 0,
        kana = 0, han = 0, thai = 0, deva = 0, geo = 0, arm = 0, letters = 0;
    int es = 0, de = 0, fr = 0, pt = 0;  // accent hints
    for (size_t i = 0; i < textIn.size();) {
        uint32_t c = nextCodepoint(textIn, i);
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || inRange(c, 0xC0, 0x24F)) {
            if (c == 0xD7 || c == 0xF7) continue;
            latin++;
            if (c == 0xF1 || c == 0xD1) es++;
            if (c == 0xDF || c == 0xE4 || c == 0xF6 || c == 0xFC) de++;
            if (c == 0xE7 || c == 0xE8 || c == 0xEA || c == 0xE0 || c == 0x153) fr++;
            if (c == 0xE3 || c == 0xF5) pt++;
        } else if (c == 0xBF || c == 0xA1) {
            es += 2;  // ¿ ¡
            continue;
        } else if (inRange(c, 0x400, 0x4FF)) {
            cyr++;
            if (c == 0x456 || c == 0x457 || c == 0x454 || c == 0x491 || c == 0x406 ||
                c == 0x407 || c == 0x404 || c == 0x490)
                ukr++;
        } else if (inRange(c, 0x600, 0x6FF) || inRange(c, 0x750, 0x77F) ||
                   inRange(c, 0xFB50, 0xFDFF) || inRange(c, 0xFE70, 0xFEFF)) {
            if (inRange(c, 0x660, 0x669) || inRange(c, 0x6F0, 0x6F9) || c == 0x60C ||
                c == 0x61F || c == 0x61B)
                continue;  // digits / punctuation
            arab++;
            if (c == 0x67E || c == 0x686 || c == 0x698 || c == 0x6AF || c == 0x6CC ||
                c == 0x6A9)
                fa++;
        } else if (inRange(c, 0x590, 0x5FF)) {
            heb++;
        } else if (inRange(c, 0x370, 0x3FF)) {
            greek++;
        } else if (inRange(c, 0xAC00, 0xD7AF) || inRange(c, 0x1100, 0x11FF)) {
            hangul++;
        } else if (inRange(c, 0x3040, 0x30FF)) {
            kana++;
        } else if (inRange(c, 0x4E00, 0x9FFF)) {
            han++;
        } else if (inRange(c, 0xE00, 0xE7F)) {
            thai++;
        } else if (inRange(c, 0x900, 0x97F)) {
            deva++;
        } else if (inRange(c, 0x10A0, 0x10FF)) {
            geo++;
        } else if (inRange(c, 0x530, 0x58F)) {
            arm++;
        } else {
            continue;
        }
        letters++;
    }
    if (letters < 3) return "";
    auto dominant = [&](int n) { return n * 10 >= letters * 6; };
    if (dominant(arab)) return fa > 0 ? "fa" : "ar";
    if (dominant(cyr)) return ukr > 0 ? "uk" : "ru";
    if (dominant(heb)) return "he";
    if (dominant(greek)) return "el";
    if (dominant(hangul)) return "ko";
    if (kana > 0 && dominant(kana + han)) return "ja";
    if (dominant(han)) return "zh-CN";
    if (dominant(thai)) return "th";
    if (dominant(deva)) return "hi";
    if (dominant(geo)) return "ka";
    if (dominant(arm)) return "hy";
    if (!dominant(latin)) return "";
    // Latin script: common words + accent hints.
    std::map<std::string, int> score;
    score["es"] = es * 2;
    score["de"] = de * 2;
    score["fr"] = fr;
    score["pt"] = pt * 2;
    std::string word;
    auto flush = [&]() {
        if (word.empty()) return;
        std::string w = lowerAscii(word);
        for (const Stopwords &sw : stopwords())
            for (const char *x : sw.words)
                if (w == x) score[sw.lang]++;
        word.clear();
    };
    for (size_t i = 0; i < textIn.size(); i++) {
        unsigned char c = (unsigned char)textIn[i];
        if (std::isalpha(c) || c >= 0x80) word += (char)c;
        else flush();
    }
    flush();
    std::string best;
    int bestScore = 0, second = 0;
    for (const auto &kv : score) {
        if (kv.second > bestScore) {
            second = bestScore;
            bestScore = kv.second;
            best = kv.first;
        } else if (kv.second > second) {
            second = kv.second;
        }
    }
    if (best.empty()) {
        // Plain words but none of the common ones: English is the
        // likeliest only when nothing else scored at all.
        return "";
    }
    if (bestScore == second) return "";
    return best;
}

std::string chatLanguage(const data::Chat &chat) {
    std::string all;
    int n = 0;
    bool anyIncoming = false;
    for (const data::Message &m : chat.messages)
        if (!m.mine) anyIncoming = true;
    for (auto it = chat.messages.rbegin(); it != chat.messages.rend() && n < 20; ++it) {
        if (anyIncoming && it->mine) continue;
        const std::string &t = it->hasMedia() ? it->media.caption : it->text;
        if (t.empty()) continue;
        all += t;
        all += ' ';
        n++;
    }
    return detectLanguage(all);
}

std::string languageName(const std::string &code) {
    std::string n = api::translateLanguageName(code);
    return n.empty() ? code : n;
}

std::string encodeLanguageList(const std::vector<std::string> &codes) {
    std::string out;
    for (const std::string &c : codes) {
        if (c.empty()) continue;
        if (!out.empty()) out += ',';
        out += c;
    }
    return out;
}

std::vector<std::string> decodeLanguageList(const std::string &s) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) {
        if (c == ',') {
            if (!cur.empty() && std::find(out.begin(), out.end(), cur) == out.end())
                out.push_back(cur);
            cur.clear();
        } else if (!std::isspace((unsigned char)c)) {
            cur += c;
        }
    }
    if (!cur.empty() && std::find(out.begin(), out.end(), cur) == out.end()) out.push_back(cur);
    return out;
}

// ---------------------------------------------------------------- keys
std::string messageKey(int64_t chatId, int64_t messageId) {
    return std::to_string(chatId) + ":" + std::to_string(messageId);
}

std::string translationKey(int64_t chatId, int64_t messageId, const std::string &lang) {
    return messageKey(chatId, messageId) + ":" + lang;
}

std::string targetFor(const State &s, int64_t chatId) {
    auto it = s.chats.find(chatId);
    if (it != s.chats.end() && !it->second.target.empty()) return it->second.target;
    return s.settings.target.empty() ? std::string("en") : s.settings.target;
}

// ---------------------------------------------------------------- requests
Json buildTranslateMessageText(int64_t chatId, int64_t messageId, const std::string &lang) {
    Json r = obj("translateMessageText");
    r.set("chat_id", Json::makeInt(chatId));
    r.set("message_id", Json::makeInt(messageId));
    r.set("to_language_code", Json::makeStr(lang));
    r.set("tone", Json::makeStr(""));
    return r;
}

Json buildTranslateText(const std::string &t, const std::string &lang) {
    Json r = obj("translateText");
    Json ft = obj("formattedText");
    ft.set("text", Json::makeStr(t));
    ft.set("entities", Json::makeArr());
    r.set("text", std::move(ft));
    r.set("to_language_code", Json::makeStr(lang));
    r.set("tone", Json::makeStr(""));
    return r;
}

Json buildToggleChatIsTranslatable(int64_t chatId, bool translatable) {
    Json r = obj("toggleChatIsTranslatable");
    r.set("chat_id", Json::makeInt(chatId));
    r.set("is_translatable", Json::makeBool(translatable));
    return r;
}

Json buildRecognizeSpeech(int64_t chatId, int64_t messageId) {
    Json r = obj("recognizeSpeech");
    r.set("chat_id", Json::makeInt(chatId));
    r.set("message_id", Json::makeInt(messageId));
    return r;
}

Json buildGetChatSponsoredMessages(int64_t chatId) {
    Json r = obj("getChatSponsoredMessages");
    r.set("chat_id", Json::makeInt(chatId));
    return r;
}

Json buildViewSponsoredMessages(int64_t chatId, const std::vector<int64_t> &ids) {
    Json r = obj("viewMessages");
    r.set("chat_id", Json::makeInt(chatId));
    Json arr = Json::makeArr();
    for (int64_t id : ids) arr.push(Json::makeInt(id));
    r.set("message_ids", std::move(arr));
    r.set("source", obj("messageSourceChatHistory"));
    r.set("force_read", Json::makeBool(false));
    return r;
}

Json buildClickChatSponsoredMessage(int64_t chatId, int64_t messageId, bool media) {
    Json r = obj("clickChatSponsoredMessage");
    r.set("chat_id", Json::makeInt(chatId));
    r.set("message_id", Json::makeInt(messageId));
    r.set("is_media_click", Json::makeBool(media));
    r.set("from_fullscreen", Json::makeBool(false));
    return r;
}

Json buildReportChatSponsoredMessage(int64_t chatId, int64_t messageId,
                                     const std::string &optionId) {
    Json r = obj("reportChatSponsoredMessage");
    r.set("chat_id", Json::makeInt(chatId));
    r.set("message_id", Json::makeInt(messageId));
    r.set("option_id", Json::makeStr(optionId));  // bytes: base64 as received
    return r;
}

// ---------------------------------------------------------------- parsing
Transcript parseSpeechResult(const Json &r) {
    Transcript t;
    const std::string type = r.tdType();
    if (type == "speechRecognitionResultPending") {
        t.state = 2;
        t.text = strOf(r, "partial_text");
    } else if (type == "speechRecognitionResultText") {
        t.state = 3;
        t.text = strOf(r, "text");
    } else if (type == "speechRecognitionResultError") {
        t.state = 4;
        const Json *e = r.find("error");
        std::string msg = e ? strOf(*e, "message") : std::string();
        t.text = msg.empty() ? "Couldn't transcribe this message" : "Couldn't transcribe: " + msg;
    }
    return t;
}

SponsoredMessage parseSponsoredMessage(const Json &j) {
    SponsoredMessage m;
    m.messageId = intOf(j, "message_id");
    m.recommended = boolOf(j, "is_recommended");
    m.canBeReported = boolOf(j, "can_be_reported");
    m.title = strOf(j, "title");
    m.buttonText = strOf(j, "button_text");
    m.additionalInfo = strOf(j, "additional_info");
    if (const Json *sp = j.find("sponsor")) {
        m.url = strOf(*sp, "url");
        m.sponsorInfo = strOf(*sp, "info");
    }
    if (const Json *c = j.find("content")) {
        const Json *ft = nullptr;
        if (c->tdType() == "messageText") ft = c->find("text");
        else ft = c->find("caption");
        if (ft) m.text = strOf(*ft, "text");
    }
    return m;
}

// ---------------------------------------------------------------- frames
bool applyFrame(State &s, const Json &frame) {
    const std::string type = frame.tdType();
    const int64_t extra = extraOf(frame);
    if (extra != 0) {
        auto pt = s.pendingTranslate.find(extra);
        if (pt != s.pendingTranslate.end()) {
            Translation &tr = s.translations[pt->second];
            tr.pending = false;
            if (type == "formattedText") {
                tr.text = strOf(frame, "text");
                tr.failed = tr.text.empty();
            } else {
                tr.failed = true;
            }
            s.pendingTranslate.erase(pt);
            return true;
        }
        auto ps = s.pendingTranscribe.find(extra);
        if (ps != s.pendingTranscribe.end()) {
            if (type == "error") {
                Transcript &t = s.transcripts[ps->second];
                t.state = 4;
                t.text = speechErrorText(s, strOf(frame, "message"));
            }
            s.pendingTranscribe.erase(ps);
            return true;
        }
        auto pa = s.pendingSponsored.find(extra);
        if (pa != s.pendingSponsored.end()) {
            ChatSponsored &cs = s.sponsored[pa->second];
            cs.loaded = true;
            if (type == "sponsoredMessages") {
                cs.messagesBetween = (int)intOf(frame, "messages_between");
                cs.messages.clear();
                if (const Json *arr = frame.find("messages"))
                    for (const Json &m : arr->arr) cs.messages.push_back(parseSponsoredMessage(m));
            }
            s.pendingSponsored.erase(pa);
            return true;
        }
        if (extra == s.reportExtra && s.reportExtra != 0) {
            s.reportExtra = 0;
            applyReportResult(s, frame);
            return true;
        }
    }
    if (type == "updateChatIsTranslatable") {
        ChatTranslate &c = s.chats[intOf(frame, "chat_id")];
        c.known = true;
        c.translatable = boolOf(frame, "is_translatable");
        if (!c.translatable) c.enabled = false;
    } else if (type == "chat") {
        observeChat(s, frame);
    } else if (type == "updateNewChat") {
        if (const Json *c = frame.find("chat")) observeChat(s, *c);
    } else if (type == "updateMessageContent") {
        if (const Json *c = frame.find("new_content"))
            setTranscriptFromResult(s, intOf(frame, "chat_id"), intOf(frame, "message_id"), *c);
    } else if (type == "updateNewMessage") {
        if (const Json *m = frame.find("message")) observeMessage(s, *m);
    } else if (type == "message") {
        observeMessage(s, frame);
    } else if (type == "messages" || type == "foundChatMessages") {
        if (const Json *arr = frame.find("messages"))
            for (const Json &m : arr->arr) observeMessage(s, m);
    } else if (type == "updateSpeechRecognitionTrial") {
        s.trial.known = true;
        s.trial.maxMediaDuration = (int)intOf(frame, "max_media_duration");
        s.trial.weeklyCount = (int)intOf(frame, "weekly_count");
        s.trial.leftCount = (int)intOf(frame, "left_count");
        s.trial.nextResetDate = intOf(frame, "next_reset_date");
    }
    return false;
}

// ---------------------------------------------------------------- translation
bool barVisible(const State &s, const data::Chat &chat) {
    if (!s.settings.showBar) return false;
    auto it = s.chats.find(chat.id);
    if (it == s.chats.end() || !it->second.translatable) return false;
    if (it->second.enabled) return true;  // "Show original" stays reachable
    std::string lang = chatLanguage(chat);
    if (lang.empty()) return false;
    if (lang == targetFor(s, chat.id)) return false;
    for (const std::string &c : s.settings.doNotTranslate)
        if (c == lang) return false;
    return true;
}

const std::vector<std::string> &mockSpanishPosts() {
    static const std::vector<std::string> k = {
        "Hola a todos, ya est\xC3\xA1 disponible la nueva versi\xC3\xB3n de la aplicaci\xC3\xB3n.",
        "\xC2\xBFQu\xC3\xA9 os parece el nuevo dise\xC3\xB1o? Contadnos en los comentarios.",
        "Ma\xC3\xB1" "ana publicaremos una gu\xC3\xAD" "a con todas las novedades para escritorio.",
        "Los mensajes de voz ahora se pueden transcribir con un solo clic.",
    };
    return k;
}

std::string mockTranslate(const std::string &t, const std::string &lang) {
    static const char *const kEnglish[] = {
        "Hi everyone, the new version of the app is now available.",
        "What do you think of the new design? Tell us in the comments.",
        "Tomorrow we will publish a guide with all the new desktop features.",
        "Voice messages can now be transcribed with a single click.",
    };
    const auto &src = mockSpanishPosts();
    if (lang == "en")
        for (size_t i = 0; i < src.size(); i++)
            if (t == src[i]) return kEnglish[i];
    return "[MOCK " + lang + "] " + t;
}

int requestVisibleTranslations(State &s, const data::Chat &chat, const Sender &send, bool mock,
                               int limit) {
    const std::string target = targetFor(s, chat.id);
    int requested = 0, seen = 0;
    for (auto it = chat.messages.rbegin(); it != chat.messages.rend() && seen < limit; ++it) {
        const data::Message &m = *it;
        const std::string &src = m.hasMedia() ? m.media.caption : m.text;
        if (src.empty() || m.mine || m.id <= 0) continue;
        seen++;
        std::string lang = detectLanguage(src);
        if (lang == target) continue;
        std::string key = translationKey(chat.id, m.id, target);
        if (s.translations.count(key)) continue;
        Translation &tr = s.translations[key];
        if (mock) {
            tr.text = mockTranslate(src, target);
            tr.mock = true;
        } else if (send) {
            int64_t ex = send(buildTranslateMessageText(chat.id, m.id, target));
            if (ex == 0) {
                s.translations.erase(key);
                continue;
            }
            tr.pending = true;
            s.pendingTranslate[ex] = key;
        }
        requested++;
    }
    return requested;
}

void setChatTranslated(State &s, const data::Chat &chat, bool on, const Sender &send,
                       bool mock) {
    ChatTranslate &c = s.chats[chat.id];
    c.enabled = on;
    if (on) requestVisibleTranslations(s, chat, send, mock);
}

void setChatTarget(State &s, const data::Chat &chat, const std::string &lang,
                   const Sender &send, bool mock) {
    if (lang.empty()) return;
    ChatTranslate &c = s.chats[chat.id];
    c.target = lang;
    c.enabled = true;
    requestVisibleTranslations(s, chat, send, mock);
}

void addDoNotTranslate(State &s, const std::string &lang) {
    if (lang.empty()) return;
    if (std::find(s.settings.doNotTranslate.begin(), s.settings.doNotTranslate.end(), lang) ==
        s.settings.doNotTranslate.end())
        s.settings.doNotTranslate.push_back(lang);
}

// ---------------------------------------------------------------- transcription
bool canTranscribe(const data::Message &m) {
    return (m.media.kind == "voice" || m.media.kind == "videoNote") && m.id > 0 &&
           !m.scheduled;
}

std::string mockTranscript(const data::Message &m) {
    if (m.media.kind == "videoNote")
        return "Quick hello from the trail! The view up here is unreal, wish you were here.";
    return "Hey, just landed. I'll grab a taxi and should be at the hotel in about forty "
           "minutes. Save me a seat at dinner!";
}

void requestTranscription(State &s, int64_t chatId, const data::Message &m, const Sender &send,
                          bool mock) {
    if (!canTranscribe(m)) return;
    std::string key = messageKey(chatId, m.id);
    auto it = s.transcripts.find(key);
    if (it != s.transcripts.end() && it->second.state == 3) {
        it->second.expanded = !it->second.expanded;
        return;
    }
    if (it != s.transcripts.end() && it->second.state == 2) return;  // in flight
    Transcript &t = s.transcripts[key];
    t.expanded = true;
    if (mock) {
        t.state = 3;
        t.text = mockTranscript(m);
        t.mock = true;
        return;
    }
    if (s.trial.known && s.trial.leftCount <= 0 && s.trial.maxMediaDuration > 0 &&
        m.media.duration > s.trial.maxMediaDuration) {
        t.state = 4;
        t.text = speechErrorText(s, "");
        return;
    }
    t.state = 2;
    t.text.clear();
    if (send) {
        int64_t ex = send(buildRecognizeSpeech(chatId, m.id));
        if (ex != 0) s.pendingTranscribe[ex] = key;
    }
}

void toggleTranscript(State &s, int64_t chatId, int64_t messageId) {
    auto it = s.transcripts.find(messageKey(chatId, messageId));
    if (it != s.transcripts.end()) it->second.expanded = !it->second.expanded;
}

history::MessageExtras extrasFor(const State &s, int64_t chatId, const data::Message &m) {
    history::MessageExtras ex;
    auto c = s.chats.find(chatId);
    if (c != s.chats.end() && c->second.enabled) {
        auto t = s.translations.find(translationKey(chatId, m.id, targetFor(s, chatId)));
        if (t != s.translations.end() && !t->second.pending && !t->second.failed &&
            !t->second.text.empty()) {
            ex.replaceText = true;
            ex.text = t->second.text;
        }
    }
    if (canTranscribe(m)) {
        ex.transcribe = 1;
        auto t = s.transcripts.find(messageKey(chatId, m.id));
        if (t != s.transcripts.end() && t->second.state != 0) {
            ex.transcribe = t->second.state;
            ex.transcript = t->second.text;
            ex.expanded = t->second.expanded;
        }
    }
    return ex;
}

// ---------------------------------------------------------------- sponsored
bool wantsSponsored(const State &s, const data::Chat &chat) {
    if (chat.kind != "Channel") return false;
    auto it = s.sponsored.find(chat.id);
    return it == s.sponsored.end() || !it->second.requested;
}

void requestSponsored(State &s, const data::Chat &chat, const Sender &send) {
    ChatSponsored &cs = s.sponsored[chat.id];
    if (cs.requested) return;
    cs.requested = true;
    if (!send) return;
    int64_t ex = send(buildGetChatSponsoredMessages(chat.id));
    if (ex != 0) s.pendingSponsored[ex] = chat.id;
}

const SponsoredMessage *sponsoredFor(const State &s, int64_t chatId) {
    auto it = s.sponsored.find(chatId);
    if (it == s.sponsored.end() || it->second.hidden || it->second.messages.empty())
        return nullptr;
    return &it->second.messages.front();
}

bool markSponsoredViewed(State &s, int64_t chatId, const Sender &send, bool mock) {
    auto it = s.sponsored.find(chatId);
    if (it == s.sponsored.end() || it->second.messages.empty()) return false;
    SponsoredMessage &m = it->second.messages.front();
    if (m.viewed) return false;
    m.viewed = true;
    if (!mock && send) send(buildViewSponsoredMessages(chatId, {m.messageId}));
    return true;
}

void seedMockSponsored(State &s, int64_t chatId) {
    ChatSponsored &cs = s.sponsored[chatId];
    cs.requested = true;
    cs.loaded = true;
    cs.messagesBetween = 20;
    SponsoredMessage m;
    m.messageId = 9001;
    m.canBeReported = true;
    m.title = "Fluid Weekly";
    m.text = "A short weekly newsletter on interface design: patterns, tools and the "
             "teams behind them. (Mock ad for the offline build.)";
    m.buttonText = "View channel";
    m.url = "https://t.me/telegram";
    m.sponsorInfo = "Fluid Weekly Ltd.";
    m.additionalInfo = "Ads are shown in public channels with many subscribers.";
    cs.messages = {m};
}

void applyReportResult(State &s, const Json &r) {
    const std::string type = r.tdType();
    s.report.loading = false;
    if (type == "reportSponsoredResultOptionRequired") {
        s.report.title = strOf(r, "title");
        s.report.options.clear();
        if (const Json *arr = r.find("options"))
            for (const Json &o : arr->arr)
                s.report.options.emplace_back(strOf(o, "id"), strOf(o, "text"));
        s.report.result.clear();
    } else if (type == "reportSponsoredResultOk") {
        s.report.result = "Thanks — the ad was reported and is hidden.";
        s.sponsored[s.report.chatId].hidden = true;
    } else if (type == "reportSponsoredResultAdsHidden") {
        s.report.result = "Ads are hidden for your account.";
        s.sponsored[s.report.chatId].hidden = true;
    } else if (type == "reportSponsoredResultPremiumRequired") {
        s.report.result = "Hiding ads needs Telegram Premium.";
    } else {
        s.report.result = "Couldn't report this ad.";
    }
}

// ---------------------------------------------------------------- UI
BarAction drawTranslateBar(cui_ctx *ui, State &s, const data::Chat &chat, bool dark) {
    BarAction act;
    const ::fluid::FluidPalette &pal = ::fluid::fluid_palette(dark);
    const ChatTranslate &ct = s.chats[chat.id];
    const std::string lang = chatLanguage(chat);
    const std::string target = targetFor(s, chat.id);
    cui_box bar{};
    bar.dir = CUI_ROW;
    bar.width = CUI_FILL;
    bar.height = CUI_PX(40);
    bar.pad_left = 16;
    bar.pad_right = 8;
    bar.gap = 8;
    bar.align = CUI_ALIGN_CENTER;
    bar.bg = CUI_RGB(pal.surface);
    cui_row_begin(ui, &bar);
    cui_spacer(ui);
    std::string label = ct.enabled ? std::string("Show original")
                                   : "Translate to " + languageName(target);
    cui_button_opts bo{};
    bo.variant = CUI_BUTTON_GHOST;
    bo.icon = CUI_ICON_GLOBE;
    bo.color = CUI_COLOR_ACCENT;
    if (cui_button_ex(ui, label.c_str(), &bo)) act.toggle = true;
    cui_spacer(ui);
    cui_menu_opts mo{};
    mo.icon_only = true;
    mo.width = 240;
    if (cui_menu_begin(ui, "Translation options", &mo)) {
        cui_menu_item_opts io{};
        io.icon = CUI_ICON_GLOBE;
        if (cui_menu_item_ex(ui, "Choose another language", &io)) {
            s.langPickerOpen = true;
            s.langPickerChat = chat.id;
        }
        if (!lang.empty()) {
            std::string dnt = "Don't translate " + languageName(lang);
            io.icon = CUI_ICON_EYE_OFF;
            if (cui_menu_item_ex(ui, dnt.c_str(), &io)) act.doNotTranslate = lang;
        }
        cui_menu_separator(ui);
        io.icon = CUI_ICON_X;
        if (cui_menu_item_ex(ui, "Hide translation bar", &io)) act.hide = true;
        cui_menu_end(ui);
    }
    cui_box_end(ui);
    cui_box line{};
    line.width = CUI_FILL;
    line.height = CUI_PX(1);
    line.bg = CUI_RGB(pal.line);
    cui_box_begin(ui, &line);
    cui_box_end(ui);

    if (s.langPickerOpen && s.langPickerChat == chat.id) {
        bool open = true;
        cui_dialog_opts d{};
        d.width = 360;
        if (cui_dialog_begin(ui, "Translate to", &open, &d)) {
            cui_scroll_opts so{};
            so.id = "translate-langs";
            so.width = CUI_FILL;
            so.height = CUI_PX(380);
            cui_scroll_begin(ui, &so);
            for (const std::string &code : api::supportedTranslateLanguages()) {
                cui_list_item_opts lo{};
                lo.trailing = code == target ? "\xE2\x9C\x93" : nullptr;
                cui_push_id(ui, code.c_str());
                if (cui_list_item_ex(ui, languageName(code).c_str(), &lo)) {
                    act.pickLanguage = code;
                    open = false;
                }
                cui_pop_id(ui);
            }
            cui_scroll_end(ui);
            cui_dialog_end(ui);
        }
        if (!open) s.langPickerOpen = false;
    }
    return act;
}

SponsoredAction drawSponsoredCard(cui_ctx *ui, State &s, int64_t chatId, bool dark) {
    SponsoredAction act;
    const SponsoredMessage *m = sponsoredFor(s, chatId);
    if (!m) return act;
    act.messageId = m->messageId;
    const ::fluid::FluidPalette &pal = ::fluid::fluid_palette(dark);
    cui_box outer{};
    outer.dir = CUI_ROW;
    outer.width = CUI_FILL;
    outer.pad_left = 24;
    outer.pad_right = 24;
    outer.pad_top = 4;
    outer.pad_bottom = 4;
    cui_row_begin(ui, &outer);
    cui_box card{};
    card.dir = CUI_COLUMN;
    card.width = CUI_FILL;
    card.max_width = 460;
    card.pad = 12;
    card.gap = 6;
    card.radius = 14;
    card.bg = CUI_RGB(pal.incoming);
    card.border = 1;
    card.border_color = CUI_RGB(pal.line);
    cui_column_begin(ui, &card);
    {
        cui_box hdr{};
        hdr.dir = CUI_ROW;
        hdr.width = CUI_FILL;
        hdr.gap = 8;
        hdr.align = CUI_ALIGN_CENTER;
        cui_row_begin(ui, &hdr);
        cui_box pill{};
        pill.pad_x = 7;
        pill.pad_y = 1;
        pill.radius = 8;
        pill.bg = cui_alpha(CUI_RGB(pal.accent), dark ? 0.25f : 0.12f);
        cui_box_begin(ui, &pill);
        text(ui, m->recommended ? "Recommended" : "Ad", CUI_FONT_MEDIUM, 11, CUI_COLOR_ACCENT,
             true, CUI_FIT);
        cui_box_end(ui);
        text(ui, m->title.c_str(), CUI_FONT_MEDIUM, 14, CUI_COLOR_ACCENT, true, CUI_FILL);
        cui_menu_opts mo{};
        mo.icon_only = true;
        mo.width = 200;
        if (cui_menu_begin(ui, "Ad options", &mo)) {
            cui_menu_item_opts io{};
            io.icon = CUI_ICON_INFO;
            if (cui_menu_item_ex(ui, "About this ad", &io)) act.about = true;
            io.icon = CUI_ICON_EYE_OFF;
            if (cui_menu_item_ex(ui, "Hide", &io)) act.hide = true;
            if (m->canBeReported) {
                io.icon = CUI_ICON_FLAG;
                if (cui_menu_item_ex(ui, "Report ad", &io)) act.report = true;
            }
            cui_menu_end(ui);
        }
        cui_box_end(ui);
    }
    text(ui, m->text.c_str(), CUI_FONT_BODY, 14, CUI_RGB(pal.text), false, CUI_FILL);
    if (!m->buttonText.empty()) {
        cui_button_opts bo{};
        bo.variant = CUI_BUTTON_OUTLINE;
        bo.full_width = true;
        bo.color = CUI_COLOR_ACCENT;
        if (cui_button_ex(ui, m->buttonText.c_str(), &bo)) {
            act.click = true;
            act.url = m->url;
        }
    }
    cui_box_end(ui);  // card
    cui_box_end(ui);  // outer
    return act;
}

std::string drawSponsoredReport(cui_ctx *ui, State &s) {
    std::string chosen;
    if (!s.report.open) return chosen;
    bool open = true;
    cui_dialog_opts d{};
    d.width = 400;
    const char *title = s.report.title.empty() ? "Report ad" : s.report.title.c_str();
    if (cui_dialog_begin(ui, title, &open, &d)) {
        if (s.report.loading) {
            cui_muted(ui, "Loading\xE2\x80\xA6");
        } else if (!s.report.result.empty()) {
            text(ui, s.report.result.c_str(), CUI_FONT_BODY, 14, CUI_COLOR_FOREGROUND, false,
                 CUI_FILL);
            cui_button_opts bo{};
            bo.variant = CUI_BUTTON_PRIMARY;
            if (cui_button_ex(ui, "Done", &bo)) open = false;
        } else {
            for (const auto &o : s.report.options) {
                cui_list_item_opts lo{};
                lo.icon = CUI_ICON_CHEVRON_RIGHT;
                cui_push_id(ui, o.first.c_str());
                if (cui_list_item_ex(ui, o.second.c_str(), &lo)) chosen = o.first;
                cui_pop_id(ui);
            }
        }
        cui_dialog_end(ui);
    }
    if (!open) s.report = SponsoredReport{};
    return chosen;
}

}  // namespace telim::msgx
