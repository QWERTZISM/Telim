// Telim — desktop notifications over org.freedesktop.Notifications.
// Fresh code (see notifications.h).

#include "platform/notifications.h"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctime>

#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace telim::platform {

namespace {

const char *kNotifyDest = "org.freedesktop.Notifications";
const char *kNotifyPath = "/org/freedesktop/Notifications";
const char *kNotifyIface = "org.freedesktop.Notifications";
const char *kBusName = "org.freedesktop.DBus";
const char *kBusPath = "/org/freedesktop/DBus";
const char *kPortalDest = "org.freedesktop.portal.Desktop";
const char *kPortalPath = "/org/freedesktop/portal/desktop";
const char *kPortalSettings = "org.freedesktop.portal.Settings";

int64_t nowMs() {
    struct timespec ts {};
    ::clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

bool waitReadable(int fd, int timeoutMs) {
    struct pollfd pfd {};
    pfd.fd = fd;
    pfd.events = POLLIN;
    int r = ::poll(&pfd, 1, timeoutMs);
    return r > 0 && (pfd.revents & (POLLIN | POLLHUP | POLLERR)) != 0;
}

bool isSignal(const dbus::ParsedMessage &m, const char *member) {
    return m.type == 4 && m.interface == kNotifyIface && m.member == member;
}

}  // namespace

// ------------------------------------------------------------ BodyWriter
void BodyWriter::align(size_t n) {
    size_t pad = (n - (buf.size() % n)) % n;
    buf.insert(buf.end(), pad, 0);
}
void BodyWriter::byte(uint8_t v) { buf.push_back(v); }
void BodyWriter::u32(uint32_t v) {
    align(4);
    for (int i = 0; i < 4; i++) buf.push_back((uint8_t)((v >> (8 * i)) & 0xFF));
}
void BodyWriter::str(const std::string &s) {
    u32((uint32_t)s.size());
    buf.insert(buf.end(), s.begin(), s.end());
    buf.push_back(0);
}
void BodyWriter::signature(const std::string &s) {
    byte((uint8_t)s.size());
    buf.insert(buf.end(), s.begin(), s.end());
    buf.push_back(0);
}
void BodyWriter::stringArray(const std::vector<std::string> &items) {
    align(4);
    size_t lenPos = buf.size();
    u32(0);
    size_t start = buf.size();
    for (const std::string &s : items) str(s);
    uint32_t len = (uint32_t)(buf.size() - start);
    for (int i = 0; i < 4; i++) buf[lenPos + i] = (uint8_t)((len >> (8 * i)) & 0xFF);
}
void BodyWriter::hints(const std::vector<Hint> &items) {
    align(4);
    size_t lenPos = buf.size();
    u32(0);
    // Array content starts at the element alignment (dict entries are
    // 8-aligned); the length excludes that padding.
    align(8);
    size_t start = buf.size();
    for (const Hint &h : items) {
        align(8);
        str(h.key);
        std::string sig(1, h.type);
        signature(sig);
        switch (h.type) {
            case 's': str(h.s); break;
            case 'b': boolean(h.n != 0); break;
            case 'y': byte((uint8_t)h.n); break;
            case 'u': u32(h.n); break;
            case 'i': i32((int32_t)h.n); break;
            default: str(h.s); break;
        }
    }
    uint32_t len = (uint32_t)(buf.size() - start);
    for (int i = 0; i < 4; i++) buf[lenPos + i] = (uint8_t)((len >> (8 * i)) & 0xFF);
}

// ------------------------------------------------------------ encoders
std::vector<uint8_t> encodeNotifyBody(const Notification &n) {
    BodyWriter w;
    w.str(n.appName);
    w.u32(n.replacesId);
    w.str(n.appIcon);
    w.str(n.summary);
    w.str(n.body);
    std::vector<std::string> flat;
    for (const auto &a : n.actions) {
        flat.push_back(a.first);
        flat.push_back(a.second);
    }
    w.stringArray(flat);
    w.hints(n.hints);
    w.i32(n.expireTimeout);
    return w.buf;
}

std::vector<uint8_t> encodeCloseBody(uint32_t id) {
    BodyWriter w;
    w.u32(id);
    return w.buf;
}

std::vector<uint8_t> encodeAddMatchBody(const std::string &rule) {
    BodyWriter w;
    w.str(rule);
    return w.buf;
}

std::vector<uint8_t> encodeReadOneBody(const std::string &ns,
                                       const std::string &key) {
    BodyWriter w;
    w.str(ns);
    w.str(key);
    return w.buf;
}

std::string notificationsMatchRule(const std::string &member) {
    return std::string("type='signal',interface='") + kNotifyIface +
           "',path='" + kNotifyPath + "',member='" + member + "'";
}

// ------------------------------------------------------------ parsers
bool parseActionInvoked(const dbus::ParsedMessage &m, uint32_t &id,
                        std::string &actionKey) {
    if (!isSignal(m, "ActionInvoked") || m.signature != "us") return false;
    dbus::Reader r(m.body.data(), m.body.size());
    return r.readUint32(id) && r.readString(actionKey) && r.ok();
}

bool parseNotificationClosed(const dbus::ParsedMessage &m, uint32_t &id,
                             uint32_t &reason) {
    if (!isSignal(m, "NotificationClosed") || m.signature != "uu")
        return false;
    dbus::Reader r(m.body.data(), m.body.size());
    return r.readUint32(id) && r.readUint32(reason) && r.ok();
}

bool parseNotificationReplied(const dbus::ParsedMessage &m, uint32_t &id,
                              std::string &text) {
    if (!isSignal(m, "NotificationReplied") || m.signature != "us")
        return false;
    dbus::Reader r(m.body.data(), m.body.size());
    return r.readUint32(id) && r.readString(text) && r.ok();
}

bool parseNotifyReply(const dbus::ParsedMessage &m, uint32_t &id) {
    if (m.type != 2 || m.signature != "u") return false;
    dbus::Reader r(m.body.data(), m.body.size());
    return r.readUint32(id) && r.ok();
}

bool parseCapabilities(const dbus::ParsedMessage &m,
                       std::vector<std::string> &caps) {
    if (m.type != 2 || m.signature != "as") return false;
    caps.clear();
    dbus::Reader r(m.body.data(), m.body.size());
    uint32_t byteLen = 0;
    if (!r.readUint32(byteLen)) return false;
    if (byteLen > m.body.size() - 4) return false;
    size_t end = 4 + byteLen;
    // Each string: u32 len (4-aligned) + bytes + NUL. Track position by
    // re-reading through a second reader limited to the array bytes.
    dbus::Reader inner(m.body.data(), end);
    uint32_t skip = 0;
    inner.readUint32(skip);
    size_t consumedGuard = 0;
    while (inner.ok()) {
        std::string s;
        if (!inner.readString(s)) break;
        caps.push_back(s);
        if (++consumedGuard > 256) break;
    }
    return true;
}

bool parseColorSchemeReply(const dbus::ParsedMessage &m, uint32_t &value) {
    if (m.type != 2 || m.signature != "v") return false;
    const std::vector<uint8_t> &b = m.body;
    if (b.size() < 2) return false;
    size_t pos = 0;
    // One or two levels of variant (ReadOne: v(u); Read: v(v(u))).
    for (int depth = 0; depth < 2; depth++) {
        uint8_t sigLen = b[pos];
        if (pos + 1 + sigLen + 1 > b.size()) return false;
        std::string sig((const char *)b.data() + pos + 1, sigLen);
        pos += 1 + sigLen + 1;
        if (sig == "v") continue;
        if (sig != "u") return false;
        pos = (pos + 3) / 4 * 4;
        if (pos + 4 > b.size()) return false;
        value = (uint32_t)b[pos] | ((uint32_t)b[pos + 1] << 8) |
                ((uint32_t)b[pos + 2] << 16) | ((uint32_t)b[pos + 3] << 24);
        return true;
    }
    return false;
}

// ------------------------------------------------------------ client
NotificationBus::~NotificationBus() { stop(); }

void NotificationBus::stop() {
    if (fd_ >= 0) ::close(fd_);
    fd_ = -1;
    ready_ = false;
    inBuf_.clear();
    notifySerials_.clear();
}

bool NotificationBus::start() {
    std::string error;
    int fd = dbus::connectSessionBus(&error);
    if (fd < 0) {
        lastError_ = error;
        return false;
    }
    return startWithFd(fd);
}

bool NotificationBus::startWithFd(int fd) {
    stop();
    fd_ = fd;
    int flags = ::fcntl(fd_, F_GETFL, 0);
    ::fcntl(fd_, F_SETFL, flags | O_NONBLOCK);
    if (!handshake()) {
        stop();
        return false;
    }
    ready_ = true;
    lastError_.clear();
    return true;
}

bool NotificationBus::sendAll(const std::vector<uint8_t> &bytes) {
    size_t sent = 0;
    int64_t deadline = nowMs() + 1000;
    while (sent < bytes.size()) {
        ssize_t n = ::send(fd_, bytes.data() + sent, bytes.size() - sent,
                           MSG_NOSIGNAL);
        if (n > 0) {
            sent += (size_t)n;
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK) &&
            nowMs() < deadline) {
            struct pollfd pfd {};
            pfd.fd = fd_;
            pfd.events = POLLOUT;
            ::poll(&pfd, 1, 50);
            continue;
        }
        lastError_ = "failed writing to the session bus";
        return false;
    }
    return true;
}

