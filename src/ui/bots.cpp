// Telim — batch 10: bots in the chat view. See bots.h.

#include "ui/bots.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <ctime>

#include "ui/fluid/theme.h"

namespace telim::bots {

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

std::string lower(std::string s) {
    for (char &c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

// %XX and '+' decoding for a query value.
std::string urlDecode(const std::string &s) {
    std::string out;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '%' && i + 2 < s.size() && std::isxdigit((unsigned char)s[i + 1]) &&
            std::isxdigit((unsigned char)s[i + 2])) {
            out += (char)std::stoi(s.substr(i + 1, 2), nullptr, 16);
            i += 2;
        } else if (s[i] == '+') {
            out += ' ';
        } else {
            out += s[i];
        }
    }
    return out;
}

std::map<std::string, std::string> parseQuery(const std::string &q) {
    std::map<std::string, std::string> out;
    size_t pos = 0;
    while (pos <= q.size()) {
        size_t amp = q.find('&', pos);
        std::string part = q.substr(pos, amp == std::string::npos ? std::string::npos : amp - pos);
        if (!part.empty()) {
            size_t eq = part.find('=');
            if (eq == std::string::npos) out[part] = "";
            else out[part.substr(0, eq)] = urlDecode(part.substr(eq + 1));
        }
        if (amp == std::string::npos) break;
        pos = amp + 1;
    }
    return out;
}

bool validUsername(const std::string &u) {
    if (u.size() < 4 || u.size() > 32) return false;
    if (!std::isalpha((unsigned char)u[0])) return false;
    for (char c : u)
        if (!(std::isalnum((unsigned char)c) || c == '_')) return false;
    return true;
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

bool queryInFlight(const InlinePanel &p, const std::string &q, bool page) {
    for (const auto &kv : p.queries) {
        if (kv.second != q) continue;
        auto pr = p.pageRequest.find(kv.first);
        bool isPage = pr != p.pageRequest.end() && pr->second;
        if (isPage == page) return true;
    }
    return false;
}

int64_t nextLocalId(const data::Chat &c) {
    int64_t id = 0;
    for (const data::Message &m : c.messages) id = std::max(id, m.id);
    return id + 1;
}

}  // namespace

// ---------------------------------------------------------------- links
StartLink parseStartLink(const std::string &urlIn) {
    StartLink out;
    std::string url = urlIn;
    std::string l = lower(url);
    std::string path, query;
    if (l.rfind("tg://resolve", 0) == 0) {
        size_t q = url.find('?');
        if (q == std::string::npos) return out;
        auto params = parseQuery(url.substr(q + 1));
        out.username = params["domain"];
        if (!validUsername(out.username)) return StartLink{};
        out.valid = true;
        auto st = params.find("start");
        if (st != params.end()) {
            out.isStart = true;
            out.parameter = st->second;
        }
        return out;
    }
    for (const char *prefix : {"https://", "http://", ""}) {
        for (const char *host : {"t.me/", "telegram.me/", "telegram.dog/"}) {
            std::string p = std::string(prefix) + host;
            if (l.rfind(p, 0) == 0) {
                std::string rest = url.substr(p.size());
                size_t q = rest.find('?');
                path = rest.substr(0, q);
                query = q == std::string::npos ? "" : rest.substr(q + 1);
                if (!path.empty() && path.back() == '/') path.pop_back();
                if (!validUsername(path)) return StartLink{};
                out.valid = true;
                out.username = path;
                auto params = parseQuery(query);
                auto st = params.find("start");
                if (st != params.end()) {
                    out.isStart = true;
                    out.parameter = st->second;
                }
                return out;
            }
        }
    }
    return out;
}

// ---------------------------------------------------------------- requests
Json buildGetUserFullInfo(int64_t userId) {
    Json r = obj("getUserFullInfo");
    r.set("user_id", Json::makeInt(userId));
    return r;
}

Json buildSendBotStartMessage(int64_t botUserId, int64_t chatId, const std::string &parameter) {
    Json r = obj("sendBotStartMessage");
    r.set("bot_user_id", Json::makeInt(botUserId));
    r.set("chat_id", Json::makeInt(chatId));
    r.set("parameter", Json::makeStr(parameter));
    return r;
}

Json buildGetCallbackQueryAnswer(int64_t chatId, int64_t messageId, const std::string &data) {
    Json r = obj("getCallbackQueryAnswer");
    r.set("chat_id", Json::makeInt(chatId));
    r.set("message_id", Json::makeInt(messageId));
    Json p = obj("callbackQueryPayloadData");
    p.set("data", Json::makeStr(data));  // bytes: base64, as received
    r.set("payload", std::move(p));
    return r;
}

Json buildSearchPublicChat(const std::string &username) {
    Json r = obj("searchPublicChat");
    r.set("username", Json::makeStr(username));
    return r;
}

// ---------------------------------------------------------------- parsing
BotInfo parseBotInfo(const Json &b) {
    BotInfo info;
    info.loaded = true;
    info.shortDescription = strOf(b, "short_description");
    info.description = strOf(b, "description");
    info.privacyPolicyUrl = strOf(b, "privacy_policy_url");
    if (const Json *mb = b.find("menu_button"); mb && mb->isObject()) {
        info.menuText = strOf(*mb, "text");
        info.menuUrl = strOf(*mb, "url");
    }
    if (const Json *cmds = b.find("commands"); cmds && cmds->isArray()) {
        for (const Json &c : cmds->arr) {
            chathelpers::BotCommand bc;
            bc.command = strOf(c, "command");
            bc.description = strOf(c, "description");
            if (!bc.command.empty()) info.commands.push_back(bc);
        }
    }
    return info;
}

// ---------------------------------------------------------------- frames
bool applyFrame(State &s, const Json &frame, int64_t nowMs) {
    const std::string type = frame.tdType();
    const int64_t extra = extraOf(frame);
    if (type == "updateUserFullInfo") {
        int64_t uid = intOf(frame, "user_id");
        if (const Json *fi = frame.find("user_full_info"))
            if (const Json *bi = fi->find("bot_info"); bi && bi->isObject()) {
                s.info[uid] = parseBotInfo(*bi);
                for (chathelpers::BotCommand &c : s.info[uid].commands) c.botId = uid;
            }
        return false;
    }
    if (extra == 0) return false;
    if (auto it = s.pendingInfo.find(extra); it != s.pendingInfo.end()) {
        int64_t uid = it->second;
        s.pendingInfo.erase(it);
        BotInfo info;
        info.loaded = true;
        if (type == "userFullInfo")
            if (const Json *bi = frame.find("bot_info"); bi && bi->isObject())
                info = parseBotInfo(*bi);
        for (chathelpers::BotCommand &c : info.commands) c.botId = uid;
        s.info[uid] = info;
        return true;
    }
    if (auto it = s.pendingCallback.find(extra); it != s.pendingCallback.end()) {
        s.pendingCallback.erase(it);
        if (type == "callbackQueryAnswer") applyCallbackAnswer(s, frame);
        else if (type == "error") s.toast = "The bot didn't respond";
        return true;
    }
    if (auto it = s.inl.resolving.find(extra); it != s.inl.resolving.end()) {
        std::string user = it->second;
        s.inl.resolving.erase(it);
        int64_t uid = 0;
        if (type == "chat")
            if (const Json *t = frame.find("type"); t && t->tdType() == "chatTypePrivate")
                uid = intOf(*t, "user_id");
        s.inl.resolved[user] = uid;
        return true;
    }
    if (auto it = s.pendingResolveStart.find(extra); it != s.pendingResolveStart.end()) {
        std::string param = it->second;
        s.pendingResolveStart.erase(it);
        if (type == "chat") {
            int64_t chatId = intOf(frame, "id");
            s.startParameter[chatId] = param;
            s.openChatRequest = chatId;
        } else {
            s.toast = "That bot doesn't exist";
        }
        return true;
    }
    if (auto it = s.inl.queries.find(extra); it != s.inl.queries.end()) {
        std::string query = it->second;
        bool page = s.inl.pageRequest[extra];
        s.inl.queries.erase(it);
        s.inl.pageRequest.erase(extra);
        if (type == "inlineQueryResults") {
            inline_bots::InlineResults res = inline_bots::parseInlineQueryResults(frame);
            auto ce = s.inl.q.cache.find(query);
            if (page && ce != s.inl.q.cache.end()) {
                for (auto &r : res.results) ce->second.results.results.push_back(r);
                ce->second.results.nextOffset = res.nextOffset;
                ce->second.results.inlineQueryId = res.inlineQueryId;
                ce->second.fetchedAtMs = nowMs;
            } else {
                inline_bots::applyInlineResults(s.inl.q, query, res, nowMs);
            }
        } else {
            inline_bots::onInlineQueryFailed(s.inl.q);
        }
        s.inl.q.loading = queryInFlight(s.inl, s.inl.q.query, false);
        return true;
    }
    return false;
}

// ---------------------------------------------------------------- bot chat
bool isBotChat(const data::Chat &chat) { return chat.kind == "Bot"; }

int64_t botUserIdOf(const data::Chat &chat) { return isBotChat(chat) ? chat.id : 0; }

void ensureInfo(State &s, const data::Chat &chat, const Sender &send) {
    int64_t uid = botUserIdOf(chat);
    if (uid == 0 || s.infoRequested.count(uid)) return;
    s.infoRequested.insert(uid);
    if (!send) return;
    int64_t ex = send(buildGetUserFullInfo(uid));
    if (ex != 0) s.pendingInfo[ex] = uid;
}

const BotInfo *infoFor(const State &s, int64_t botUserId) {
    auto it = s.info.find(botUserId);
    return it == s.info.end() ? nullptr : &it->second;
}

bool showStartButton(const State &s, const data::Chat &chat) {
    if (!isBotChat(chat)) return false;
    if (s.startParameter.count(chat.id)) return true;
    return chat.historyLoaded && chat.messages.empty();
}

int64_t pressStart(State &s, data::Session &session, const data::Chat &chat,
                   const Sender &send, bool mock) {
    std::string param;
    if (auto it = s.startParameter.find(chat.id); it != s.startParameter.end()) {
        param = it->second;
        s.startParameter.erase(it);
    }
    if (mock) {
        data::Chat *c = session.chat(chat.id);
        if (!c) return 0;
        data::Message m;
        m.id = nextLocalId(*c);
        m.text = "/start";
        m.mine = true;
        m.chatId = chat.id;
        m.date = (int64_t)std::time(nullptr);
        m.status = data::Message::Status::Read;
        session.addMessage(chat.id, m);
        data::Message r;
        r.id = m.id + 1;
        r.chatId = chat.id;
        r.date = m.date;
        r.status = data::Message::Status::Sent;
        r.text = param.empty()
                     ? std::string("Hi! I can look up words, convert units and send pictures. "
                                   "Pick something below or type / for commands.")
                     : "Started with parameter \"" + param + "\". Welcome back!";
        r.replyMarkupJson = mockInlineKeyboardJson();
        session.addMessage(chat.id, r);
        return 0;
    }
    if (!send) return 0;
    return send(buildSendBotStartMessage(botUserIdOf(chat), chat.id, param));
}

int64_t pressCallback(State &s, int64_t chatId, int64_t messageId,
                      const chathelpers::InlineButton &b, const Sender &send, bool mock) {
    if (mock) {
        Json a = obj("callbackQueryAnswer");
        if (b.data == "YWxlcnQ=") {  // "alert"
            a.set("text", Json::makeStr("This is an alert from the bot (mock)."));
            a.set("show_alert", Json::makeBool(true));
        } else {
            a.set("text", Json::makeStr("\xE2\x9C\x85 " + b.text + " (mock answer)"));
            a.set("show_alert", Json::makeBool(false));
        }
        a.set("url", Json::makeStr(""));
        applyCallbackAnswer(s, a);
        return 0;
    }
    if (!send) return 0;
    int64_t ex = send(buildGetCallbackQueryAnswer(chatId, messageId, b.data));
    if (ex != 0) s.pendingCallback[ex] = messageId;
    return ex;
}

void applyCallbackAnswer(State &s, const Json &a) {
    std::string t = strOf(a, "text");
    std::string url = strOf(a, "url");
    const Json *al = a.find("show_alert");
    bool alert = al && al->asBool();
    if (!url.empty()) {
        s.confirm.open = true;
        s.confirm.url = url;
        s.confirm.webApp = false;
    }
    if (t.empty()) return;
    if (alert) {
        s.alert.open = true;
        s.alert.text = t;
    } else {
        s.toast = t;
    }
}

bool openStartLink(State &s, const StartLink &link, data::Session &session,
                   const Sender &send) {
    if (!link.valid || !link.isStart) return false;
    std::string u = lower(link.username);
    for (const data::Peer &p : session.peers()) {
        if (!p.isBot || lower(p.username) != u) continue;
        if (session.chat(p.id)) {
            s.startParameter[p.id] = link.parameter;
            s.openChatRequest = p.id;
            return true;
        }
    }
    if (!send) return false;
    int64_t ex = send(buildSearchPublicChat(link.username));
    if (ex == 0) return false;
    s.pendingResolveStart[ex] = link.parameter;
    return true;
}

// ---------------------------------------------------------------- inline mode
void seedMockInline(State &s, const std::string &username, const std::string &query,
                    const std::string &offset) {
    inline_bots::InlineResults res;
    res.inlineQueryId = 77;
    int start = offset.empty() ? 0 : std::atoi(offset.c_str());
    const char *topics[] = {"Overview", "History", "Examples", "Pronunciation", "Synonyms",
                            "Related", "Etymology", "Usage", "Translations", "See also"};
    for (int i = start; i < start + 5 && i < 10; i++) {
        inline_bots::InlineResult r;
        r.id = "mock-" + std::to_string(i);
        r.kind = inline_bots::ResultKind::Article;
        std::string q = query.empty() ? std::string("Trending") : query;
        r.title = q + " \xE2\x80\x94 " + topics[i];
        r.description = "Mock result " + std::to_string(i + 1) + " from @" + username;
        r.url = "https://example.org/" + std::to_string(i);
        r.valid = true;
        res.results.push_back(r);
    }
    res.nextOffset = start == 0 ? "5" : "";
    if (start == 0) {
        inline_bots::applyInlineResults(s.inl.q, query, res, 0);
    } else if (auto ce = s.inl.q.cache.find(query); ce != s.inl.q.cache.end()) {
        for (auto &r : res.results) ce->second.results.results.push_back(r);
        ce->second.results.nextOffset = res.nextOffset;
    }
}

bool pumpInline(State &s, const std::string &draft, int64_t chatId, const Sender &send,
                int64_t nowMs, bool mock) {
    InlinePanel &p = s.inl;
    inline_bots::InlinePrefix pre = inline_bots::parseComposerInlinePrefix(draft);
    if (!pre.isInline || draft.find(' ') == std::string::npos) {
        p.open = false;
        p.dismissedFor.clear();
        return false;
    }
    if (!p.dismissedFor.empty()) {
        if (p.dismissedFor == draft) {
            p.open = false;
            return false;
        }
        p.dismissedFor.clear();
    }
    std::string user = lower(pre.botUsername);
    if (user != p.username) {
        p.username = user;
        p.q = inline_bots::InlineQueryState{};
        p.q.botUsername = pre.botUsername;
        p.queries.clear();
        p.pageRequest.clear();
    }
    p.open = true;
    p.q.chatId = chatId;
    if (pre.query != p.q.query) {
        p.q.query = pre.query;
        p.q.lastKeystrokeMs = nowMs;
    }
    if (mock) {
        if (!inline_bots::queryHasCache(p.q, p.q.query))
            seedMockInline(s, pre.botUsername, p.q.query, "");
        p.q.loading = false;
        return true;
    }
    auto r = p.resolved.find(user);
    if (r == p.resolved.end()) {
        bool resolving = false;
        for (const auto &kv : p.resolving)
            if (kv.second == user) resolving = true;
        if (!resolving && send) {
            int64_t ex = send(buildSearchPublicChat(pre.botUsername));
            if (ex != 0) p.resolving[ex] = user;
        }
        p.q.loading = true;
        return true;
    }
    if (r->second == 0) {
        p.q.loading = false;
        return true;  // the panel says the bot wasn't found
    }
    p.q.botUserId = r->second;
    if (inline_bots::queryHasCache(p.q, p.q.query)) {
        p.q.loading = queryInFlight(p, p.q.query, false);
        return true;
    }
    if (queryInFlight(p, p.q.query, false)) {
        p.q.loading = true;
        return true;
    }
    if (nowMs - p.q.lastKeystrokeMs < inline_bots::kInlineDebounceMs) {
        p.q.loading = true;
        return true;
    }
    if (send) {
        int64_t ex = send(inline_bots::buildGetInlineQueryResults(p.q.botUserId, chatId,
                                                                   p.q.query, ""));
        if (ex != 0) {
            p.queries[ex] = p.q.query;
            p.pageRequest[ex] = false;
            p.q.lastRequestMs = nowMs;
        }
    }
    p.q.loading = true;
    return true;
}

bool requestNextPage(State &s, int64_t chatId, const Sender &send, bool mock) {
    InlinePanel &p = s.inl;
    const inline_bots::CacheEntry *e = inline_bots::queryCacheLookup(p.q, p.q.query);
    if (!e || e->results.nextOffset.empty()) return false;
    if (mock) {
        seedMockInline(s, p.q.botUsername, p.q.query, e->results.nextOffset);
        return true;
    }
    if (queryInFlight(p, p.q.query, true) || !send || p.q.botUserId == 0) return false;
    int64_t ex = send(inline_bots::buildGetInlineQueryResults(p.q.botUserId, chatId, p.q.query,
                                                               e->results.nextOffset));
    if (ex == 0) return false;
    p.queries[ex] = p.q.query;
    p.pageRequest[ex] = true;
    return true;
}

const inline_bots::InlineResults *currentResults(const State &s) {
    const inline_bots::CacheEntry *e = inline_bots::queryCacheLookup(s.inl.q, s.inl.q.query);
    return e ? &e->results : nullptr;
}

std::string mockInlineKeyboardJson() {
    // "YWxlcnQ=" = base64("alert"); "aGVsbG8=" = base64("hello").
    return R"({"@type":"replyMarkupInlineKeyboard","rows":[)"
           R"([{"@type":"inlineKeyboardButton","text":"Say hello","type":{"@type":"inlineKeyboardButtonTypeCallback","data":"aGVsbG8="}},)"
           R"({"@type":"inlineKeyboardButton","text":"Show alert","type":{"@type":"inlineKeyboardButtonTypeCallback","data":"YWxlcnQ="}}],)"
           R"([{"@type":"inlineKeyboardButton","text":"Open website","type":{"@type":"inlineKeyboardButtonTypeUrl","url":"https://telegram.org"}},)"
           R"({"@type":"inlineKeyboardButton","text":"Share","type":{"@type":"inlineKeyboardButtonTypeSwitchInline","query":"cats","target_chat":{"@type":"targetChatChosen"}}}]]})";
}

std::string mockReplyKeyboardJson() {
    return R"({"@type":"replyMarkupShowKeyboard","rows":[)"
           R"([{"@type":"keyboardButton","text":"Weather","type":{"@type":"keyboardButtonTypeText"}},)"
           R"({"@type":"keyboardButton","text":"News","type":{"@type":"keyboardButtonTypeText"}},)"
           R"({"@type":"keyboardButton","text":"Settings","type":{"@type":"keyboardButtonTypeText"}}],)"
           R"([{"@type":"keyboardButton","text":"Open app","type":{"@type":"keyboardButtonTypeWebApp","url":"https://example.org/app"}}]],)"
           R"("resize_keyboard":true,"one_time":false,"is_persistent":false,"input_field_placeholder":""})";
}

// ---------------------------------------------------------------- UI
InlinePick drawInlinePanel(cui_ctx *ui, State &s, bool dark) {
    InlinePick pick;
    InlinePanel &p = s.inl;
    if (!p.open) return pick;
    const ::fluid::FluidPalette &pal = ::fluid::fluid_palette(dark);
    cui_box outer{};
    outer.width = CUI_FILL;
    outer.pad_left = 16;
    outer.pad_right = 16;
    outer.pad_top = 4;
    cui_box_begin(ui, &outer);
    cui_box card{};
    card.dir = CUI_COLUMN;
    card.width = CUI_FILL;
    card.pad = 6;
    card.gap = 2;
    card.radius = 12;
    card.bg = CUI_RGB(pal.surface);
    card.border = 1;
    card.border_color = CUI_RGB(pal.line);
    card.elevation = CUI_ELEVATION_RAISED;
    cui_column_begin(ui, &card);
    {
        cui_box hdr{};
        hdr.dir = CUI_ROW;
        hdr.width = CUI_FILL;
        hdr.pad_left = 8;
        hdr.gap = 8;
        hdr.align = CUI_ALIGN_CENTER;
        cui_row_begin(ui, &hdr);
        std::string title = "@" + p.q.botUsername;
        text(ui, title.c_str(), CUI_FONT_MEDIUM, 13, CUI_COLOR_ACCENT, true, CUI_FIT);
        if (p.q.loading) text(ui, "Loading\xE2\x80\xA6", CUI_FONT_BODY, 12,
                              CUI_COLOR_TEXT_SECONDARY, true, CUI_FIT);
        cui_spacer(ui);
        cui_button_opts xo{};
        xo.variant = CUI_BUTTON_GHOST;
        xo.size = CUI_SIZE_SM;
        xo.tooltip = "Close (Esc)";
        if (cui_icon_button_ex(ui, CUI_ICON_X, &xo) || cui_key_pressed(ui, CUI_KEY_ESCAPE))
            pick.close = true;
        cui_box_end(ui);
    }
    auto r = p.resolved.find(p.username);
    const inline_bots::InlineResults *res = currentResults(s);
    if (r != p.resolved.end() && r->second == 0) {
        text(ui, "No bot with this username supports inline mode.", CUI_FONT_BODY, 13,
             CUI_COLOR_TEXT_SECONDARY, false, CUI_FILL);
    } else if (res) {
        if (!res->buttonText.empty()) {
            cui_button_opts bo{};
            bo.variant = CUI_BUTTON_GHOST;
            bo.full_width = true;
            bo.color = CUI_COLOR_ACCENT;
            if (cui_button_ex(ui, res->buttonText.c_str(), &bo)) pick.switchPm = true;
        }
        if (res->results.empty()) {
            text(ui, "No results.", CUI_FONT_BODY, 13, CUI_COLOR_TEXT_SECONDARY, false,
                 CUI_FILL);
        } else {
            float h = std::min(5.0f, (float)res->results.size()) * 54.0f + 8;
            cui_scroll_opts so{};
            so.id = "inline-bot-results";
            so.width = CUI_FILL;
            so.height = CUI_PX(h);
            cui_scroll_begin(ui, &so);
            for (size_t i = 0; i < res->results.size(); i++) {
                const inline_bots::InlineResult &it = res->results[i];
                using RK = inline_bots::ResultKind;
                cui_list_item_opts lo{};
                lo.icon = it.kind == RK::Photo       ? CUI_ICON_IMAGE
                          : it.kind == RK::Animation ? CUI_ICON_PLAY
                          : it.kind == RK::Video     ? CUI_ICON_VIDEO
                          : it.kind == RK::Audio || it.kind == RK::VoiceNote ? CUI_ICON_MUSIC
                          : it.kind == RK::Document  ? CUI_ICON_FILE
                          : it.kind == RK::Location || it.kind == RK::Venue ? CUI_ICON_MAP_PIN
                          : it.kind == RK::Contact   ? CUI_ICON_USER
                          : it.kind == RK::Sticker   ? CUI_ICON_SMILE
                                                     : CUI_ICON_FILE_TEXT;
                lo.subtitle = it.description.empty() ? nullptr : it.description.c_str();
                std::string title = it.title.empty()
                                        ? std::string(inline_bots::resultKindName(it.kind))
                                        : it.title;
                cui_push_id(ui, it.id.c_str());
                bool clicked = cui_list_item_ex(ui, title.c_str(), &lo);
                cui_pop_id(ui);
                if (clicked && it.valid) {
                    pick.chosen = true;
                    pick.queryId = res->inlineQueryId;
                    pick.resultId = it.id;
                    pick.title = title;
                }
            }
            if (res->hasMore()) {
                cui_button_opts mo{};
                mo.variant = CUI_BUTTON_GHOST;
                mo.full_width = true;
                if (cui_button_ex(ui, "Load more", &mo)) pick.loadMore = true;
            }
            cui_scroll_end(ui);
        }
    } else if (!p.q.loading) {
        text(ui, "Type a query for the bot.", CUI_FONT_BODY, 13, CUI_COLOR_TEXT_SECONDARY,
             false, CUI_FILL);
    }
    cui_box_end(ui);  // card
    cui_box_end(ui);  // outer
    return pick;
}

bool drawInfoCard(cui_ctx *ui, State &s, const data::Chat &chat, bool dark) {
    if (!isBotChat(chat) || !chat.messages.empty()) return false;
    const ::fluid::FluidPalette &pal = ::fluid::fluid_palette(dark);
    const BotInfo *info = infoFor(s, botUserIdOf(chat));
    cui_box area{};
    area.dir = CUI_COLUMN;
    area.width = CUI_FILL;
    area.height = CUI_FILL;
    area.align = CUI_ALIGN_CENTER;
    area.justify = CUI_JUSTIFY_CENTER;
    area.pad = 24;
    cui_column_begin(ui, &area);
    cui_box card{};
    card.dir = CUI_COLUMN;
    card.width = CUI_PX(360);
    card.pad = 20;
    card.gap = 10;
    card.radius = 16;
    card.align = CUI_ALIGN_CENTER;
    card.bg = CUI_RGB(pal.surface);
    card.border = 1;
    card.border_color = CUI_RGB(pal.line);
    cui_column_begin(ui, &card);
    cui_avatar_opts ao{};
    ao.size = 72;
    cui_avatar_ex(ui, chat.title.c_str(), &ao);
    text(ui, chat.title.c_str(), CUI_FONT_MEDIUM, 17, CUI_COLOR_FOREGROUND, true, CUI_FIT);
    text(ui, "What can this bot do?", CUI_FONT_MEDIUM, 14, CUI_COLOR_ACCENT, true, CUI_FIT);
    std::string desc;
    if (!info || !info->loaded) desc = "Loading\xE2\x80\xA6";
    else if (!info->description.empty()) desc = info->description;
    else if (!info->shortDescription.empty()) desc = info->shortDescription;
    else desc = "This bot has no description.";
    cui_text_opts to{};
    to.size = 14;
    to.color = CUI_RGB(pal.text);
    to.width = CUI_FILL;
    to.align = CUI_TEXT_CENTER;
    cui_text_ex(ui, desc.c_str(), &to);
    if (info && !info->commands.empty()) {
        std::string n = std::to_string(info->commands.size()) +
                        (info->commands.size() == 1 ? " command" : " commands") +
                        " \xC2\xB7 type / to see them";
        text(ui, n.c_str(), CUI_FONT_BODY, 12, CUI_COLOR_TEXT_SECONDARY, true, CUI_FIT);
    }
    cui_box_end(ui);
    cui_box_end(ui);
    return true;
}

bool drawStartBar(cui_ctx *ui, bool dark, bool restart) {
    const ::fluid::FluidPalette &pal = ::fluid::fluid_palette(dark);
    cui_box row{};
    row.dir = CUI_ROW;
    row.width = CUI_FILL;
    row.pad_left = 16;
    row.pad_right = 16;
    row.pad_top = 6;
    row.pad_bottom = 14;
    row.bg = CUI_RGB(pal.chat);
    cui_row_begin(ui, &row);
    cui_button_opts bo{};
    bo.variant = CUI_BUTTON_PRIMARY;
    bo.full_width = true;
    bo.size = CUI_SIZE_LG;
    bool pressed = cui_button_ex(ui, restart ? "Restart bot" : "Start", &bo);
    cui_box_end(ui);
    return pressed;
}

int drawMenuButton(cui_ctx *ui, const BotInfo &info, bool dark) {
    (void)dark;
    cui_box wrap{};
    wrap.height = CUI_PX(52);
    wrap.align = CUI_ALIGN_CENTER;
    wrap.justify = CUI_JUSTIFY_CENTER;
    cui_box_begin(ui, &wrap);
    int out = 0;
    if (!info.menuUrl.empty()) {
        cui_button_opts bo{};
        bo.variant = CUI_BUTTON_PRIMARY;
        bo.icon = CUI_ICON_MENU;
        bo.tooltip = "Opens in your browser";
        std::string label = info.menuText.empty() ? std::string("Open") : info.menuText;
        if (cui_button_ex(ui, label.c_str(), &bo)) out = 2;
    } else if (!info.commands.empty()) {
        cui_button_opts bo{};
        bo.variant = CUI_BUTTON_SECONDARY;
        bo.icon = CUI_ICON_MENU;
        bo.tooltip = "Bot commands";
        if (cui_button_ex(ui, "Menu", &bo)) out = 1;
    }
    cui_box_end(ui);
    return out;
}

std::string drawUrlConfirm(cui_ctx *ui, State &s) {
    std::string open;
    if (!s.confirm.open) return open;
    bool isOpen = true;
    cui_dialog_opts d{};
    d.width = 420;
    if (cui_dialog_begin(ui, s.confirm.webApp ? "Open Mini App?" : "Open this link?", &isOpen,
                         &d)) {
        text(ui, s.confirm.url.c_str(), CUI_FONT_BODY, 14, CUI_COLOR_ACCENT, false, CUI_FILL);
        if (s.confirm.webApp)
            cui_muted(ui, "Telim has no built-in web view, so the Mini App opens in your "
                          "browser and can't use Telegram features there.");
        cui_box row{};
        row.dir = CUI_ROW;
        row.width = CUI_FILL;
        row.gap = 8;
        row.justify = CUI_JUSTIFY_END;
        cui_row_begin(ui, &row);
        cui_button_opts co{};
        co.variant = CUI_BUTTON_GHOST;
        if (cui_button_ex(ui, "Cancel", &co)) isOpen = false;
        cui_button_opts oo{};
        oo.variant = CUI_BUTTON_PRIMARY;
        oo.icon_right = CUI_ICON_EXTERNAL_LINK;
        if (cui_button_ex(ui, "Open", &oo)) {
            open = s.confirm.url;
            isOpen = false;
        }
        cui_box_end(ui);
        cui_dialog_end(ui);
    }
    if (!isOpen) s.confirm = UrlConfirm{};
    return open;
}

void drawAlert(cui_ctx *ui, State &s) {
    if (!s.alert.open) return;
    bool isOpen = true;
    cui_dialog_opts d{};
    d.width = 380;
    if (cui_dialog_begin(ui, "Bot", &isOpen, &d)) {
        text(ui, s.alert.text.c_str(), CUI_FONT_BODY, 14, CUI_COLOR_FOREGROUND, false, CUI_FILL);
        cui_button_opts bo{};
        bo.variant = CUI_BUTTON_PRIMARY;
        if (cui_button_ex(ui, "OK", &bo)) isOpen = false;
        cui_dialog_end(ui);
    }
    if (!isOpen) s.alert = Alert{};
}

}  // namespace telim::bots
