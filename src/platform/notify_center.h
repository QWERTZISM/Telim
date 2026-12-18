// Telim — notification centre (batch 9).
//
// Decides which incoming messages become desktop notifications and
// builds them; the D-Bus transport is platform::NotificationBus.
// Behaviour reference: tdesktop window/notifications_manager (GPLv3,
// behaviour only, no code copied):
//   * nothing for own messages, the open + focused chat, or messages
//     already read;
//   * a chat's own mute wins; "use default" falls back to the scope
//     (private chats / groups / channels) settings, which arrive as
//     updateScopeNotificationSettings and getScopeNotificationSettings;
//   * a mention still notifies a muted chat unless the scope disables
//     mention notifications;
//   * do not disturb (local) holds back every notification and sound;
//   * preview: the app-wide "show sender" / "show text" switches, then
//     the chat's / scope's show_preview;
//   * one notification per chat: a newer message replaces it in place
//     ("3 new messages"), reading the chat closes it;
//   * actions: Open (default), Mark as read, and Reply — inline when the
//     server advertises "inline-reply", else Reply opens the chat.
//
// Everything here is pure state + request building, so the tests drive
// it without a bus or a display.

#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "data/model.h"
#include "json.h"
#include "platform/notifications.h"

namespace telim {
class ApiWrap;
namespace settings {
class Store;
}
}  // namespace telim

namespace telim::notify {

enum class Scope { Private = 0, Groups = 1, Channels = 2 };
const char *scopeType(Scope s);  // notificationSettingsScope* @type
Scope scopeForChat(const data::Chat &chat);

// Per-chat notification settings as TDLib sends them (the use_default_*
// flags matter: Session::Chat::mute flattens them away).
struct ChatNotify {
    bool known = false;
    bool useDefaultMute = true;
    int64_t muteUntil = 0;  // unix seconds (from mute_for at receipt)
    bool useDefaultPreview = true;
    bool showPreview = true;
    bool useDefaultSound = true;
    int64_t soundId = -1;  // -1 app default, 0 silent
    bool useDefaultMentions = true;
    bool disableMentions = false;
};
ChatNotify parseChatNotify(const Json &settings, int64_t now);

struct ScopeNotify {
    bool known = false;
    int64_t muteUntil = 0;
    bool showPreview = true;
    int64_t soundId = -1;
    bool disableMentions = false;
    bool disablePinned = false;
};
ScopeNotify parseScopeNotify(const Json &settings, int64_t now);

// App-wide switches (from the settings store).
struct Prefs {
    bool enabled = true;     // "Show notifications"
    bool sound = true;       // "Play sound"
    bool showSender = true;  // name in the notification
    bool showText = true;    // message text in the notification
    int64_t dndUntil = 0;    // do not disturb until (unix seconds)
    int volume = 100;
};
Prefs prefsFromStore(const settings::Store &store);

// Do-not-disturb presets.
enum class DndPreset { Off, OneHour, EightHours, UntilTomorrow, Custom };
// Until when a preset mutes, from `now` (unix seconds). Until tomorrow
// = 09:00 local time on the next day (`utcOffsetSeconds` is the local
// zone's offset). Custom = now + customMinutes.
int64_t dndUntilFor(DndPreset preset, int64_t now, int64_t utcOffsetSeconds,
                    int customMinutes = 0);
bool dndActive(const Prefs &prefs, int64_t now);
// "Notifications paused for 42 min" / "… until 09:00" / "" when off.
std::string dndLabel(int64_t until, int64_t now, int64_t utcOffsetSeconds);

// Per-chat mute presets (the chat menu and the exceptions list).
struct MutePreset {
    const char *label;
    int64_t seconds;  // 0 unmute, -1 forever
};
const std::vector<MutePreset> &mutePresets();

// One message as the centre sees it (from an updateNewMessage frame).
struct Incoming {
    int64_t chatId = 0;
    int64_t messageId = 0;
    bool outgoing = false;
    bool mention = false;     // contains_unread_mention
    int64_t senderUserId = 0;
    int64_t senderChatId = 0;
    std::string text;  // preview text (messageContentText)
    int64_t date = 0;
};
bool parseIncoming(const Json &message, Incoming &out);

enum class Skip {
    None,
    Disabled,
    Outgoing,
    DoNotDisturb,
    ChatMuted,
    ScopeMuted,
    ChatFocused,
    AlreadyRead,
    Saved,
};
const char *skipName(Skip s);

struct Decision {
    bool show = false;
    Skip skip = Skip::None;
    bool sound = false;
    bool preview = true;
};

// What main.cpp should do after a notification action.
struct Action {
    enum class Kind { None, OpenChat, MarkRead, Reply } kind = Kind::None;
    int64_t chatId = 0;
    std::vector<int64_t> messageIds;
    std::string text;  // Reply
};

class Center {
public:
    Prefs prefs;
    bool inlineReply = false;  // the server advertises "inline-reply"
    std::map<int64_t, ChatNotify> chats;
    ScopeNotify scopes[3];
    // Request bookkeeping (getScopeNotificationSettings answers).
    std::map<int64_t, Scope> ops;
    bool scopesRequested = false;

    struct Active {
        uint64_t cookie = 0;
        int64_t chatId = 0;
        std::vector<int64_t> messageIds;
        std::string lastLine;
    };
    std::map<int64_t, Active> active;  // chatId -> shown notification

    Decision decide(const data::Session &session, const Incoming &msg,
                    int64_t now, int64_t focusedChatId) const;
    // Build the notification for an incoming message (grouped per chat:
    // the same cookie replaces the previous one). Returns false when
    // nothing should be shown; `decision` says why.
    bool onIncoming(const data::Session &session, const Incoming &msg,
                    int64_t now, int64_t focusedChatId, uint64_t &cookie,
                    platform::Notification &out, Decision &decision);
    // The chat was read up to `lastReadId`: cookies to close.
    std::vector<uint64_t> onRead(int64_t chatId, int64_t lastReadId);
    // A bus event for one of our cookies -> what to do.
    Action onBusEvent(const platform::BusEvent &e);
    int64_t chatForCookie(uint64_t cookie) const;

    // Observe / consume TDLib frames: chat + scope notification
    // settings (observed) and the scope answers (consumed).
    bool applyFrame(const Json &frame, int64_t now);
    // Ask for the three scopes once (live only).
    void requestScopes(ApiWrap &api);
    // Seed scope + chat settings for mock mode.
    void seedMock(const data::Session &session, int64_t now);

private:
    uint64_t nextCookie_ = 1;
};

// ---------------------------------------------------------------- requests
Json getScopeRequest(Scope s);
// setScopeNotificationSettings with mute for `muteForSeconds` (0 = on),
// preview and sound (-1 = default sound, 0 = none).
Json setScopeRequest(Scope s, int64_t muteForSeconds, bool showPreview,
                     int64_t soundId, bool disableMentions = false);
// setChatNotificationSettings: mute preset (0 unmute, -1 forever).
Json chatMuteRequest(int64_t chatId, int64_t muteForSeconds);
// setChatNotificationSettings back to every default (removes an
// exception).
Json chatResetRequest(int64_t chatId);
Json exceptionsRequest(Scope s);
// viewMessages with source messageSourceNotification + force_read.
Json markReadRequest(int64_t chatId, const std::vector<int64_t> &ids);

}  // namespace telim::notify