bool NotificationBus::readMessageBlocking(dbus::ParsedMessage &out,
                                          int timeoutMs) {
    int64_t deadline = nowMs() + timeoutMs;
    for (;;) {
        size_t consumed = 0;
        dbus::ParsedMessage msg;
        if (dbus::parseMessage(inBuf_.data(), inBuf_.size(), msg, consumed)) {
            inBuf_.erase(inBuf_.begin(), inBuf_.begin() + (long)consumed);
            out = std::move(msg);
            return true;
        }
        int left = (int)(deadline - nowMs());
        if (left <= 0 || !waitReadable(fd_, left)) {
            lastError_ = "timed out waiting for the session bus";
            return false;
        }
        uint8_t tmp[16384];
        ssize_t n = ::recv(fd_, tmp, sizeof tmp, 0);
        if (n > 0) {
            inBuf_.insert(inBuf_.end(), tmp, tmp + n);
        } else if (n == 0) {
            lastError_ = "session bus closed the connection";
            return false;
        } else if (errno != EAGAIN && errno != EWOULDBLOCK) {
            lastError_ = "failed reading from the session bus";
            return false;
        }
    }
}

uint32_t NotificationBus::call(const std::string &dest,
                               const std::string &path,
                               const std::string &iface,
                               const std::string &member,
                               const std::string &sig,
                               const std::vector<uint8_t> &body) {
    if (fd_ < 0) return 0;
    uint32_t serial = nextSerial_++;
    if (!sendAll(dbus::buildMethodCall(serial, dest, path, iface, member, sig,
                                       body)))
        return 0;
    return serial;
}

