// Telim — desktop notifications over org.freedesktop.Notifications
// (batch 9).
//
// Speaks the D-Bus wire protocol directly, reusing the MPRIS wire
// helpers (src/media/mpris.h: message build/parse, Reader, bus address,
// EXTERNAL auth, connectSessionBus). No libdbus dependency.
//
// Spec: Desktop Notifications Specification 1.2 (freedesktop.org):
//   Notify(s app_name, u replaces_id, s app_icon, s summary, s body,
//          as actions, a{sv} hints, i expire_timeout) -> u id
//   CloseNotification(u id)
//   GetCapabilities() -> as
//   signals ActionInvoked(u id, s action_key),
//           NotificationClosed(u id, u reason),
//           NotificationReplied(u id, s text)   (KDE inline reply;
//           advertised by the "inline-reply" capability)
//
// The client also reads the freedesktop appearance colour scheme
// (org.freedesktop.portal.Settings.ReadOne) for the "System" theme.
//
// Failure behaviour: no session bus / auth failure -> start() returns
// false, available() stays false and every call is a no-op (the
// optional log sink still records what would have been shown, which is
// how TELIM_DEBUG_NOTIFY=1 works without a bus).

#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "media/mpris.h"

namespace telim::platform {

namespace dbus = telim::media::dbus;

// ------------------------------------------------------------ body writer
// D-Bus body marshalling for the types the notifications client sends.
// Alignment is relative to the body start (bodies start 8-aligned).
class BodyWriter {
public:
    std::vector<uint8_t> buf;
    void align(size_t n);
    void byte(uint8_t v);
    void u32(uint32_t v);
    void i32(int32_t v) { u32((uint32_t)v); }
    void boolean(bool v) { u32(v ? 1 : 0); }
    void str(const std::string &s);
    void signature(const std::string &s);
    void stringArray(const std::vector<std::string> &items);
    // a{sv} where each value is one of: 's', 'b', 'y', 'u', 'i'.
    struct Hint {
        std::string key;
        char type = 's';
        std::string s;
        uint32_t n = 0;  // 'b' (0/1), 'y', 'u', 'i'
    };
    void hints(const std::vector<Hint> &items);
};

// One notification as sent to the server.
struct Notification {
    std::string appName = "Telim";
    uint32_t replacesId = 0;  // server id of the notification it replaces
    std::string appIcon = "telim";
    std::string summary;
    std::string body;
    // Flat (key, label) pairs as the spec wants them.
    std::vector<std::pair<std::string, std::string>> actions;
    std::vector<BodyWriter::Hint> hints;
    int32_t expireTimeout = -1;  // -1 = server default
};

// Pure encoders (exposed for tests).
std::vector<uint8_t> encodeNotifyBody(const Notification &n);
std::vector<uint8_t> encodeCloseBody(uint32_t id);
std::vector<uint8_t> encodeAddMatchBody(const std::string &rule);
std::vector<uint8_t> encodeReadOneBody(const std::string &ns,
                                       const std::string &key);
// Match rule for one signal of org.freedesktop.Notifications.
std::string notificationsMatchRule(const std::string &member);

// Pure parsers over parsed messages (return false when the message is
// not that signal / reply or is malformed).
bool parseActionInvoked(const dbus::ParsedMessage &m, uint32_t &id,
                        std::string &actionKey);
bool parseNotificationClosed(const dbus::ParsedMessage &m, uint32_t &id,
                             uint32_t &reason);
bool parseNotificationReplied(const dbus::ParsedMessage &m, uint32_t &id,
                              std::string &text);
bool parseNotifyReply(const dbus::ParsedMessage &m, uint32_t &id);
bool parseCapabilities(const dbus::ParsedMessage &m,
                       std::vector<std::string> &caps);
// ReadOne reply: a variant holding a uint32 ("color-scheme": 0 no
// preference, 1 prefer dark, 2 prefer light). Also accepts the older
// Read form (variant inside a variant).
bool parseColorSchemeReply(const dbus::ParsedMessage &m, uint32_t &value);

// ------------------------------------------------------------- events
struct BusEvent {
    enum class Kind { Action, Closed, Replied, ColorScheme } kind =
        Kind::Action;
    uint64_t cookie = 0;  // the caller's handle for the notification
    std::string action;   // Action: the key ("default", "read", …)
    std::string text;     // Replied: the reply text
    uint32_t reason = 0;  // Closed: 1 expired, 2 dismissed, 3 closed, 4 other
    uint32_t value = 0;   // ColorScheme
};

// ------------------------------------------------------------- client
class NotificationBus {
public:
    NotificationBus() = default;
    ~NotificationBus();
    NotificationBus(const NotificationBus &) = delete;
    NotificationBus &operator=(const NotificationBus &) = delete;

    // Connect to the session bus, authenticate, Hello, subscribe to the
    // three signals and ask for the server's capabilities.
    bool start();
    // Same handshake over an already-connected socket (tests).
    bool startWithFd(int fd);
    void stop();
    bool available() const { return fd_ >= 0 && ready_; }
    const std::string &lastError() const { return lastError_; }

    // Show (or replace) a notification. `cookie` is the caller's
    // handle; when the cookie already has a server id the new one
    // replaces it in place (replaces_id). Returns false when the bus is
    // unavailable (the log sink still records it).
    bool notify(uint64_t cookie, Notification n);
    // Close the notification for `cookie` (deferred until the server id
    // arrives when Notify has not been answered yet).
    void close(uint64_t cookie);
    // Ask the portal for the colour scheme (answer arrives as a
    // ColorScheme event; no event when there is no portal).
    void requestColorScheme();
    // Dispatch pending messages; returns the events since the last call.
    std::vector<BusEvent> pump();

    const std::vector<std::string> &capabilities() const { return caps_; }
    bool hasCapability(const std::string &cap) const;
    bool capabilitiesKnown() const { return capsKnown_; }

    // Debug log sink: every notify/close is appended here as one line
    // (TELIM_DEBUG_NOTIFY and the tests read it).
    void setLogSink(std::vector<std::string> *sink) { log_ = sink; }

    // Server id for a cookie (0 = not known yet).
    uint32_t serverId(uint64_t cookie) const;

private:
    bool handshake();
    bool sendAll(const std::vector<uint8_t> &bytes);
    bool readMessageBlocking(dbus::ParsedMessage &out, int timeoutMs);
    uint32_t call(const std::string &dest, const std::string &path,
                  const std::string &iface, const std::string &member,
                  const std::string &sig, const std::vector<uint8_t> &body);
    void dispatch(const dbus::ParsedMessage &m, std::vector<BusEvent> &out);
    uint64_t cookieFor(uint32_t serverId) const;
    void logLine(const std::string &line);

    int fd_ = -1;
    bool ready_ = false;
    std::string lastError_;
    uint32_t nextSerial_ = 1;
    std::vector<uint8_t> inBuf_;
    std::vector<dbus::ParsedMessage> early_;  // signals read during handshake
    std::vector<std::string> caps_;
    bool capsKnown_ = false;
    uint32_t capsSerial_ = 0;
    uint32_t schemeSerial_ = 0;
    std::map<uint32_t, uint64_t> notifySerials_;  // call serial -> cookie
    std::map<uint64_t, uint32_t> ids_;            // cookie -> server id
    std::map<uint64_t, bool> closeWhenKnown_;
    std::vector<std::string> *log_ = nullptr;
};

}  // namespace telim::platform
