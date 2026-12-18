// Telim — notification centre. Fresh code (see notify_center.h).

#include "platform/notify_center.h"

#include <algorithm>
#include <climits>
#include <cstdio>

#include "apiwrap/api_wrap.h"
#include "data/settings_store.h"
#include "tdlib_client.h"

namespace telim::notify {

namespace {

Json obj(const char *type) {
    Json j = Json::makeObj();
    j.set("@type", Json::makeStr(type));
    return j;
}
int64_t num(const Json &j, const char *k, int64_t fb = 0) {
    const Json *v = j.find(k);
    return v ? v->asInt(fb) : fb;
}
bool flag(const Json &j, const char *k, bool fb) {
    const Json *v = j.find(k);
    if (!v) return fb;
    if (v->type == Json::Type::Bool) return v->boolean;
    return v->asInt(fb ? 1 : 0) != 0;
}
int32_t clampMute(int64_t seconds) {
    if (seconds < 0 || seconds > INT32_MAX) return INT32_MAX;
    return (int32_t)seconds;
}
int64_t muteUntilFrom(int64_t muteFor, int64_t now) {
    if (muteFor <= 0) return 0;
    if (muteFor >= INT32_MAX / 2) return INT64_MAX;  // "forever"
    return now + muteFor;
}
std::string trimPreview(const std::string &s) {
    std::string out;
    for (char c : s) out += (c == '\n' || c == '\r') ? ' ' : c;
    if (out.size() > 200) {
        size_t cut = 200;
        while (cut > 0 && ((unsigned char)out[cut] & 0xC0) == 0x80) cut--;
        out = out.substr(0, cut) + "…";
    }
    return out;
}

}  // namespace

const char *scopeType(Scope s) {
    switch (s) {
        case Scope::Groups: return "notificationSettingsScopeGroupChats";
        case Scope::Channels: return "notificationSettingsScopeChannelChats";
        default: return "notificationSettingsScopePrivateChats";
    }
}

Scope scopeForChat(const data::Chat &chat) {
    if (chat.kind == "Group") return Scope::Groups;
    if (chat.kind == "Channel") return Scope::Channels;
    return Scope::Private;
}

ChatNotify parseChatNotify(const Json &s, int64_t now) {
    ChatNotify n;
    if (!s.isObject()) return n;
    n.known = true;
    n.useDefaultMute = flag(s, "use_default_mute_for", true);
    n.muteUntil = muteUntilFrom(num(s, "mute_for"), now);
    n.useDefaultPreview = flag(s, "use_default_show_preview", true);
    n.showPreview = flag(s, "show_preview", true);
    n.useDefaultSound = flag(s, "use_default_sound", true);
    n.soundId = num(s, "sound_id", -1);
    n.useDefaultMentions =
        flag(s, "use_default_disable_mention_notifications", true);
    n.disableMentions = flag(s, "disable_mention_notifications", false);
    return n;
}

ScopeNotify parseScopeNotify(const Json &s, int64_t now) {
    ScopeNotify n;
    if (!s.isObject()) return n;
    n.known = true;
    n.muteUntil = muteUntilFrom(num(s, "mute_for"), now);
    n.showPreview = flag(s, "show_preview", true);
    n.soundId = num(s, "sound_id", -1);
    n.disableMentions = flag(s, "disable_mention_notifications", false);
    n.disablePinned = flag(s, "disable_pinned_message_notifications", false);
    return n;
}

Prefs prefsFromStore(const settings::Store &store) {
    Prefs p;
    p.enabled = store.desktopNotifications();
    p.sound = store.notificationSound();
    p.showSender = store.showSenderName();
    p.showText = store.showMessageText();
    p.dndUntil = store.dndUntil();
    p.volume = store.masterVolume();
    return p;
}

int64_t dndUntilFor(DndPreset preset, int64_t now, int64_t utcOffsetSeconds,
                    int customMinutes) {
    switch (preset) {
        case DndPreset::Off: return 0;
        case DndPreset::OneHour: return now + 3600;
        case DndPreset::EightHours: return now + 8 * 3600;
        case DndPreset::Custom:
            return customMinutes > 0 ? now + (int64_t)customMinutes * 60 : 0;
        case DndPreset::UntilTomorrow: {
            int64_t local = now + utcOffsetSeconds;
            int64_t dayStart = local - ((local % 86400) + 86400) % 86400;
            return dayStart + 86400 + 9 * 3600 - utcOffsetSeconds;
        }
    }
    return 0;
}

bool dndActive(const Prefs &prefs, int64_t now) {
    return prefs.dndUntil > now;
}

std::string dndLabel(int64_t until, int64_t now, int64_t utcOffsetSeconds) {
    if (until <= now) return "";
    int64_t left = until - now;
    char buf[96];
    if (left < 3600) {
        std::snprintf(buf, sizeof buf, "Notifications paused for %lld min",
                      (long long)((left + 59) / 60));
    } else {
        int64_t local = until + utcOffsetSeconds;
        int64_t sec = ((local % 86400) + 86400) % 86400;
        bool sameDay = (now + utcOffsetSeconds) / 86400 == local / 86400;
        std::snprintf(buf, sizeof buf, "Notifications paused until %s%02d:%02d",
                      sameDay ? "" : "tomorrow ", (int)(sec / 3600),
                      (int)((sec % 3600) / 60));
        if (left > 2 * 86400)
            std::snprintf(buf, sizeof buf,
                          "Notifications paused for %lld days",
                          (long long)(left / 86400));
    }
    return buf;
}

const std::vector<MutePreset> &mutePresets() {
    static const std::vector<MutePreset> kPresets = {
        {"Mute for 1 hour", 3600},
        {"Mute for 8 hours", 8 * 3600},
        {"Mute for 1 day", 86400},
        {"Mute for 7 days", 7 * 86400},
        {"Mute forever", -1},
        {"Unmute", 0},
    };
    return kPresets;
}

bool parseIncoming(const Json &m, Incoming &out) {
    if (!m.isObject()) return false;
    out = Incoming{};
    out.chatId = num(m, "chat_id");
    out.messageId = num(m, "id");
    if (out.chatId == 0 || out.messageId == 0) return false;
    out.outgoing = flag(m, "is_outgoing", false);
    out.mention = flag(m, "contains_unread_mention", false);
    out.date = num(m, "date");
    if (const Json *sender = m.find("sender_id")) {
        if (sender->tdType() == "messageSenderUser")
            out.senderUserId = num(*sender, "user_id");
        else if (sender->tdType() == "messageSenderChat")
            out.senderChatId = num(*sender, "chat_id");
    }
    if (const Json *content = m.find("content"))
        out.text = messageContentText(*content);
    return true;
}

const char *skipName(Skip s) {
    switch (s) {
        case Skip::None: return "none";
        case Skip::Disabled: return "disabled";
        case Skip::Outgoing: return "outgoing";
        case Skip::DoNotDisturb: return "dnd";
        case Skip::ChatMuted: return "chat-muted";
        case Skip::ScopeMuted: return "scope-muted";
        case Skip::ChatFocused: return "chat-focused";
        case Skip::AlreadyRead: return "already-read";
        case Skip::Saved: return "saved";
    }
    return "?";
}

Decision Center::decide(const data::Session &session, const Incoming &msg,
                        int64_t now, int64_t focusedChatId) const {
    Decision d;
    auto skip = [&](Skip s) {
        d.show = false;
        d.skip = s;
        return d;
    };
    if (msg.outgoing) return skip(Skip::Outgoing);
    if (!prefs.enabled) return skip(Skip::Disabled);
    if (dndActive(prefs, now)) return skip(Skip::DoNotDisturb);
    if (msg.chatId == focusedChatId) return skip(Skip::ChatFocused);
    const data::Chat *chat = session.chat(msg.chatId);
    if (chat) {
        if (chat->kind == "Saved") return skip(Skip::Saved);
        if (chat->lastReadInbox >= msg.messageId) return skip(Skip::AlreadyRead);
    }
    Scope scope = chat ? scopeForChat(*chat) : Scope::Private;
    const ScopeNotify &sc = scopes[(int)scope];
    auto cit = chats.find(msg.chatId);
    const ChatNotify *cn = cit != chats.end() ? &cit->second : nullptr;

    bool muted = false;
    bool chatLevel = false;
    if (cn && cn->known && !cn->useDefaultMute) {
        muted = cn->muteUntil > now;
        chatLevel = true;
    } else if (!cn && chat && chat->mute != data::Chat::Mute::Unknown) {
        // Mock / no raw settings: Session's flattened mute.
        muted = chat->mute == data::Chat::Mute::Muted &&
                (chat->muteUntil == 0 || chat->muteUntil > now);
        chatLevel = true;
    } else {
        muted = sc.muteUntil > now;
    }
    if (muted && msg.mention) {
        bool mentionsOff = (cn && cn->known && !cn->useDefaultMentions)
                               ? cn->disableMentions
                               : sc.disableMentions;
        if (!mentionsOff) muted = false;
    }
    if (muted) return skip(chatLevel ? Skip::ChatMuted : Skip::ScopeMuted);

    d.show = true;
    d.preview = prefs.showText &&
                ((cn && cn->known && !cn->useDefaultPreview) ? cn->showPreview
                                                             : sc.showPreview);
    int64_t sound = (cn && cn->known && !cn->useDefaultSound) ? cn->soundId
                                                             : sc.soundId;
    d.sound = prefs.sound && sound != 0;
    return d;
}

bool Center::onIncoming(const data::Session &session, const Incoming &msg,
                        int64_t now, int64_t focusedChatId, uint64_t &cookie,
                        platform::Notification &out, Decision &decision) {
    decision = decide(session, msg, now, focusedChatId);
    if (!decision.show) return false;
    const data::Chat *chat = session.chat(msg.chatId);
    std::string chatTitle = chat ? chat->title : std::string("Telegram");
    std::string sender;
    if (msg.senderUserId) {
        if (const data::Peer *p = session.peer(msg.senderUserId))
            sender = p->name;
    }
    bool isGroup = chat && chat->kind == "Group";

    Active &a = active[msg.chatId];
    if (a.cookie == 0) {
        a.cookie = nextCookie_++;
        a.chatId = msg.chatId;
    }
    if (std::find(a.messageIds.begin(), a.messageIds.end(), msg.messageId) ==
        a.messageIds.end())
        a.messageIds.push_back(msg.messageId);

    std::string line;
    if (decision.preview) {
        line = trimPreview(msg.text.empty() ? "Message" : msg.text);
        if (isGroup && prefs.showSender && !sender.empty())
            line = sender + ": " + line;
    } else {
        line = "New message";
    }
    a.lastLine = line;

    out = platform::Notification{};
    out.summary = prefs.showSender ? chatTitle : std::string("Telim");
    size_t count = a.messageIds.size();
    if (count > 1) {
        out.body = std::to_string(count) + " new messages";
        if (decision.preview) out.body += "\n" + line;
    } else {
        out.body = line;
    }
    if (!prefs.showSender && !decision.preview)
        out.body = count > 1 ? std::to_string(count) + " new messages"
                             : "You have a new message";
    out.actions = {{"default", "Open"}, {"read", "Mark as read"}};
    out.actions.push_back(
        {inlineReply ? "inline-reply" : "reply", "Reply"});
    out.hints.push_back({"desktop-entry", 's', "telim", 0});
    out.hints.push_back({"category", 's', "im.received", 0});
    out.hints.push_back({"urgency", 'y', "", 1});
    // Telim plays its own tone (or none) — ask the server for silence.
    out.hints.push_back({"suppress-sound", 'b', "", 1});
    if (inlineReply)
        out.hints.push_back(
            {"x-kde-reply-placeholder-text", 's', "Reply…", 0});
    cookie = a.cookie;
    return true;
}

std::vector<uint64_t> Center::onRead(int64_t chatId, int64_t lastReadId) {
    std::vector<uint64_t> out;
    auto it = active.find(chatId);
    if (it == active.end()) return out;
    Active &a = it->second;
    a.messageIds.erase(std::remove_if(a.messageIds.begin(), a.messageIds.end(),
                                      [&](int64_t id) { return id <= lastReadId; }),
                       a.messageIds.end());
    if (a.messageIds.empty()) {
        out.push_back(a.cookie);
        active.erase(it);
    }
    return out;
}

int64_t Center::chatForCookie(uint64_t cookie) const {
    for (const auto &kv : active)
        if (kv.second.cookie == cookie) return kv.first;
    return 0;
}

Action Center::onBusEvent(const platform::BusEvent &e) {
    Action a;
    int64_t chatId = chatForCookie(e.cookie);
    if (!chatId) return a;
    const Active &act = active[chatId];
    a.chatId = chatId;
    a.messageIds = act.messageIds;
    using K = platform::BusEvent::Kind;
    if (e.kind == K::Closed) {
        // Dismissed / expired: forget it (the next message starts a new
        // notification instead of replacing a gone one).
        active.erase(chatId);
        a.kind = Action::Kind::None;
        return a;
    }
    if (e.kind == K::Replied) {
        a.kind = Action::Kind::Reply;
        a.text = e.text;
        active.erase(chatId);
        return a;
    }
    if (e.kind == K::Action) {
        if (e.action == "read") {
            a.kind = Action::Kind::MarkRead;
            active.erase(chatId);
        } else {
            // "default", "reply" (no inline reply) and anything else open
            // the chat.
            a.kind = Action::Kind::OpenChat;
        }
    }
    return a;
}

bool Center::applyFrame(const Json &frame, int64_t now) {
    const std::string t = frame.tdType();
    if (t == "scopeNotificationSettings") {
        const Json *ex = frame.find("@extra");
        if (!ex) return false;
        auto it = ops.find(ex->asInt());
        if (it == ops.end()) return false;
        scopes[(int)it->second] = parseScopeNotify(frame, now);
        ops.erase(it);
        return true;
    }
    if (t == "error") {
        const Json *ex = frame.find("@extra");
        if (!ex) return false;
        auto it = ops.find(ex->asInt());
        if (it == ops.end()) return false;
        ops.erase(it);
        return true;
    }
    if (t == "updateScopeNotificationSettings") {
        const Json *scope = frame.find("scope");
        const Json *s = frame.find("notification_settings");
        if (scope && s) {
            std::string st = scope->tdType();
            for (int i = 0; i < 3; i++)
                if (st == scopeType((Scope)i)) scopes[i] = parseScopeNotify(*s, now);
        }
        return false;
    }
    if (t == "updateChatNotificationSettings") {
        if (const Json *s = frame.find("notification_settings"))
            chats[num(frame, "chat_id")] = parseChatNotify(*s, now);
        return false;
    }
    if (t == "updateNewChat") {
        if (const Json *c = frame.find("chat"))
            if (const Json *s = c->find("notification_settings"))
                chats[num(*c, "id")] = parseChatNotify(*s, now);
        return false;
    }
    return false;
}

void Center::requestScopes(ApiWrap &api) {
    if (scopesRequested) return;
    scopesRequested = true;
    for (int i = 0; i < 3; i++) {
        int64_t extra = api.client().send(getScopeRequest((Scope)i));
        if (extra) ops[extra] = (Scope)i;
    }
}

void Center::seedMock(const data::Session &session, int64_t now) {
    for (int i = 0; i < 3; i++) {
        scopes[i] = ScopeNotify{};
        scopes[i].known = true;
    }
    // Channels muted by default in the mock account, like a fresh
    // Telegram account with many channels usually is.
    scopes[(int)Scope::Channels].muteUntil = INT64_MAX;
    (void)session;
    (void)now;
}

// ---------------------------------------------------------------- requests
Json getScopeRequest(Scope s) {
    Json req = obj("getScopeNotificationSettings");
    req.set("scope", obj(scopeType(s)));
    return req;
}

Json setScopeRequest(Scope s, int64_t muteForSeconds, bool showPreview,
                     int64_t soundId, bool disableMentions) {
    Json ns = obj("scopeNotificationSettings");
    ns.set("mute_for", Json::makeInt(muteForSeconds == 0 ? 0 : clampMute(muteForSeconds)));
    ns.set("sound_id", Json::makeInt(soundId));
    ns.set("show_preview", Json::makeBool(showPreview));
    ns.set("use_default_mute_stories", Json::makeBool(true));
    ns.set("mute_stories", Json::makeBool(false));
    ns.set("story_sound_id", Json::makeInt(-1));
    ns.set("show_story_poster", Json::makeBool(true));
    ns.set("disable_pinned_message_notifications", Json::makeBool(false));
    ns.set("disable_mention_notifications", Json::makeBool(disableMentions));
    Json req = obj("setScopeNotificationSettings");
    req.set("scope", obj(scopeType(s)));
    req.set("notification_settings", ns);
    return req;
}

namespace {
Json chatSettings(bool useDefaultMute, int32_t muteFor) {
    Json ns = obj("chatNotificationSettings");
    ns.set("use_default_mute_for", Json::makeBool(useDefaultMute));
    ns.set("mute_for", Json::makeInt(muteFor));
    ns.set("use_default_sound", Json::makeBool(true));
    ns.set("sound_id", Json::makeInt(-1));
    ns.set("use_default_show_preview", Json::makeBool(true));
    ns.set("show_preview", Json::makeBool(true));
    ns.set("use_default_mute_stories", Json::makeBool(true));
    ns.set("mute_stories", Json::makeBool(false));
    ns.set("use_default_story_sound", Json::makeBool(true));
    ns.set("story_sound_id", Json::makeInt(-1));
    ns.set("use_default_show_story_poster", Json::makeBool(true));
    ns.set("show_story_poster", Json::makeBool(true));
    ns.set("use_default_disable_pinned_message_notifications",
           Json::makeBool(true));
    ns.set("disable_pinned_message_notifications", Json::makeBool(false));
    ns.set("use_default_disable_mention_notifications", Json::makeBool(true));
    ns.set("disable_mention_notifications", Json::makeBool(false));
    return ns;
}
}  // namespace

Json chatMuteRequest(int64_t chatId, int64_t muteForSeconds) {
    Json req = obj("setChatNotificationSettings");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("notification_settings",
            chatSettings(false, muteForSeconds == 0 ? 0 : clampMute(muteForSeconds)));
    return req;
}

Json chatResetRequest(int64_t chatId) {
    Json req = obj("setChatNotificationSettings");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("notification_settings", chatSettings(true, 0));
    return req;
}

Json exceptionsRequest(Scope s) {
    Json req = obj("getChatNotificationSettingsExceptions");
    req.set("scope", obj(scopeType(s)));
    req.set("compare_sound", Json::makeBool(false));
    return req;
}

Json markReadRequest(int64_t chatId, const std::vector<int64_t> &ids) {
    Json req = obj("viewMessages");
    req.set("chat_id", Json::makeInt(chatId));
    Json arr = Json::makeArr();
    for (int64_t id : ids) arr.push(Json::makeInt(id));
    req.set("message_ids", arr);
    req.set("source", obj("messageSourceNotification"));
    req.set("force_read", Json::makeBool(true));
    return req;
}

}  // namespace telim::notify