bool NotificationBus::handshake() {
    std::string auth = dbus::authExternalLine();
    if (!sendAll(std::vector<uint8_t>(auth.begin(), auth.end()))) return false;
    std::string line;
    int64_t deadline = nowMs() + 2000;
    for (;;) {
        bool got = false;
        for (size_t i = 0; i + 1 < inBuf_.size(); i++) {
            if (inBuf_[i] == '\r' && inBuf_[i + 1] == '\n') {
                line.assign((const char *)inBuf_.data(), i);
                inBuf_.erase(inBuf_.begin(), inBuf_.begin() + (long)(i + 2));
                got = true;
                break;
            }
        }
        if (got) break;
        int left = (int)(deadline - nowMs());
        if (left <= 0 || !waitReadable(fd_, left)) {
            lastError_ = "timed out waiting for bus auth reply";
            return false;
        }
        uint8_t tmp[4096];
        ssize_t n = ::recv(fd_, tmp, sizeof tmp, 0);
        if (n > 0) {
            inBuf_.insert(inBuf_.end(), tmp, tmp + n);
        } else if (n == 0) {
            lastError_ = "session bus closed during auth";
            return false;
        } else if (errno != EAGAIN && errno != EWOULDBLOCK) {
            lastError_ = "failed reading bus auth reply";
            return false;
        }
    }
    if (line.rfind("OK", 0) != 0) {
        lastError_ = "session bus rejected auth: " + line;
        return false;
    }
    const std::string begin = "BEGIN\r\n";
    if (!sendAll(std::vector<uint8_t>(begin.begin(), begin.end()))) return false;

    uint32_t hello = call(kBusName, kBusPath, kBusName, "Hello", "", {});
    if (!hello) return false;
    // AddMatch for the three signals; replies are read below together
    // with Hello's (signals that arrive meanwhile are kept for pump()).
    std::vector<uint32_t> waits{hello};
    for (const char *member :
         {"ActionInvoked", "NotificationClosed", "NotificationReplied"}) {
        uint32_t s = call(kBusName, kBusPath, kBusName, "AddMatch", "s",
                          encodeAddMatchBody(notificationsMatchRule(member)));
        if (!s) return false;
        waits.push_back(s);
    }
    size_t answered = 0;
    while (answered < waits.size()) {
        dbus::ParsedMessage m;
        if (!readMessageBlocking(m, 2000)) return false;
        bool mine = false;
        for (uint32_t w : waits)
            if ((m.type == 2 || m.type == 3) && m.replySerial == w) mine = true;
        if (!mine) {
            early_.push_back(std::move(m));
            continue;
        }
        if (m.type == 3) {
            lastError_ = "bus refused " + m.errorName;
            return false;
        }
        answered++;
    }
    // Capabilities: answered asynchronously (a missing server is an
    // error reply, handled in dispatch).
    capsSerial_ = call(kNotifyDest, kNotifyPath, kNotifyIface,
                       "GetCapabilities", "", {});
    return true;
}

