// Telim — batch 9 tests: desktop notifications and the settings fill-in.
//
// D-Bus: the Notify / CloseNotification / AddMatch / ReadOne body
// encodings (decoded field by field, alignment included), the signal
// and reply parsers, and a full round trip with a fake session bus on a
// socketpair (auth, Hello, AddMatch, GetCapabilities, Notify + replace,
// ActionInvoked / NotificationReplied / NotificationClosed, deferred
// close). Notification policy: mute (chat / scope / mention override),
// do not disturb, focus, read state, preview and sound rules, grouping
// per chat, close on read, action mapping, frame routing and request
// shapes. The generated tone. Settings: storage, auto-download, proxy,
// folders, backgrounds, exceptions — parsers, request shapes, routing
// and mock data. No display, no network, no Telegram account.
#include <atomic>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#include "apiwrap/api_wrap.h"
#include "data/model.h"
#include "data/settings_store.h"
#include "json.h"
#include "media/mpris.h"
#include "media/notify_sound.h"
#include "platform/notifications.h"
#include "platform/notify_center.h"
#include "tdlib_client.h"
#include "ui/settings_extra.h"

static int failures = 0;
static int checks = 0;
#define CHECK(cond) do { \
    checks++; \
    if (!(cond)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } \
} while (0)

namespace {

using telim::Json;
namespace dbus = telim::media::dbus;
namespace pf = telim::platform;
namespace nt = telim::notify;
namespace sx = telim::settingsx;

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
const Json &at(const Json &j, const char *k) {
    static Json null;
    const Json *v = j.find(k);
    return v ? *v : null;
}

// ------------------------------------------------------------ body decoder
// Minimal D-Bus reader for the test (alignment relative to body start).
struct Dec {
    const std::vector<uint8_t> &b;
    size_t pos = 0;
    bool ok = true;
    explicit Dec(const std::vector<uint8_t> &bytes) : b(bytes) {}
    void align(size_t n) { pos = (pos + n - 1) / n * n; }
    uint32_t u32() {
        align(4);
        if (pos + 4 > b.size()) { ok = false; return 0; }
        uint32_t v = (uint32_t)b[pos] | ((uint32_t)b[pos + 1] << 8) |
                     ((uint32_t)b[pos + 2] << 16) | ((uint32_t)b[pos + 3] << 24);
        pos += 4;
        return v;
    }
    uint8_t byte() {
        if (pos >= b.size()) { ok = false; return 0; }
        return b[pos++];
    }
    std::string s() {
        uint32_t n = u32();
        if (pos + n + 1 > b.size()) { ok = false; return ""; }
        std::string out((const char *)b.data() + pos, n);
        if (b[pos + n] != 0) ok = false;
        pos += n + 1;
        return out;
    }
    std::string sig() {
        uint8_t n = byte();
        if (pos + n + 1 > b.size()) { ok = false; return ""; }
        std::string out((const char *)b.data() + pos, n);
        pos += n + 1;
        return out;
    }
};

struct DecodedNotify {
    std::string app, icon, summary, body;
    uint32_t replaces = 0;
    std::vector<std::string> actions;
    std::vector<std::pair<std::string, std::string>> hints;  // key, "sig=value"
    int32_t timeout = 0;
    bool ok = false;
};

DecodedNotify decodeNotify(const std::vector<uint8_t> &body) {
    DecodedNotify d;
    Dec r(body);
    d.app = r.s();
    d.replaces = r.u32();
    d.icon = r.s();
    d.summary = r.s();
    d.body = r.s();
    uint32_t alen = r.u32();
    size_t aend = r.pos + alen;
    while (r.ok && r.pos < aend) d.actions.push_back(r.s());
    uint32_t hlen = r.u32();
    r.align(8);  // dict entries are 8-aligned; the length excludes this pad
    size_t hend = r.pos + hlen;
    while (r.ok && r.pos < hend) {
        r.align(8);
        std::string key = r.s();
        std::string sg = r.sig();
        std::string val;
        if (sg == "s") val = "s=" + r.s();
        else if (sg == "b") val = "b=" + std::to_string(r.u32());
        else if (sg == "y") val = "y=" + std::to_string(r.byte());
        else if (sg == "u") val = "u=" + std::to_string(r.u32());
        else if (sg == "i") val = "i=" + std::to_string((int32_t)r.u32());
        else r.ok = false;
        d.hints.push_back({key, val});
    }
    if (r.pos != hend) r.ok = false;
    d.timeout = (int32_t)r.u32();
    d.ok = r.ok && r.pos == body.size();
    return d;
}

std::string hint(const DecodedNotify &d, const std::string &k) {
    for (const auto &h : d.hints)
        if (h.first == k) return h.second;
    return "";
}

// ------------------------------------------------------------ encoding
void testEncoding() {
    pf::Notification n;
    n.summary = "Alice";
    n.body = "Hi there";
    n.replacesId = 9;
    n.actions = {{"default", "Open"}, {"read", "Mark as read"}};
    n.hints = {{"desktop-entry", 's', "telim", 0},
               {"urgency", 'y', "", 1},
               {"suppress-sound", 'b', "", 1},
               {"x-count", 'u', "", 3},
               {"x-signed", 'i', "", (uint32_t)-5}};
    std::vector<uint8_t> body = pf::encodeNotifyBody(n);
    DecodedNotify d = decodeNotify(body);
    CHECK(d.ok);
    CHECK(d.app == "Telim" && d.icon == "telim");
    CHECK(d.summary == "Alice" && d.body == "Hi there");
    CHECK(d.replaces == 9);
    CHECK(d.actions.size() == 4 && d.actions[0] == "default" &&
          d.actions[1] == "Open" && d.actions[3] == "Mark as read");
    CHECK(hint(d, "desktop-entry") == "s=telim");
    CHECK(hint(d, "urgency") == "y=1");
    CHECK(hint(d, "suppress-sound") == "b=1");
    CHECK(hint(d, "x-count") == "u=3");
    CHECK(hint(d, "x-signed") == "i=-5");
    CHECK(d.timeout == -1);

    // Empty actions and hints still encode (array padding present).
    pf::Notification e;
    e.appName = "T";
    e.summary = "";
    e.expireTimeout = 5000;
    DecodedNotify de = decodeNotify(pf::encodeNotifyBody(e));
    CHECK(de.ok && de.actions.empty() && de.hints.empty() && de.timeout == 5000);
    // Odd string lengths shift the alignment of the arrays.
    for (int len = 0; len < 9; len++) {
        pf::Notification o;
        o.summary = std::string((size_t)len, 'x');
        o.body = std::string((size_t)(8 - len), 'y');
        o.hints = {{"k", 's', std::string((size_t)len, 'z'), 0},
                   {"urgency", 'y', "", 2}};
        DecodedNotify dd = decodeNotify(pf::encodeNotifyBody(o));
        CHECK(dd.ok && dd.summary.size() == (size_t)len &&
              hint(dd, "urgency") == "y=2");
    }
    // Close / AddMatch / ReadOne.
    std::vector<uint8_t> c = pf::encodeCloseBody(0x01020304);
    CHECK(c.size() == 4 && c[0] == 4 && c[3] == 1);
    std::string rule = pf::notificationsMatchRule("ActionInvoked");
    CHECK(rule == "type='signal',interface='org.freedesktop.Notifications',"
                  "path='/org/freedesktop/Notifications',member='ActionInvoked'");
    std::vector<uint8_t> am = pf::encodeAddMatchBody(rule);
    Dec ar(am);
    CHECK(ar.s() == rule && ar.ok);
    std::vector<uint8_t> ro = pf::encodeReadOneBody("org.freedesktop.appearance",
                                                    "color-scheme");
    Dec rr(ro);
    CHECK(rr.s() == "org.freedesktop.appearance" && rr.s() == "color-scheme");
    // A whole Notify call parses back as a method call with its
    // signature and destination.
    std::vector<uint8_t> msg = dbus::buildMethodCall(
        5, "org.freedesktop.Notifications", "/org/freedesktop/Notifications",
        "org.freedesktop.Notifications", "Notify", "susssasa{sv}i", body);
    dbus::ParsedMessage pm;
    size_t used = 0;
    CHECK(dbus::parseMessage(msg.data(), msg.size(), pm, used));
    CHECK(used == msg.size() && pm.type == 1 && pm.member == "Notify" &&
          pm.signature == "susssasa{sv}i" && pm.body == body &&
          pm.destination == "org.freedesktop.Notifications");
}

pf::BodyWriter uw(uint32_t a) {
    pf::BodyWriter w;
    w.u32(a);
    return w;
}

dbus::ParsedMessage roundTrip(const std::vector<uint8_t> &bytes) {
    dbus::ParsedMessage pm;
    size_t used = 0;
    dbus::parseMessage(bytes.data(), bytes.size(), pm, used);
    return pm;
}

void testParsers() {
    const char *iface = "org.freedesktop.Notifications";
    const char *path = "/org/freedesktop/Notifications";
    pf::BodyWriter w = uw(77);
    w.str("read");
    dbus::ParsedMessage m = roundTrip(dbus::buildSignal(path, iface, "ActionInvoked", "us", w.buf));
    uint32_t id = 0;
    std::string key;
    CHECK(pf::parseActionInvoked(m, id, key) && id == 77 && key == "read");
    uint32_t reason = 0;
    CHECK(!pf::parseNotificationClosed(m, id, reason));
    // Same member on another interface is not ours.
    dbus::ParsedMessage other = roundTrip(dbus::buildSignal(path, "org.example.X", "ActionInvoked", "us", w.buf));
    CHECK(!pf::parseActionInvoked(other, id, key));
    pf::BodyWriter cw = uw(78);
    cw.u32(2);
    m = roundTrip(dbus::buildSignal(path, iface, "NotificationClosed", "uu", cw.buf));
    CHECK(pf::parseNotificationClosed(m, id, reason) && id == 78 && reason == 2);
    pf::BodyWriter rw = uw(79);
    rw.str("on my way");
    m = roundTrip(dbus::buildSignal(path, iface, "NotificationReplied", "us", rw.buf));
    std::string text;
    CHECK(pf::parseNotificationReplied(m, id, text) && id == 79 && text == "on my way");
    // Replies.
    m = roundTrip(dbus::buildMethodReturn(3, ":1.1", "u", uw(42).buf));
    CHECK(pf::parseNotifyReply(m, id) && id == 42);
    pf::BodyWriter caps;
    caps.stringArray({"actions", "body", "inline-reply", "persistence"});
    m = roundTrip(dbus::buildMethodReturn(4, ":1.1", "as", caps.buf));
    std::vector<std::string> cl;
    CHECK(pf::parseCapabilities(m, cl) && cl.size() == 4 && cl[2] == "inline-reply");
    pf::BodyWriter none;
    none.stringArray({});
    m = roundTrip(dbus::buildMethodReturn(4, ":1.1", "as", none.buf));
    CHECK(pf::parseCapabilities(m, cl) && cl.empty());
    // Colour scheme: v(u) and the older v(v(u)).
    pf::BodyWriter v1;
    v1.signature("u");
    v1.u32(1);
    m = roundTrip(dbus::buildMethodReturn(5, ":1.1", "v", v1.buf));
    uint32_t scheme = 9;
    CHECK(pf::parseColorSchemeReply(m, scheme) && scheme == 1);
    pf::BodyWriter v2;
    v2.signature("v");
    v2.signature("u");
    v2.u32(2);
    m = roundTrip(dbus::buildMethodReturn(5, ":1.1", "v", v2.buf));
    CHECK(pf::parseColorSchemeReply(m, scheme) && scheme == 2);
    pf::BodyWriter vs;
    vs.signature("s");
    vs.str("dark");
    m = roundTrip(dbus::buildMethodReturn(5, ":1.1", "v", vs.buf));
    CHECK(!pf::parseColorSchemeReply(m, scheme));
}

// ------------------------------------------------------------ fake bus
struct FakeBus {
    int fd = -1;
    std::vector<uint8_t> buf;
    std::vector<dbus::ParsedMessage> seen;
    uint32_t serial = 100;
    bool readSome(int ms) {
        fd_set rf;
        FD_ZERO(&rf);
        FD_SET(fd, &rf);
        struct timeval tv {};
        tv.tv_sec = ms / 1000;
        tv.tv_usec = (ms % 1000) * 1000;
        if (::select(fd + 1, &rf, nullptr, nullptr, &tv) <= 0) return false;
        uint8_t tmp[8192];
        ssize_t n = ::recv(fd, tmp, sizeof tmp, 0);
        if (n <= 0) return false;
        buf.insert(buf.end(), tmp, tmp + n);
        return true;
    }
    bool line(std::string &out) {
        for (;;) {
            for (size_t i = 0; i + 1 < buf.size(); i++)
                if (buf[i] == '\r' && buf[i + 1] == '\n') {
                    out.assign((const char *)buf.data(), i);
                    buf.erase(buf.begin(), buf.begin() + (long)(i + 2));
                    return true;
                }
            if (!readSome(2000)) return false;
        }
    }
    bool msg(dbus::ParsedMessage &pm) {
        for (;;) {
            size_t used = 0;
            if (dbus::parseMessage(buf.data(), buf.size(), pm, used)) {
                buf.erase(buf.begin(), buf.begin() + (long)used);
                seen.push_back(pm);
                return true;
            }
            if (!readSome(2000)) return false;
        }
    }
    void send(const std::vector<uint8_t> &b) {
        size_t off = 0;
        while (off < b.size()) {
            ssize_t n = ::send(fd, b.data() + off, b.size() - off, MSG_NOSIGNAL);
            if (n <= 0) return;
            off += (size_t)n;
        }
    }
    void reply(const dbus::ParsedMessage &call, const std::string &sig,
               const std::vector<uint8_t> &body) {
        send(dbus::buildMethodReturn(call.serial, ":1.7", sig, body));
    }
};

void testFakeBus() {
    int sv[2];
    CHECK(::socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0);
    FakeBus bus;
    bus.fd = sv[1];
    std::atomic<bool> handshakeOk{false};
    std::string authLine;
    int addMatches = 0;
    std::thread server([&]() {
        if (!bus.line(authLine)) return;
        bus.send(std::vector<uint8_t>({'O', 'K', ' ', 'a', 'b', '\r', '\n'}));
        std::string begin;
        if (!bus.line(begin) || begin != "BEGIN") return;
        dbus::ParsedMessage pm;
        for (int i = 0; i < 4; i++) {
            if (!bus.msg(pm)) return;
            if (pm.member == "Hello") {
                pf::BodyWriter w;
                w.str(":1.42");
                bus.reply(pm, "s", w.buf);
                // A real bus sends NameAcquired right after Hello.
                pf::BodyWriter nw;
                nw.str(":1.42");
                bus.send(dbus::buildSignal("/org/freedesktop/DBus", "org.freedesktop.DBus",
                                           "NameAcquired", "s", nw.buf));
            } else if (pm.member == "AddMatch") {
                addMatches++;
                bus.reply(pm, "", {});
            }
        }
        if (!bus.msg(pm) || pm.member != "GetCapabilities") return;
        pf::BodyWriter caps;
        caps.stringArray({"actions", "body", "inline-reply"});
        bus.reply(pm, "as", caps.buf);
        handshakeOk = true;
    });
    pf::NotificationBus nb;
    std::vector<std::string> log;
    nb.setLogSink(&log);
    bool started = nb.startWithFd(sv[0]);
    server.join();
    CHECK(started && nb.available());
    CHECK(handshakeOk.load());
    CHECK(addMatches == 3);
    CHECK(authLine.find("AUTH EXTERNAL ") != std::string::npos);
    // Capabilities arrive on the next pump.
    for (int i = 0; i < 20 && !nb.capabilitiesKnown(); i++) {
        nb.pump();
        usleep(5000);
    }
    CHECK(nb.capabilitiesKnown() && nb.hasCapability("inline-reply") &&
          !nb.hasCapability("sound"));

    // Notify -> id 77; the same cookie replaces in place.
    pf::Notification n;
    n.summary = "Alice";
    n.body = "Hello";
    n.actions = {{"default", "Open"}};
    CHECK(nb.notify(5, n));
    dbus::ParsedMessage call;
    CHECK(bus.msg(call));
    CHECK(call.member == "Notify" && call.signature == "susssasa{sv}i" &&
          call.destination == "org.freedesktop.Notifications" &&
          call.path == "/org/freedesktop/Notifications");
    DecodedNotify d = decodeNotify(call.body);
    CHECK(d.ok && d.summary == "Alice" && d.replaces == 0);
    bus.reply(call, "u", uw(77).buf);
    for (int i = 0; i < 20 && nb.serverId(5) == 0; i++) {
        nb.pump();
        usleep(5000);
    }
    CHECK(nb.serverId(5) == 77);
    n.body = "2 new messages";
    CHECK(nb.notify(5, n));
    CHECK(bus.msg(call));
    d = decodeNotify(call.body);
    CHECK(d.ok && d.replaces == 77 && d.body == "2 new messages");
    bus.reply(call, "u", uw(77).buf);

    // Signals for our id become events; another app's ids are ignored.
    pf::BodyWriter a = uw(77);
    a.str("read");
    bus.send(dbus::buildSignal("/org/freedesktop/Notifications", "org.freedesktop.Notifications",
                               "ActionInvoked", "us", a.buf));
    pf::BodyWriter foreign = uw(500);
    foreign.str("default");
    bus.send(dbus::buildSignal("/org/freedesktop/Notifications", "org.freedesktop.Notifications",
                               "ActionInvoked", "us", foreign.buf));
    pf::BodyWriter rep = uw(77);
    rep.str("thanks!");
    bus.send(dbus::buildSignal("/org/freedesktop/Notifications", "org.freedesktop.Notifications",
                               "NotificationReplied", "us", rep.buf));
    std::vector<pf::BusEvent> events;
    for (int i = 0; i < 40 && events.size() < 2; i++) {
        for (const pf::BusEvent &e : nb.pump()) events.push_back(e);
        usleep(5000);
    }
    CHECK(events.size() == 2);
    if (events.size() == 2) {
        CHECK(events[0].kind == pf::BusEvent::Kind::Action && events[0].cookie == 5 &&
              events[0].action == "read");
        CHECK(events[1].kind == pf::BusEvent::Kind::Replied && events[1].text == "thanks!");
    }
    // Close sends CloseNotification(77).
    nb.close(5);
    CHECK(bus.msg(call));
    CHECK(call.member == "CloseNotification" && call.signature == "u");
    Dec cd(call.body);
    CHECK(cd.u32() == 77);
    CHECK(nb.serverId(5) == 0);

    // Close before the id is known: sent once the reply arrives.
    CHECK(nb.notify(6, n));
    CHECK(bus.msg(call));
    nb.close(6);
    bus.reply(call, "u", uw(88).buf);
    for (int i = 0; i < 10; i++) {
        nb.pump();
        usleep(3000);
    }
    CHECK(bus.msg(call));
    Dec cd2(call.body);
    CHECK(call.member == "CloseNotification" && cd2.u32() == 88);

    // NotificationClosed for a live id -> Closed event.
    CHECK(nb.notify(7, n));
    CHECK(bus.msg(call));
    bus.reply(call, "u", uw(90).buf);
    for (int i = 0; i < 10 && nb.serverId(7) == 0; i++) {
        nb.pump();
        usleep(3000);
    }
    pf::BodyWriter cl = uw(90);
    cl.u32(2);
    bus.send(dbus::buildSignal("/org/freedesktop/Notifications", "org.freedesktop.Notifications",
                               "NotificationClosed", "uu", cl.buf));
    events.clear();
    for (int i = 0; i < 40 && events.empty(); i++) {
        for (const pf::BusEvent &e : nb.pump()) events.push_back(e);
        usleep(3000);
    }
    CHECK(events.size() == 1 && events[0].kind == pf::BusEvent::Kind::Closed &&
          events[0].cookie == 7 && events[0].reason == 2);
    CHECK(nb.serverId(7) == 0);
    // Colour scheme request goes to the portal.
    nb.requestColorScheme();
    CHECK(bus.msg(call));
    CHECK(call.member == "ReadOne" && call.interface == "org.freedesktop.portal.Settings" &&
          call.signature == "ss");
    pf::BodyWriter v;
    v.signature("u");
    v.u32(1);
    bus.reply(call, "v", v.buf);
    events.clear();
    for (int i = 0; i < 40 && events.empty(); i++) {
        for (const pf::BusEvent &e : nb.pump()) events.push_back(e);
        usleep(3000);
    }
    CHECK(events.size() == 1 && events[0].kind == pf::BusEvent::Kind::ColorScheme &&
          events[0].value == 1);
    CHECK(log.size() >= 4 && log[0].find("notify cookie=5") == 0);
    ::close(sv[1]);
    nb.stop();
    CHECK(!nb.available());
}

void testNoBus() {
    pf::NotificationBus nb;
    std::vector<std::string> log;
    nb.setLogSink(&log);
    pf::Notification n;
    n.summary = "S";
    n.body = "B";
    CHECK(!nb.available());
    CHECK(!nb.notify(1, n));
    nb.close(1);
    nb.requestColorScheme();
    CHECK(nb.pump().empty());
    CHECK(log.size() == 2 && log[0].find("summary=S body=B") != std::string::npos &&
          log[1] == "close cookie=1");
    // A refused auth fails start cleanly.
    int sv[2];
    CHECK(::socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0);
    std::thread t([&]() {
        FakeBus b;
        b.fd = sv[1];
        std::string l;
        if (b.line(l)) b.send(std::vector<uint8_t>({'R', 'E', 'J', 'E', 'C', 'T', 'E', 'D', '\r', '\n'}));
    });
    pf::NotificationBus nb2;
    CHECK(!nb2.startWithFd(sv[0]));
    t.join();
    CHECK(!nb2.available() && nb2.lastError().find("rejected") != std::string::npos);
    ::close(sv[1]);
}

// ------------------------------------------------------------ centre
telim::data::Session makeSession() {
    telim::data::Session s;
    auto add = [&](int64_t id, const char *title, const char *kind) {
        telim::data::Chat c;
        c.id = id;
        c.title = title;
        c.kind = kind;
        s.addChat(c);
    };
    add(1, "Alice", "Chat");
    add(2, "Weekend Club", "Group");
    add(3, "News", "Channel");
    add(4, "Saved Messages", "Saved");
    add(5, "Bob", "Chat");
    telim::data::Peer p;
    p.id = 77;
    p.name = "Carol";
    s.upsertPeer(p);
    return s;
}

nt::Incoming msg(int64_t chat, int64_t id, const char *text = "hello") {
    nt::Incoming in;
    in.chatId = chat;
    in.messageId = id;
    in.text = text;
    return in;
}

void testCenterPolicy() {
    telim::data::Session s = makeSession();
    nt::Center c;
    const int64_t now = 1700000000;
    for (int i = 0; i < 3; i++) c.scopes[i].known = true;
    // Plain private message: shown, with sound and preview.
    nt::Decision d = c.decide(s, msg(1, 10), now, 0);
    CHECK(d.show && d.sound && d.preview);
    // Own message / disabled / DND / focused / saved.
    nt::Incoming out = msg(1, 11);
    out.outgoing = true;
    CHECK(c.decide(s, out, now, 0).skip == nt::Skip::Outgoing);
    c.prefs.enabled = false;
    CHECK(c.decide(s, msg(1, 12), now, 0).skip == nt::Skip::Disabled);
    c.prefs.enabled = true;
    c.prefs.dndUntil = now + 60;
    CHECK(c.decide(s, msg(1, 12), now, 0).skip == nt::Skip::DoNotDisturb);
    CHECK(c.decide(s, msg(1, 12), now + 61, 0).show);  // DND ran out
    c.prefs.dndUntil = 0;
    CHECK(c.decide(s, msg(1, 12), now, 1).skip == nt::Skip::ChatFocused);
    CHECK(c.decide(s, msg(1, 12), now, 5).show);  // another chat is open
    CHECK(c.decide(s, msg(4, 12), now, 0).skip == nt::Skip::Saved);
    // Already read.
    s.chat(5)->lastReadInbox = 50;
    CHECK(c.decide(s, msg(5, 50), now, 0).skip == nt::Skip::AlreadyRead);
    CHECK(c.decide(s, msg(5, 51), now, 0).show);
    // Scope mute (channels), chat override unmutes one channel.
    c.scopes[2].muteUntil = INT64_MAX;
    CHECK(c.decide(s, msg(3, 1), now, 0).skip == nt::Skip::ScopeMuted);
    nt::ChatNotify on;
    on.known = true;
    on.useDefaultMute = false;
    on.muteUntil = 0;
    c.chats[3] = on;
    CHECK(c.decide(s, msg(3, 2), now, 0).show);
    // Chat mute for an hour; expires.
    nt::ChatNotify m;
    m.known = true;
    m.useDefaultMute = false;
    m.muteUntil = now + 3600;
    c.chats[2] = m;
    CHECK(c.decide(s, msg(2, 1), now, 0).skip == nt::Skip::ChatMuted);
    CHECK(c.decide(s, msg(2, 1), now + 3601, 0).show);
    // Mentions still notify a muted chat unless disabled.
    nt::Incoming mention = msg(2, 3);
    mention.mention = true;
    CHECK(c.decide(s, mention, now, 0).show);
    c.chats[2].useDefaultMentions = false;
    c.chats[2].disableMentions = true;
    CHECK(c.decide(s, mention, now, 0).skip == nt::Skip::ChatMuted);
    c.chats.erase(2);
    // Session mute (mock / no raw settings) is honoured too.
    s.chat(5)->mute = telim::data::Chat::Mute::Muted;
    s.chat(5)->muteUntil = 0;
    CHECK(c.decide(s, msg(5, 60), now, 0).skip == nt::Skip::ChatMuted);
    s.chat(5)->mute = telim::data::Chat::Mute::Unknown;
    // Preview: app switch, then chat / scope.
    c.prefs.showText = false;
    CHECK(!c.decide(s, msg(1, 13), now, 0).preview);
    c.prefs.showText = true;
    c.scopes[0].showPreview = false;
    CHECK(!c.decide(s, msg(1, 13), now, 0).preview);
    nt::ChatNotify pv;
    pv.known = true;
    pv.useDefaultPreview = false;
    pv.showPreview = true;
    c.chats[1] = pv;
    CHECK(c.decide(s, msg(1, 13), now, 0).preview);
    c.chats.erase(1);
    c.scopes[0].showPreview = true;
    // Sound: app switch and a silent scope / chat.
    c.prefs.sound = false;
    CHECK(!c.decide(s, msg(1, 14), now, 0).sound);
    c.prefs.sound = true;
    c.scopes[0].soundId = 0;
    CHECK(!c.decide(s, msg(1, 14), now, 0).sound);
    nt::ChatNotify snd;
    snd.known = true;
    snd.useDefaultSound = false;
    snd.soundId = 12345;
    c.chats[1] = snd;
    CHECK(c.decide(s, msg(1, 14), now, 0).sound);
    c.chats.erase(1);
    c.scopes[0].soundId = -1;
}

void testCenterGrouping() {
    telim::data::Session s = makeSession();
    nt::Center c;
    const int64_t now = 1700000000;
    uint64_t cookie = 0, cookie2 = 0;
    pf::Notification n;
    nt::Decision d;
    CHECK(c.onIncoming(s, msg(1, 100, "First\nline"), now, 0, cookie, n, d));
    CHECK(cookie != 0 && n.summary == "Alice" && n.body == "First line");
    CHECK(n.actions.size() == 3 && n.actions[0].first == "default" &&
          n.actions[1].first == "read" && n.actions[2].first == "reply");
    bool suppress = false, entry = false;
    for (const auto &h : n.hints) {
        if (h.key == "suppress-sound" && h.n == 1) suppress = true;
        if (h.key == "desktop-entry" && h.s == "telim") entry = true;
    }
    CHECK(suppress && entry);
    CHECK(c.onIncoming(s, msg(1, 101, "Second"), now, 0, cookie2, n, d));
    CHECK(cookie2 == cookie && n.body == "2 new messages\nSecond");
    // The same message twice is not counted twice.
    CHECK(c.onIncoming(s, msg(1, 101, "Second"), now, 0, cookie2, n, d));
    CHECK(n.body.find("2 new messages") == 0);
    // A group shows the sender; another chat gets its own cookie.
    nt::Incoming g = msg(2, 5, "Lunch?");
    g.senderUserId = 77;
    uint64_t gc = 0;
    CHECK(c.onIncoming(s, g, now, 0, gc, n, d));
    CHECK(gc != cookie && n.summary == "Weekend Club" && n.body == "Carol: Lunch?");
    // Inline reply when the server supports it.
    c.inlineReply = true;
    CHECK(c.onIncoming(s, msg(5, 1), now, 0, gc, n, d));
    CHECK(n.actions[2].first == "inline-reply");
    bool placeholder = false;
    for (const auto &h : n.hints)
        if (h.key == "x-kde-reply-placeholder-text") placeholder = true;
    CHECK(placeholder);
    c.inlineReply = false;
    // Hidden names and text.
    c.prefs.showSender = false;
    c.prefs.showText = false;
    uint64_t hc = 0;
    CHECK(c.onIncoming(s, msg(3, 9), now, 0, hc, n, d));
    CHECK(n.summary == "Telim" && n.body == "You have a new message");
    c.prefs.showSender = true;
    c.prefs.showText = true;
    // Long previews are cut.
    std::string longText(500, 'a');
    CHECK(c.onIncoming(s, msg(5, 2, longText.c_str()), now, 0, hc, n, d));
    CHECK(n.body.find("2 new messages") == 0 && n.body.size() < 260);
    // Reading up to 100 keeps the notification (101 unread)…
    CHECK(c.onRead(1, 100).empty());
    // …reading 101 closes it.
    std::vector<uint64_t> closed = c.onRead(1, 101);
    CHECK(closed.size() == 1 && closed[0] == cookie && !c.active.count(1));
    CHECK(c.onRead(1, 200).empty());
    // Bus events map to actions.
    pf::BusEvent e;
    e.kind = pf::BusEvent::Kind::Action;
    e.cookie = gc;  // chat 5
    e.action = "default";
    nt::Action a = c.onBusEvent(e);
    CHECK(a.kind == nt::Action::Kind::OpenChat && a.chatId == 5);
    e.action = "reply";
    CHECK(c.onBusEvent(e).kind == nt::Action::Kind::OpenChat);
    e.action = "read";
    a = c.onBusEvent(e);
    CHECK(a.kind == nt::Action::Kind::MarkRead && a.chatId == 5 &&
          a.messageIds.size() == 2 && !c.active.count(5));
    uint64_t rc = 0;
    CHECK(c.onIncoming(s, msg(5, 3), now, 0, rc, n, d));
    e.cookie = rc;
    e.kind = pf::BusEvent::Kind::Replied;
    e.text = "ok";
    a = c.onBusEvent(e);
    CHECK(a.kind == nt::Action::Kind::Reply && a.text == "ok" && a.chatId == 5 &&
          a.messageIds.back() == 3);
    e.cookie = gc;  // already gone
    CHECK(c.onBusEvent(e).kind == nt::Action::Kind::None);
    uint64_t xc = 0;
    CHECK(c.onIncoming(s, msg(2, 6), now, 0, xc, n, d));
    e.cookie = xc;
    e.kind = pf::BusEvent::Kind::Closed;
    CHECK(c.onBusEvent(e).kind == nt::Action::Kind::None && !c.active.count(2));
}

void testCenterFrames() {
    nt::Center c;
    const int64_t now = 1700000000;
    telim::TdClient td;
    telim::data::Session s;
    telim::ApiWrap api(td, s);
    c.requestScopes(api);
    CHECK(c.scopesRequested && c.ops.size() == 3);
    c.requestScopes(api);
    CHECK(c.ops.size() == 3);
    int64_t groupsExtra = 0;
    for (const auto &kv : c.ops)
        if (kv.second == nt::Scope::Groups) groupsExtra = kv.first;
    Json ans = parse("{\"@type\":\"scopeNotificationSettings\",\"mute_for\":3600,\"sound_id\":0,"
                     "\"show_preview\":false,\"disable_mention_notifications\":true}");
    ans.set("@extra", Json::makeInt(groupsExtra));
    CHECK(c.applyFrame(ans, now));
    CHECK(c.scopes[1].known && c.scopes[1].muteUntil == now + 3600 &&
          c.scopes[1].soundId == 0 && !c.scopes[1].showPreview &&
          c.scopes[1].disableMentions);
    CHECK(!c.applyFrame(ans, now));  // answered once
    Json up = parse("{\"@type\":\"updateScopeNotificationSettings\",\"scope\":{\"@type\":"
                    "\"notificationSettingsScopeChannelChats\"},\"notification_settings\":"
                    "{\"@type\":\"scopeNotificationSettings\",\"mute_for\":2147483647,"
                    "\"sound_id\":-1,\"show_preview\":true}}");
    CHECK(!c.applyFrame(up, now));
    CHECK(c.scopes[2].muteUntil == INT64_MAX);
    Json chatUp = parse("{\"@type\":\"updateChatNotificationSettings\",\"chat_id\":9,"
                        "\"notification_settings\":{\"@type\":\"chatNotificationSettings\","
                        "\"use_default_mute_for\":false,\"mute_for\":60,\"use_default_sound\":true,"
                        "\"sound_id\":5,\"use_default_show_preview\":false,\"show_preview\":false}}");
    CHECK(!c.applyFrame(chatUp, now));
    CHECK(c.chats[9].known && !c.chats[9].useDefaultMute && c.chats[9].muteUntil == now + 60 &&
          !c.chats[9].useDefaultPreview && !c.chats[9].showPreview && c.chats[9].useDefaultSound);
    Json newChat = parse("{\"@type\":\"updateNewChat\",\"chat\":{\"@type\":\"chat\",\"id\":10,"
                         "\"notification_settings\":{\"@type\":\"chatNotificationSettings\","
                         "\"use_default_mute_for\":true,\"mute_for\":0}}}");
    CHECK(!c.applyFrame(newChat, now));
    CHECK(c.chats[10].known && c.chats[10].useDefaultMute);
    // Errors for our scope requests are consumed.
    int64_t anyExtra = c.ops.begin()->first;
    Json err = parse("{\"@type\":\"error\",\"code\":400,\"message\":\"X\"}");
    err.set("@extra", Json::makeInt(anyExtra));
    CHECK(c.applyFrame(err, now) && !c.ops.count(anyExtra));
    // parseIncoming.
    Json m = parse("{\"@type\":\"message\",\"id\":42,\"chat_id\":7,\"is_outgoing\":false,"
                   "\"contains_unread_mention\":true,\"date\":1700000000,"
                   "\"sender_id\":{\"@type\":\"messageSenderUser\",\"user_id\":77},"
                   "\"content\":{\"@type\":\"messageText\",\"text\":{\"@type\":\"formattedText\","
                   "\"text\":\"Hi!\",\"entities\":[]}}}");
    nt::Incoming in;
    CHECK(nt::parseIncoming(m, in));
    CHECK(in.chatId == 7 && in.messageId == 42 && in.mention && in.senderUserId == 77 &&
          in.text == "Hi!" && !in.outgoing);
    Json bad = parse("{\"@type\":\"message\",\"id\":0}");
    CHECK(!nt::parseIncoming(bad, in));
    // Mock seed: channels muted, others on.
    nt::Center mc;
    mc.seedMock(s, now);
    CHECK(mc.scopes[0].known && mc.scopes[0].muteUntil == 0 && mc.scopes[2].muteUntil == INT64_MAX);
    // Store -> prefs.
    telim::settings::Store store;
    store.setPath("/tmp/telim-test-notify-settings.conf");
    store.setShowMessageText(false);
    store.setDndUntil(now + 5);
    nt::Prefs p = nt::prefsFromStore(store);
    CHECK(!p.showText && p.dndUntil == now + 5 && p.enabled);
}

void testDnd() {
    const int64_t offset = 12600;  // UTC+03:30
    // 2026-12-19 00:52 +03:30 = 2026-12-18 21:22 UTC.
    const int64_t now = 1797628920;
    CHECK(nt::dndUntilFor(nt::DndPreset::OneHour, now, offset) == now + 3600);
    CHECK(nt::dndUntilFor(nt::DndPreset::EightHours, now, offset) == now + 8 * 3600);
    CHECK(nt::dndUntilFor(nt::DndPreset::Custom, now, offset, 90) == now + 5400);
    CHECK(nt::dndUntilFor(nt::DndPreset::Custom, now, offset, 0) == 0);
    CHECK(nt::dndUntilFor(nt::DndPreset::Off, now, offset) == 0);
    int64_t tomorrow = nt::dndUntilFor(nt::DndPreset::UntilTomorrow, now, offset);
    int64_t local = tomorrow + offset;
    CHECK(local % 86400 == 9 * 3600);                    // 09:00 local
    CHECK((local / 86400) == ((now + offset) / 86400) + 1);  // next day
    nt::Prefs p;
    p.dndUntil = now + 10;
    CHECK(nt::dndActive(p, now) && !nt::dndActive(p, now + 10));
    CHECK(nt::dndLabel(0, now, offset).empty());
    CHECK(nt::dndLabel(now + 1500, now, offset) == "Notifications paused for 25 min");
    CHECK(nt::dndLabel(tomorrow, now, offset) == "Notifications paused until tomorrow 09:00");
    CHECK(nt::dndLabel(now + 3 * 86400, now, offset) == "Notifications paused for 3 days");
    CHECK(nt::mutePresets().size() == 6 && nt::mutePresets()[4].seconds == -1);
}

void testRequests() {
    Json r = nt::chatMuteRequest(5, -1);
    CHECK(str(r, "@type") == "setChatNotificationSettings" && num(r, "chat_id") == 5);
    const Json &ns = at(r, "notification_settings");
    CHECK(str(ns, "@type") == "chatNotificationSettings" &&
          !boolean(ns, "use_default_mute_for") && num(ns, "mute_for") == INT32_MAX);
    CHECK(boolean(ns, "use_default_sound") && num(ns, "sound_id") == -1 &&
          boolean(ns, "use_default_show_preview") && boolean(ns, "use_default_mute_stories"));
    CHECK(ns.find("use_default_disable_mention_notifications") != nullptr);
    CHECK(num(at(nt::chatMuteRequest(5, 3600), "notification_settings"), "mute_for") == 3600);
    CHECK(num(at(nt::chatMuteRequest(5, 0), "notification_settings"), "mute_for") == 0);
    CHECK(num(at(nt::chatMuteRequest(5, 1LL << 40), "notification_settings"), "mute_for") == INT32_MAX);
    Json reset = nt::chatResetRequest(5);
    CHECK(boolean(at(reset, "notification_settings"), "use_default_mute_for"));
    Json sc = nt::setScopeRequest(nt::Scope::Groups, -1, false, 0, true);
    CHECK(str(sc, "@type") == "setScopeNotificationSettings" &&
          str(at(sc, "scope"), "@type") == "notificationSettingsScopeGroupChats");
    const Json &sns = at(sc, "notification_settings");
    CHECK(str(sns, "@type") == "scopeNotificationSettings" && num(sns, "mute_for") == INT32_MAX &&
          num(sns, "sound_id") == 0 && !boolean(sns, "show_preview") &&
          boolean(sns, "disable_mention_notifications") && num(sns, "story_sound_id") == -1);
    CHECK(num(at(nt::setScopeRequest(nt::Scope::Private, 0, true, -1), "notification_settings"),
              "mute_for") == 0);
    CHECK(str(at(nt::getScopeRequest(nt::Scope::Channels), "scope"), "@type") ==
          "notificationSettingsScopeChannelChats");
    Json ex = nt::exceptionsRequest(nt::Scope::Private);
    CHECK(str(ex, "@type") == "getChatNotificationSettingsExceptions" &&
          str(at(ex, "scope"), "@type") == "notificationSettingsScopePrivateChats" &&
          at(ex, "compare_sound").type == Json::Type::Bool);
    Json mr = nt::markReadRequest(3, {10, 11});
    CHECK(str(mr, "@type") == "viewMessages" && num(mr, "chat_id") == 3 &&
          at(mr, "message_ids").arr.size() == 2 &&
          str(at(mr, "source"), "@type") == "messageSourceNotification" &&
          boolean(mr, "force_read"));
    telim::data::Chat g;
    g.kind = "Group";
    CHECK(nt::scopeForChat(g) == nt::Scope::Groups);
    g.kind = "Bot";
    CHECK(nt::scopeForChat(g) == nt::Scope::Private);
    g.kind = "Channel";
    CHECK(nt::scopeForChat(g) == nt::Scope::Channels);
}

void testRingTone() {
    std::vector<int16_t> r = telim::media::generateRingTone(100);
    CHECK(r.size() == (size_t)(telim::media::kRingToneSeconds * telim::media::kToneSampleRate));
    int peak = 0;
    for (int16_t v : r) peak = std::max(peak, std::abs((int)v));
    CHECK(peak > 3000 && peak < 32767);
    CHECK(r.front() == 0);
    // The gap between the two bursts (0.45-0.55 s) is silent.
    const size_t sr = telim::media::kToneSampleRate;
    bool gap = true;
    for (size_t i = sr * 45 / 100; i < sr * 55 / 100; i++) gap &= r[i] == 0;
    CHECK(gap);
    CHECK(std::abs((int)r.back()) < 200);
    std::vector<int16_t> mute = telim::media::generateRingTone(0);
    bool silent = true;
    for (int16_t v : mute) silent &= v == 0;
    CHECK(silent);
    CHECK(!telim::media::playRingTone(0));
    CHECK(telim::media::kRingIntervalMs > 1000);
}

void testTone() {
    std::vector<int16_t> t = telim::media::generateNotificationTone(100);
    CHECK(t.size() == (size_t)(0.32 * telim::media::kToneSampleRate));
    int peak = 0;
    double energy = 0;
    for (int16_t v : t) {
        peak = std::max(peak, std::abs((int)v));
        energy += (double)v * v;
    }
    CHECK(peak > 4000 && peak < 32767);
    CHECK(energy > 0);
    CHECK(t.front() == 0);  // soft attack
    CHECK(std::abs((int)t.back()) < 200);  // released at the end
    std::vector<int16_t> half = telim::media::generateNotificationTone(50);
    int peakHalf = 0;
    for (int16_t v : half) peakHalf = std::max(peakHalf, std::abs((int)v));
    CHECK(std::abs(peakHalf * 2 - peak) < 50);
    std::vector<int16_t> mute = telim::media::generateNotificationTone(0);
    bool silent = true;
    for (int16_t v : mute) silent &= v == 0;
    CHECK(silent);
    CHECK(!telim::media::playNotificationTone(0));
    // Deterministic: same input, same output.
    CHECK(telim::media::generateNotificationTone(100) == t);
}

// ------------------------------------------------------------ settings
void testStorage() {
    Json j = parse("{\"@type\":\"storageStatistics\",\"size\":3000,\"count\":6,\"by_chat\":["
                   "{\"@type\":\"storageStatisticsByChat\",\"chat_id\":1,\"size\":1000,\"count\":2,"
                   "\"by_file_type\":[{\"@type\":\"storageStatisticsByFileType\",\"file_type\":"
                   "{\"@type\":\"fileTypePhoto\"},\"size\":400,\"count\":1},{\"@type\":"
                   "\"storageStatisticsByFileType\",\"file_type\":{\"@type\":\"fileTypeVideo\"},"
                   "\"size\":600,\"count\":1}]},"
                   "{\"@type\":\"storageStatisticsByChat\",\"chat_id\":2,\"size\":2000,\"count\":4,"
                   "\"by_file_type\":[{\"@type\":\"storageStatisticsByFileType\",\"file_type\":"
                   "{\"@type\":\"fileTypePhoto\"},\"size\":2000,\"count\":4}]}]}");
    sx::StorageStats st;
    CHECK(sx::parseStorageStats(j, st));
    CHECK(st.loaded && st.size == 3000 && st.count == 6 && st.chats.size() == 2);
    CHECK(st.chats[0].chatId == 2);  // largest first
    CHECK(st.totals.size() == 2 && st.totals[0].type == "fileTypePhoto" &&
          st.totals[0].size == 2400 && st.totals[0].count == 5);
    CHECK(!sx::parseStorageStats(parse("{\"@type\":\"ok\"}"), st));
    sx::StorageFast f;
    CHECK(sx::parseStorageFast(parse("{\"@type\":\"storageStatisticsFast\",\"files_size\":10,"
                                     "\"file_count\":2,\"database_size\":3,"
                                     "\"language_pack_database_size\":4,\"log_size\":5}"), f));
    CHECK(f.filesSize == 10 && f.fileCount == 2 && f.databaseSize == 3 &&
          f.languagePackSize == 4 && f.logSize == 5);
    CHECK(sx::fileTypeLabel("fileTypeVoiceNote") == "Voice messages");
    CHECK(sx::fileTypeLabel("fileTypeUnknown") == "Other");
    CHECK(sx::formatBytes(512) == "512 B");
    CHECK(sx::formatBytes(1536) == "1.5 KB");
    CHECK(sx::formatBytes(5 * 1048576) == "5.0 MB");
    CHECK(sx::formatBytes(3LL * 1073741824) == "3.00 GB");
    Json rq = sx::storageStatsRequest(20);
    CHECK(str(rq, "@type") == "getStorageStatistics" && num(rq, "chat_limit") == 20);
    CHECK(str(sx::storageFastRequest(), "@type") == "getStorageStatisticsFast");
    Json clr = sx::clearCacheRequest({"fileTypePhoto"}, {7});
    CHECK(str(clr, "@type") == "optimizeStorage" && num(clr, "size") == 0 &&
          num(clr, "ttl") == 0 && num(clr, "count") == 0 && num(clr, "immunity_delay") == 0 &&
          str(at(clr, "file_types").arr[0], "@type") == "fileTypePhoto" &&
          at(clr, "chat_ids").arr.size() == 1 && at(clr, "exclude_chat_ids").isArray() &&
          boolean(clr, "return_deleted_file_statistics") && num(clr, "chat_limit") == 20);
    Json keep = sx::keepMediaRequest(7, 4LL << 30);
    CHECK(num(keep, "ttl") == 7 * 86400 && num(keep, "size") == (4LL << 30) &&
          num(keep, "count") == -1 && num(keep, "immunity_delay") == -1);
    Json forever = sx::keepMediaRequest(0, 0);
    CHECK(num(forever, "ttl") == -1 && num(forever, "size") == -1);
}

void testAutoDownload() {
    Json presets = parse(
        "{\"@type\":\"autoDownloadSettingsPresets\","
        "\"low\":{\"@type\":\"autoDownloadSettings\",\"is_auto_download_enabled\":true,"
        "\"max_photo_file_size\":1048576,\"max_video_file_size\":0,\"max_other_file_size\":0,"
        "\"video_upload_bitrate\":0,\"preload_large_videos\":false,\"preload_next_audio\":false,"
        "\"preload_stories\":false,\"use_less_data_for_calls\":true},"
        "\"medium\":{\"@type\":\"autoDownloadSettings\",\"is_auto_download_enabled\":true,"
        "\"max_photo_file_size\":1048576,\"max_video_file_size\":10485760,\"max_other_file_size\":1048576,"
        "\"video_upload_bitrate\":0,\"preload_large_videos\":false,\"preload_next_audio\":true,"
        "\"preload_stories\":true,\"use_less_data_for_calls\":false},"
        "\"high\":{\"@type\":\"autoDownloadSettings\",\"is_auto_download_enabled\":true,"
        "\"max_photo_file_size\":1048576,\"max_video_file_size\":15728640,\"max_other_file_size\":3145728,"
        "\"video_upload_bitrate\":0,\"preload_large_videos\":true,\"preload_next_audio\":true,"
        "\"preload_stories\":true,\"use_less_data_for_calls\":false}}");
    sx::AutoDl p[3];
    CHECK(sx::parseAutoDlPresets(presets, p));
    CHECK(p[0].lessDataForCalls && p[1].maxVideo == 10485760 && p[2].preloadLargeVideos);
    CHECK(sx::matchPreset(p[1], p) == 1);
    sx::AutoDl custom = p[1];
    custom.maxOther = 7;
    CHECK(sx::matchPreset(custom, p) == -1);
    CHECK(!sx::parseAutoDlPresets(parse("{\"@type\":\"autoDownloadSettingsPresets\"}"), p));
    Json set = sx::setAutoDlRequest(custom, 1);
    CHECK(str(set, "@type") == "setAutoDownloadSettings" &&
          str(at(set, "type"), "@type") == "networkTypeMobile");
    const Json &s = at(set, "settings");
    CHECK(str(s, "@type") == "autoDownloadSettings" && num(s, "max_other_file_size") == 7 &&
          boolean(s, "is_auto_download_enabled") && boolean(s, "preload_next_audio") &&
          s.find("video_upload_bitrate") && s.find("use_less_data_for_calls"));
    sx::AutoDl back;
    CHECK(sx::parseAutoDl(sx::autoDlJson(custom), back) && back.maxOther == 7 &&
          back.maxVideo == custom.maxVideo);
    CHECK(std::string(sx::networkType(0)) == "networkTypeWiFi" &&
          std::string(sx::networkType(2)) == "networkTypeMobileRoaming" &&
          std::string(sx::networkType(3)) == "networkTypeOther");
    CHECK(str(sx::autoDlPresetsRequest(), "@type") == "getAutoDownloadSettingsPresets");
}

void testProxy() {
    Json list = parse("{\"@type\":\"addedProxies\",\"proxies\":["
                      "{\"@type\":\"addedProxy\",\"id\":1,\"last_used_date\":5,\"is_enabled\":true,"
                      "\"comment\":\"\",\"proxy\":{\"@type\":\"proxy\",\"server\":\"a.example\","
                      "\"port\":443,\"type\":{\"@type\":\"proxyTypeMtproto\",\"secret\":\"ee00\"}}},"
                      "{\"@type\":\"addedProxy\",\"id\":2,\"is_enabled\":false,\"proxy\":{\"@type\":"
                      "\"proxy\",\"server\":\"10.0.0.2\",\"port\":1080,\"type\":{\"@type\":"
                      "\"proxyTypeSocks5\",\"username\":\"u\",\"password\":\"p\"}}},"
                      "{\"@type\":\"addedProxy\",\"id\":3,\"proxy\":{\"@type\":\"proxy\",\"server\":"
                      "\"w\",\"port\":1,\"type\":{\"@type\":\"proxyTypeWeb\",\"path\":\"/\"}}}]}");
    std::vector<sx::Proxy> ps;
    CHECK(sx::parseProxies(list, ps));
    CHECK(ps.size() == 2);  // the web proxy is not listed
    CHECK(ps[0].id == 1 && ps[0].enabled && ps[0].kind == sx::Proxy::Kind::Mtproto &&
          ps[0].secret == "ee00" && ps[0].lastUsed == 5);
    CHECK(ps[1].kind == sx::Proxy::Kind::Socks5 && ps[1].username == "u" && ps[1].password == "p");
    CHECK(sx::proxyTitle(ps[1]) == "10.0.0.2:1080  ·  SOCKS5");
    sx::Proxy p;
    CHECK(!sx::validateProxy(p).empty());
    p.server = "proxy.example";
    p.port = 70000;
    CHECK(sx::validateProxy(p).find("port") != std::string::npos);
    p.port = 443;
    p.secret = "short";
    CHECK(sx::validateProxy(p).find("secret") != std::string::npos);
    p.secret = "ee0123456789abcdef0123456789abcdef";
    CHECK(sx::validateProxy(p).empty());
    p.server = "bad host/";
    CHECK(!sx::validateProxy(p).empty());
    sx::Proxy s5;
    s5.kind = sx::Proxy::Kind::Socks5;
    s5.server = "1.2.3.4";
    s5.port = 1080;
    CHECK(sx::validateProxy(s5).empty());  // no secret needed
    sx::Proxy l;
    CHECK(sx::parseProxyLink("tg://proxy?server=x.example&port=443&secret=ee%41bc", l));
    CHECK(l.server == "x.example" && l.port == 443 && l.secret == "eeAbc" &&
          l.kind == sx::Proxy::Kind::Mtproto);
    CHECK(sx::parseProxyLink("https://t.me/socks?server=1.1.1.1&port=1080&user=a&pass=b", l));
    CHECK(l.kind == sx::Proxy::Kind::Socks5 && l.username == "a" && l.password == "b");
    CHECK(!sx::parseProxyLink("https://example.com/?server=a&port=1", l));
    CHECK(!sx::parseProxyLink("tg://proxy?server=&port=1", l));
    Json add = sx::addProxyRequest(ps[0], true);
    CHECK(str(add, "@type") == "addProxy" && boolean(add, "enable") && add.find("comment"));
    const Json &px = at(add, "proxy");
    CHECK(str(px, "@type") == "proxy" && str(px, "server") == "a.example" && num(px, "port") == 443 &&
          str(at(px, "type"), "@type") == "proxyTypeMtproto" && str(at(px, "type"), "secret") == "ee00");
    Json s5j = sx::proxyJson(ps[1]);
    CHECK(str(at(s5j, "type"), "@type") == "proxyTypeSocks5" && str(at(s5j, "type"), "username") == "u");
    Json edit = sx::editProxyRequest(ps[1], false);
    CHECK(str(edit, "@type") == "editProxy" && num(edit, "proxy_id") == 2);
    CHECK(num(sx::enableProxyRequest(2), "proxy_id") == 2);
    CHECK(str(sx::disableProxyRequest(), "@type") == "disableProxy");
    CHECK(str(sx::removeProxyRequest(2), "@type") == "removeProxy");
    Json ping = sx::pingProxyRequest(ps[0]);
    CHECK(str(ping, "@type") == "pingProxy" && str(at(ping, "proxy"), "server") == "a.example");
    CHECK(str(sx::getProxiesRequest(), "@type") == "getProxies");
}

void testFolders() {
    sx::FolderDraft d;
    d.name = "Work";
    d.included = {1, 2};
    d.excludeMuted = true;
    d.includeGroups = true;
    Json f = sx::folderJson(d);
    CHECK(str(f, "@type") == "chatFolder" &&
          str(at(at(f, "name"), "text"), "text") == "Work" &&
          str(at(f, "name"), "@type") == "chatFolderName" &&
          at(at(at(f, "name"), "text"), "entities").isArray() &&
          at(f, "included_chat_ids").arr.size() == 2 && boolean(f, "exclude_muted") &&
          boolean(f, "include_groups") && num(f, "color_id") == -1 &&
          str(at(f, "icon"), "@type") == "chatFolderIcon");
    sx::FolderDraft back;
    CHECK(sx::parseFolderJson(f, back));
    CHECK(back.name == "Work" && back.included.size() == 2 && back.excludeMuted &&
          back.includeGroups && !back.includeBots);
    CHECK(sx::validateFolder(d).empty());
    sx::FolderDraft empty;
    CHECK(sx::validateFolder(empty).find("name") != std::string::npos);
    empty.name = "Thirteen chars";
    CHECK(sx::validateFolder(empty).find("12") != std::string::npos);
    empty.name = "Пятничный";  // 9 characters, 18 bytes
    CHECK(sx::validateFolder(empty).find("at least one") != std::string::npos);
    empty.includeBots = true;
    CHECK(sx::validateFolder(empty).empty());
    Json create = sx::createFolderRequest(d);
    CHECK(str(create, "@type") == "createChatFolder" && str(at(create, "folder"), "@type") == "chatFolder");
    d.id = 4;
    Json edit = sx::editFolderRequest(d);
    CHECK(str(edit, "@type") == "editChatFolder" && num(edit, "chat_folder_id") == 4);
    Json del = sx::deleteFolderRequest(4);
    CHECK(str(del, "@type") == "deleteChatFolder" && at(del, "leave_chat_ids").isArray());
    Json reo = sx::reorderFoldersRequest({3, 1, 2}, 0);
    CHECK(str(reo, "@type") == "reorderChatFolders" && at(reo, "chat_folder_ids").arr.size() == 3 &&
          at(reo, "chat_folder_ids").arr[0].asInt() == 3 && num(reo, "main_chat_list_position") == 0);
    CHECK(str(sx::recommendedFoldersRequest(), "@type") == "getRecommendedChatFolders");
    CHECK(num(sx::folderLinksRequest(4), "chat_folder_id") == 4);
    Json cl = sx::createFolderLinkRequest(4, "Team", {9});
    CHECK(str(cl, "@type") == "createChatFolderInviteLink" && str(cl, "name") == "Team" &&
          at(cl, "chat_ids").arr.size() == 1);
    Json dl = sx::deleteFolderLinkRequest(4, "https://t.me/addlist/x");
    CHECK(str(dl, "@type") == "deleteChatFolderInviteLink" && str(dl, "invite_link") == "https://t.me/addlist/x");
    std::vector<int32_t> order = {1, 2, 3};
    CHECK(sx::moveFolder(order, 0, +1) && order[0] == 2 && order[1] == 1);
    CHECK(!sx::moveFolder(order, 0, -1));
    CHECK(!sx::moveFolder(order, 2, +1));
    CHECK(!sx::moveFolder(order, 9, -1));
    int32_t mainPos = -1;
    CHECK(sx::parseFolderOrder(parse("{\"@type\":\"updateChatFolders\",\"chat_folders\":[{\"id\":5},"
                                     "{\"id\":2}],\"main_chat_list_position\":1}"), order, mainPos));
    CHECK(order.size() == 2 && order[0] == 5 && mainPos == 1);
    std::vector<sx::Recommended> rec;
    CHECK(sx::parseRecommended(parse("{\"@type\":\"recommendedChatFolders\",\"chat_folders\":[{\"@type\":"
                                     "\"recommendedChatFolder\",\"folder\":" + f.dump() +
                                     ",\"description\":\"Your work\"}]}"), rec));
    CHECK(rec.size() == 1 && rec[0].folder.name == "Work" && rec[0].description == "Your work");
    std::vector<sx::FolderLink> links;
    CHECK(sx::parseFolderLinks(parse("{\"@type\":\"chatFolderInviteLinks\",\"invite_links\":[{\"@type\":"
                                     "\"chatFolderInviteLink\",\"invite_link\":\"L\",\"name\":\"N\","
                                     "\"chat_ids\":[1,2]}]}"), links));
    CHECK(links.size() == 1 && links[0].link == "L" && links[0].chatIds.size() == 2);
    telim::data::ChatFolder cf;
    cf.id = 8;
    cf.name = "X";
    cf.includeBots = true;
    cf.excludedChatIds = {4};
    sx::FolderDraft fd = sx::draftFromFolder(cf);
    CHECK(fd.id == 8 && fd.name == "X" && fd.includeBots && fd.excluded.size() == 1);
}

void testAppearance() {
    std::vector<sx::Background> bgs;
    CHECK(sx::parseBackgrounds(parse(
        "{\"@type\":\"backgrounds\",\"backgrounds\":["
        "{\"@type\":\"background\",\"id\":11,\"is_default\":true,\"is_dark\":false,\"name\":\"a\","
        "\"type\":{\"@type\":\"backgroundTypeFill\",\"fill\":{\"@type\":\"backgroundFillSolid\",\"color\":16711680}}},"
        "{\"@type\":\"background\",\"id\":12,\"name\":\"b\",\"type\":{\"@type\":\"backgroundTypePattern\","
        "\"fill\":{\"@type\":\"backgroundFillGradient\",\"top_color\":255,\"bottom_color\":65280,"
        "\"rotation_angle\":0},\"intensity\":50}},"
        "{\"@type\":\"background\",\"id\":13,\"name\":\"c\",\"type\":{\"@type\":\"backgroundTypeFill\","
        "\"fill\":{\"@type\":\"backgroundFillFreeformGradient\",\"colors\":[1,2,3,4]}}},"
        "{\"@type\":\"background\",\"id\":14,\"name\":\"d\",\"type\":{\"@type\":\"backgroundTypeWallpaper\","
        "\"is_blurred\":false,\"is_moving\":false}}]}"), bgs));
    CHECK(bgs.size() == 4);
    CHECK(bgs[0].kind == "fill" && bgs[0].isDefault && bgs[0].colors.size() == 1 &&
          bgs[0].colors[0] == 0xFF0000);
    CHECK(bgs[1].kind == "pattern" && bgs[1].colors.size() == 2 && bgs[1].colors[1] == 0x00FF00);
    CHECK(bgs[2].colors.size() == 4 && bgs[3].kind == "wallpaper" && bgs[3].colors.empty());
    CHECK(sx::chatBgForBackground(bgs[0]) == "cloud:11:solid:FF0000");
    CHECK(sx::chatBgForBackground(bgs[1]) == "cloud:12:gradient:0000FF:00FF00");
    CHECK(sx::chatBgForBackground(bgs[3]) == "cloud:14:");
    sx::ChatBg cb = sx::parseChatBg("cloud:12:gradient:0000FF:00FF00");
    CHECK(cb.kind == sx::ChatBg::Kind::Gradient && cb.top == 0x0000FF && cb.bottom == 0x00FF00);
    CHECK(sx::parseChatBg("cloud:14:").kind == sx::ChatBg::Kind::None);
    CHECK(sx::parseChatBg("solid:zzzzzz").kind == sx::ChatBg::Kind::None);
    CHECK(sx::parseChatBg("").kind == sx::ChatBg::Kind::None);
    sx::ChatBg solid = sx::parseChatBg("solid:D6E4F0");
    CHECK(solid.kind == sx::ChatBg::Kind::Solid && solid.top == 0xD6E4F0);
    CHECK(sx::chatBgValue(solid) == "solid:D6E4F0");
    uint32_t c = 0;
    CHECK(sx::parseHexColor("#a8c8f0", c) && c == 0xA8C8F0);
    CHECK(!sx::parseHexColor("12345", c) && !sx::parseHexColor("GGGGGG", c));
    CHECK(sx::hexColor(0xABC) == "000ABC");
    Json set = sx::setDefaultBackgroundRequest(bgs[1], true);
    CHECK(str(set, "@type") == "setDefaultBackground" &&
          str(at(set, "background"), "@type") == "inputBackgroundRemote" &&
          num(at(set, "background"), "background_id") == 12 &&
          str(at(set, "type"), "@type") == "backgroundTypePattern" && boolean(set, "for_dark_theme"));
    Json fillSolid = sx::setFillBackgroundRequest(0x112233, 0x112233, false);
    CHECK(at(fillSolid, "background").isNull() &&
          str(at(fillSolid, "type"), "@type") == "backgroundTypeFill" &&
          str(at(at(fillSolid, "type"), "fill"), "@type") == "backgroundFillSolid" &&
          num(at(at(fillSolid, "type"), "fill"), "color") == 0x112233);
    Json fillGrad = sx::setFillBackgroundRequest(0x000000, 0xFFFFFF, false);
    const Json &gf = at(at(fillGrad, "type"), "fill");
    CHECK(str(gf, "@type") == "backgroundFillGradient" && num(gf, "top_color") == 0 &&
          num(gf, "bottom_color") == 0xFFFFFF && num(gf, "rotation_angle") == 0);
    Json inst = sx::installedBackgroundsRequest(true);
    CHECK(str(inst, "@type") == "getInstalledBackgrounds" && boolean(inst, "for_dark_theme"));
    std::vector<uint8_t> px = sx::gradientPixels(0x000000, 0xFF8000, 2, 3);
    CHECK(px.size() == 24);
    CHECK(px[0] == 0 && px[3] == 255);                // top row black
    CHECK(px[4 * 2 + 0] == 128 && px[4 * 2 + 1] == 64);  // middle row
    CHECK(px[4 * 4 + 0] == 255 && px[4 * 4 + 1] == 128 && px[4 * 4 + 2] == 0);  // bottom
    CHECK(sx::gradientPixels(1, 2, 0, 5).empty());
    CHECK(sx::systemPrefersDark(1, nullptr));
    CHECK(!sx::systemPrefersDark(2, "Adwaita:dark"));
    CHECK(sx::systemPrefersDark(0, "Adwaita:dark"));
    CHECK(sx::systemPrefersDark(0, "Yaru-dark"));
    CHECK(!sx::systemPrefersDark(0, "Adwaita"));
    CHECK(!sx::systemPrefersDark(0, nullptr));
    // Store accessors (theme mode default follows the old dark flag).
    telim::settings::Store store;
    store.setPath("/tmp/telim-test-notify-settings-2.conf");
    CHECK(store.themeMode() == 1);
    store.setDark(true);
    CHECK(store.themeMode() == 2);
    store.setThemeMode(0);
    CHECK(store.themeMode() == 0);
    CHECK(store.fontScalePercent() == 100);
    store.setFontScalePercent(400);
    CHECK(store.fontScalePercent() == 150);
    store.setFontScalePercent(10);
    CHECK(store.fontScalePercent() == 80);
    store.setChatBackground("solid:010203");
    CHECK(store.chatBackground() == "solid:010203");
}

void testRouting() {
    telim::data::Session s = makeSession();
    telim::TdClient td;
    telim::ApiWrap api(td, s);
    sx::State st;
    int64_t fast = sx::track(st, api, sx::storageFastRequest(), sx::kOpStorageFast);
    int64_t opt = sx::track(st, api, sx::clearCacheRequest({}, {}), sx::kOpOptimize);
    int64_t pres = sx::track(st, api, sx::autoDlPresetsRequest(), sx::kOpPresets);
    int64_t addp = sx::track(st, api, sx::getProxiesRequest(), sx::kOpAddProxy);
    int64_t ping = sx::track(st, api, sx::getProxiesRequest(), sx::kOpPingProxy, 1);
    int64_t ping2 = sx::track(st, api, sx::getProxiesRequest(), sx::kOpPingProxy, 2);
    int64_t exc = sx::track(st, api, nt::exceptionsRequest(nt::Scope::Groups), sx::kOpExceptions, 1);
    int64_t bg = sx::track(st, api, sx::installedBackgroundsRequest(false), sx::kOpBackgrounds);
    int64_t rm = sx::track(st, api, sx::removeProxyRequest(1), sx::kOpRemoveProxy, 1);
    CHECK(fast && opt && pres && st.ops.size() == 9);
    auto with = [](Json j, int64_t extra) {
        j.set("@extra", Json::makeInt(extra));
        return j;
    };
    CHECK(sx::applyFrame(st, s, with(parse("{\"@type\":\"storageStatisticsFast\",\"files_size\":99,"
                                           "\"file_count\":1}"), fast)));
    CHECK(st.fast.loaded && st.fast.filesSize == 99);
    CHECK(!sx::applyFrame(st, s, with(parse("{\"@type\":\"storageStatisticsFast\"}"), fast)));
    st.storageRequested = true;
    st.clearing = true;
    CHECK(sx::applyFrame(st, s, with(parse("{\"@type\":\"storageStatistics\",\"size\":2097152,"
                                           "\"count\":3,\"by_chat\":[]}"), opt)));
    CHECK(!st.clearing && !st.storageRequested &&
          st.storageStatus == "Cleared 2.0 MB (3 files).");
    CHECK(sx::applyFrame(st, s, with(parse(
        "{\"@type\":\"autoDownloadSettingsPresets\","
        "\"low\":{\"@type\":\"autoDownloadSettings\",\"max_photo_file_size\":1},"
        "\"medium\":{\"@type\":\"autoDownloadSettings\",\"max_photo_file_size\":2},"
        "\"high\":{\"@type\":\"autoDownloadSettings\",\"max_photo_file_size\":3}}"), pres)));
    CHECK(st.presetsLoaded && st.currentInit && st.current[0].maxPhoto == 2 &&
          st.current[1].maxPhoto == 1 && !st.current[2].enabled);
    sx::Proxy old;
    old.id = 1;
    old.enabled = true;
    st.proxies = {old};
    CHECK(sx::applyFrame(st, s, with(parse(
        "{\"@type\":\"addedProxy\",\"id\":4,\"is_enabled\":true,\"proxy\":{\"@type\":\"proxy\","
        "\"server\":\"n\",\"port\":1,\"type\":{\"@type\":\"proxyTypeSocks5\"}}}"), addp)));
    CHECK(st.proxies.size() == 2 && !st.proxies[0].enabled && st.proxies[1].enabled);
    CHECK(sx::applyFrame(st, s, with(parse("{\"@type\":\"seconds\",\"seconds\":0.084}"), ping)));
    CHECK(st.pings[1] == "84 ms");
    CHECK(sx::applyFrame(st, s, with(parse("{\"@type\":\"error\",\"code\":400,\"message\":\"X\"}"), ping2)));
    CHECK(st.pings[2] == "Unavailable");
    CHECK(sx::applyFrame(st, s, with(parse("{\"@type\":\"chats\",\"total_count\":2,"
                                           "\"chat_ids\":[2,5]}"), exc)));
    CHECK(st.exceptionsLoaded[1] && st.exceptions[1].size() == 2);
    CHECK(sx::applyFrame(st, s, with(parse("{\"@type\":\"backgrounds\",\"backgrounds\":[]}"), bg)));
    CHECK(st.backgrounds.empty());
    CHECK(sx::applyFrame(st, s, with(parse("{\"@type\":\"ok\"}"), rm)));
    CHECK(st.proxies.size() == 1 && st.proxies[0].id == 4);
    CHECK(st.ops.empty() && st.opArg.empty());
    // Unknown extras and plain updates are not consumed.
    CHECK(!sx::applyFrame(st, s, with(parse("{\"@type\":\"ok\"}"), 999999)));
    CHECK(!sx::applyFrame(st, s, parse("{\"@type\":\"updateChatFolders\",\"chat_folders\":"
                                       "[{\"id\":3}],\"main_chat_list_position\":0}")));
    CHECK(st.order.size() == 1 && st.order[0] == 3);
    // beginFolderEdit loads the folder.
    telim::data::ChatFolder wf;
    wf.id = 3;
    wf.name = "Work";
    wf.includedChatIds = {1};
    s.setFolder(wf);
    sx::beginFolderEdit(st, s, 3);
    CHECK(st.draft.id == 3 && std::string(st.draftName) == "Work" && st.draft.included.size() == 1);
    sx::beginFolderEdit(st, s, 0);
    CHECK(st.draft.id == 0 && st.draftName[0] == 0);
}

void testMock() {
    telim::data::Session s = makeSession();
    s.chat(3)->mute = telim::data::Chat::Mute::Muted;
    telim::data::ChatFolder wf;
    wf.id = 1;
    wf.name = "Work";
    s.setFolder(wf);
    sx::State st;
    sx::seedMock(st, s);
    CHECK(st.fast.loaded && st.stats.loaded && !st.stats.totals.empty() && !st.stats.chats.empty());
    CHECK(st.presetsLoaded && st.currentInit && sx::matchPreset(st.current[0], st.presets) == 1);
    CHECK(st.proxies.size() == 2 && st.proxies[0].enabled &&
          sx::validateProxy(st.proxies[0]).empty() && sx::validateProxy(st.proxies[1]).empty());
    CHECK(st.order.size() == 1 && st.recommended.size() == 2 &&
          sx::validateFolder(st.recommended[0].folder).empty());
    CHECK(st.backgrounds.size() == 3 && st.backgrounds[0].type.tdType() == "backgroundTypeFill" &&
          st.backgrounds[2].type.tdType() == "backgroundTypePattern");
    CHECK(st.exceptionsLoaded[0] && !st.exceptions[2].empty() && st.exceptions[2][0] == 3);
}

}  // namespace

int main() {
    testEncoding();
    testParsers();
    testFakeBus();
    testNoBus();
    testCenterPolicy();
    testCenterGrouping();
    testCenterFrames();
    testDnd();
    testRequests();
    testTone();
    testRingTone();
    testStorage();
    testAutoDownload();
    testProxy();
    testFolders();
    testAppearance();
    testRouting();
    testMock();
    std::printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