bool NotificationBus::hasCapability(const std::string &cap) const {
    for (const std::string &c : caps_)
        if (c == cap) return true;
    return false;
}

uint32_t NotificationBus::serverId(uint64_t cookie) const {
    auto it = ids_.find(cookie);
    return it == ids_.end() ? 0 : it->second;
}

uint64_t NotificationBus::cookieFor(uint32_t serverId) const {
    for (const auto &kv : ids_)
        if (kv.second == serverId) return kv.first;
    return 0;
}

void NotificationBus::logLine(const std::string &line) {
    if (log_) log_->push_back(line);
}

bool NotificationBus::notify(uint64_t cookie, Notification n) {
    n.replacesId = serverId(cookie);
    std::string line = "notify cookie=" + std::to_string(cookie) +
                       " replaces=" + std::to_string(n.replacesId) +
                       " summary=" + n.summary + " body=" + n.body +
                       " actions=";
    for (size_t i = 0; i < n.actions.size(); i++)
        line += (i ? "," : "") + n.actions[i].first;
    logLine(line);
    if (!available()) return false;
    closeWhenKnown_.erase(cookie);
    uint32_t s = call(kNotifyDest, kNotifyPath, kNotifyIface, "Notify",
                      "susssasa{sv}i", encodeNotifyBody(n));
    if (!s) return false;
    notifySerials_[s] = cookie;
    return true;
}

void NotificationBus::close(uint64_t cookie) {
    logLine("close cookie=" + std::to_string(cookie));
    if (!available()) {
        ids_.erase(cookie);
        return;
    }
    uint32_t id = serverId(cookie);
    if (id == 0) {
        // Not answered yet: close as soon as the id arrives.
        for (const auto &kv : notifySerials_)
            if (kv.second == cookie) closeWhenKnown_[cookie] = true;
        return;
    }
    call(kNotifyDest, kNotifyPath, kNotifyIface, "CloseNotification", "u",
         encodeCloseBody(id));
    ids_.erase(cookie);
}

void NotificationBus::requestColorScheme() {
    if (!available()) return;
    schemeSerial_ = call(kPortalDest, kPortalPath, kPortalSettings, "ReadOne",
                         "ss",
                         encodeReadOneBody("org.freedesktop.appearance",
                                           "color-scheme"));
}

void NotificationBus::dispatch(const dbus::ParsedMessage &m,
                               std::vector<BusEvent> &out) {
    if (m.type == 2 || m.type == 3) {
        auto it = notifySerials_.find(m.replySerial);
        if (it != notifySerials_.end()) {
            uint64_t cookie = it->second;
            notifySerials_.erase(it);
            uint32_t id = 0;
            if (m.type == 2 && parseNotifyReply(m, id)) {
                ids_[cookie] = id;
                if (closeWhenKnown_.count(cookie)) {
                    closeWhenKnown_.erase(cookie);
                    call(kNotifyDest, kNotifyPath, kNotifyIface,
                         "CloseNotification", "u", encodeCloseBody(id));
                    ids_.erase(cookie);
                }
            } else if (m.type == 3) {
                lastError_ = "Notify failed: " + m.errorName;
            }
            return;
        }
        if (m.replySerial == capsSerial_ && capsSerial_ != 0) {
            capsSerial_ = 0;
            capsKnown_ = true;
            if (m.type == 2) parseCapabilities(m, caps_);
            else lastError_ = "no notification server: " + m.errorName;
            return;
        }
        if (m.replySerial == schemeSerial_ && schemeSerial_ != 0) {
            schemeSerial_ = 0;
            uint32_t v = 0;
            if (m.type == 2 && parseColorSchemeReply(m, v)) {
                BusEvent e;
                e.kind = BusEvent::Kind::ColorScheme;
                e.value = v;
                out.push_back(e);
            }
            return;
        }
        return;
    }
    uint32_t id = 0;
    std::string text;
    uint32_t reason = 0;
    if (parseActionInvoked(m, id, text)) {
        uint64_t cookie = cookieFor(id);
        if (!cookie) return;  // another application's notification
        BusEvent e;
        e.kind = BusEvent::Kind::Action;
        e.cookie = cookie;
        e.action = text;
        out.push_back(e);
    } else if (parseNotificationReplied(m, id, text)) {
        uint64_t cookie = cookieFor(id);
        if (!cookie) return;
        BusEvent e;
        e.kind = BusEvent::Kind::Replied;
        e.cookie = cookie;
        e.text = text;
        out.push_back(e);
    } else if (parseNotificationClosed(m, id, reason)) {
        uint64_t cookie = cookieFor(id);
        if (!cookie) return;
        ids_.erase(cookie);
        BusEvent e;
        e.kind = BusEvent::Kind::Closed;
        e.cookie = cookie;
        e.reason = reason;
        out.push_back(e);
    }
}

std::vector<BusEvent> NotificationBus::pump() {
    std::vector<BusEvent> out;
    if (fd_ < 0) return out;
    for (dbus::ParsedMessage &m : early_) dispatch(m, out);
    early_.clear();
    for (;;) {
        uint8_t tmp[16384];
        ssize_t n = ::recv(fd_, tmp, sizeof tmp, 0);
        if (n > 0) {
            inBuf_.insert(inBuf_.end(), tmp, tmp + n);
            continue;
        }
        if (n == 0) {
            lastError_ = "session bus closed the connection";
            stop();
            return out;
        }
        break;
    }
    for (;;) {
        size_t consumed = 0;
        dbus::ParsedMessage m;
        if (!dbus::parseMessage(inBuf_.data(), inBuf_.size(), m, consumed))
            break;
        inBuf_.erase(inBuf_.begin(), inBuf_.begin() + (long)consumed);
        dispatch(m, out);
    }
    return out;
}

}  // namespace telim::platform
