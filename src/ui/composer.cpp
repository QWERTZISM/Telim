// Telim — composer logic (batch 3). See composer.h.
#include "ui/composer.h"
#include "ui/i18n.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace telim::composer {

// ------------------------------------------------------------ formatting

int utf16Length(const std::string &s) {
    int n = 0;
    for (size_t i = 0; i < s.size();) {
        unsigned char c = (unsigned char)s[i];
        size_t len = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3
                     : (c >> 3) == 30 ? 4 : 1;
        n += len == 4 ? 2 : 1;
        i += len;
    }
    return n;
}

namespace {

struct Marker {
    const char *tok;
    const char *type;
};
const Marker kPairs[] = {
    {"**", "textEntityTypeBold"},       {"__", "textEntityTypeItalic"},
    {"++", "textEntityTypeUnderline"},  {"~~", "textEntityTypeStrikethrough"},
    {"||", "textEntityTypeSpoiler"},
};

bool startsWith(const std::string &s, size_t at, const char *tok) {
    size_t n = std::char_traits<char>::length(tok);
    return at + n <= s.size() && s.compare(at, n, tok) == 0;
}

bool isMarkerChar(char c) {
    return c == '*' || c == '_' || c == '+' || c == '~' || c == '|' ||
           c == '`' || c == '[' || c == ']' || c == '(' || c == ')' ||
           c == '\\';
}

// Find an unescaped occurrence of tok at or after `from` and before `end`.
size_t findClose(const std::string &s, size_t from, size_t end,
                 const char *tok) {
    size_t n = std::char_traits<char>::length(tok);
    for (size_t i = from; i + n <= end; i++) {
        if (s[i] == '\\') {
            i++;
            continue;
        }
        if (s.compare(i, n, tok) == 0) return i;
    }
    return std::string::npos;
}

void parseSpan(const std::string &s, size_t begin, size_t end,
               FormattedText &out);

void addEntity(FormattedText &out, size_t startByte, const char *type,
               const std::string &url = "", const std::string &lang = "") {
    int off = utf16Length(out.text.substr(0, startByte));
    int len = utf16Length(out.text.substr(startByte));
    if (len <= 0) return;
    Entity e;
    e.offset = off;
    e.length = len;
    e.type = type;
    e.url = url;
    e.language = lang;
    out.entities.push_back(std::move(e));
}

void parseSpan(const std::string &s, size_t begin, size_t end,
               FormattedText &out) {
    size_t i = begin;
    while (i < end) {
        char c = s[i];
        if (c == '\\' && i + 1 < end && isMarkerChar(s[i + 1])) {
            out.text += s[i + 1];
            i += 2;
            continue;
        }
        // ```pre``` (optional language on the first line).
        if (startsWith(s, i, "```")) {
            size_t close = findClose(s, i + 3, end, "```");
            if (close != std::string::npos && close > i + 3) {
                std::string body = s.substr(i + 3, close - i - 3);
                std::string lang;
                size_t nl = body.find('\n');
                if (nl != std::string::npos && nl > 0 &&
                    body.find(' ') > nl) {
                    bool word = true;
                    for (size_t k = 0; k < nl; k++)
                        if (!std::isalnum((unsigned char)body[k]) &&
                            body[k] != '+' && body[k] != '-' &&
                            body[k] != '#')
                            word = false;
                    if (word) {
                        lang = body.substr(0, nl);
                        body = body.substr(nl + 1);
                    }
                }
                if (!body.empty() && body.front() == '\n') body.erase(0, 1);
                if (!body.empty() && body.back() == '\n') body.pop_back();
                if (!body.empty()) {
                    size_t start = out.text.size();
                    out.text += body;
                    addEntity(out, start,
                              lang.empty() ? "textEntityTypePre"
                                           : "textEntityTypePreCode",
                              "", lang);
                    i = close + 3;
                    continue;
                }
            }
        }
        if (c == '`') {
            size_t close = s.find('`', i + 1);
            if (close != std::string::npos && close < end && close > i + 1) {
                size_t start = out.text.size();
                out.text += s.substr(i + 1, close - i - 1);
                addEntity(out, start, "textEntityTypeCode");
                i = close + 1;
                continue;
            }
        }
        if (c == '[') {
            size_t mid = findClose(s, i + 1, end, "](");
            if (mid != std::string::npos && mid > i + 1) {
                size_t close = s.find(')', mid + 2);
                if (close != std::string::npos && close < end &&
                    close > mid + 2) {
                    std::string url = s.substr(mid + 2, close - mid - 2);
                    if (url.find(' ') == std::string::npos &&
                        url.find('\n') == std::string::npos) {
                        size_t start = out.text.size();
                        parseSpan(s, i + 1, mid, out);
                        addEntity(out, start, "textEntityTypeTextUrl", url);
                        i = close + 1;
                        continue;
                    }
                }
            }
        }
        bool handled = false;
        for (const Marker &m : kPairs) {
            if (!startsWith(s, i, m.tok)) continue;
            size_t close = findClose(s, i + 2, end, m.tok);
            if (close == std::string::npos || close == i + 2) break;
            size_t start = out.text.size();
            parseSpan(s, i + 2, close, out);
            addEntity(out, start, m.type);
            i = close + 2;
            handled = true;
            break;
        }
        if (handled) continue;
        out.text += c;
        i++;
    }
}

}  // namespace

FormattedText parseMarkup(const std::string &src) {
    FormattedText out;
    parseSpan(src, 0, src.size(), out);
    std::stable_sort(out.entities.begin(), out.entities.end(),
                     [](const Entity &a, const Entity &b) {
                         if (a.offset != b.offset) return a.offset < b.offset;
                         return a.length > b.length;
                     });
    return out;
}

bool hasFormatting(const std::string &src) {
    return !parseMarkup(src).entities.empty();
}

Json formattedTextJson(const FormattedText &ft) {
    Json f = Json::makeObj();
    f.set("@type", Json::makeStr("formattedText"));
    f.set("text", Json::makeStr(ft.text));
    Json arr = Json::makeArr();
    for (const Entity &e : ft.entities) {
        Json ent = Json::makeObj();
        ent.set("@type", Json::makeStr("textEntity"));
        ent.set("offset", Json::makeInt(e.offset));
        ent.set("length", Json::makeInt(e.length));
        Json type = Json::makeObj();
        type.set("@type", Json::makeStr(e.type));
        if (e.type == "textEntityTypeTextUrl")
            type.set("url", Json::makeStr(e.url));
        if (e.type == "textEntityTypePreCode")
            type.set("language", Json::makeStr(e.language));
        ent.set("type", std::move(type));
        arr.push(std::move(ent));
    }
    f.set("entities", std::move(arr));
    return f;
}

WrapResult applyFormat(const std::string &text, int a, int b, Format f) {
    int len = (int)text.size();
    if (a > b) std::swap(a, b);
    a = std::clamp(a, 0, len);
    b = std::clamp(b, 0, len);
    WrapResult r;
    std::string sel = text.substr((size_t)a, (size_t)(b - a));
    if (f == Format::Link) {
        const std::string urlHint = "https://";
        r.text = text.substr(0, (size_t)a) + "[" + sel + "](" + urlHint +
                 ")" + text.substr((size_t)b);
        r.selStart = a + 1 + (int)sel.size() + 2;
        r.selEnd = r.selStart + (int)urlHint.size();
        return r;
    }
    std::string tok;
    switch (f) {
        case Format::Bold: tok = "**"; break;
        case Format::Italic: tok = "__"; break;
        case Format::Underline: tok = "++"; break;
        case Format::Strike: tok = "~~"; break;
        case Format::Spoiler: tok = "||"; break;
        case Format::Mono:
            tok = sel.find('\n') != std::string::npos ? "```" : "`";
            break;
        default: break;
    }
    int n = (int)tok.size();
    // Toggle off: the selection is already wrapped in this marker.
    if (a >= n && b + n <= len &&
        text.compare((size_t)(a - n), (size_t)n, tok) == 0 &&
        text.compare((size_t)b, (size_t)n, tok) == 0) {
        r.text = text.substr(0, (size_t)(a - n)) + sel +
                 text.substr((size_t)(b + n));
        r.selStart = a - n;
        r.selEnd = b - n;
        return r;
    }
    if (tok == "```") {
        r.text = text.substr(0, (size_t)a) + "```\n" + sel + "\n```" +
                 text.substr((size_t)b);
        r.selStart = a + 4;
        r.selEnd = r.selStart + (int)sel.size();
        return r;
    }
    r.text = text.substr(0, (size_t)a) + tok + sel + tok +
             text.substr((size_t)b);
    r.selStart = a + n;
    r.selEnd = b + n;
    return r;
}

bool formatForShortcut(char key, bool ctrl, bool shift, Format &out) {
    if (!ctrl) return false;
    if (!shift) {
        if (key == 'B') { out = Format::Bold; return true; }
        if (key == 'I') { out = Format::Italic; return true; }
        if (key == 'U') { out = Format::Underline; return true; }
        if (key == 'K') { out = Format::Link; return true; }
        return false;
    }
    if (key == 'X') { out = Format::Strike; return true; }
    if (key == 'M') { out = Format::Mono; return true; }
    if (key == 'P') { out = Format::Spoiler; return true; }
    return false;
}

// ------------------------------------------------------- composer state

std::string clockLabel(int seconds) {
    if (seconds < 0) seconds = 0;
    char buf[32];
    if (seconds >= 3600)
        std::snprintf(buf, sizeof buf, "%d:%02d:%02d", seconds / 3600,
                      (seconds / 60) % 60, seconds % 60);
    else
        std::snprintf(buf, sizeof buf, "%d:%02d", seconds / 60, seconds % 60);
    return buf;
}

Availability availability(const Rights &r, double nowSec) {
    Availability a;
    bool isChannel = r.kind == "Channel";
    bool isGroup = r.kind == "Group";
    bool admin = r.member == Member::Admin || r.member == Member::Creator;
    if (r.member == Member::Banned) {
        a.block = Block::Banned;
        a.text = isChannel ? i18n::tr("telim_removed_channel")
                           : i18n::tr("telim_removed_group");
        return a;
    }
    if (isChannel) {
        if (r.member == Member::Left || r.member == Member::Unknown) {
            if (r.member == Member::Left) {
                a.block = Block::JoinChannel;
                a.action = "Join";
                return a;
            }
        }
        if (r.member == Member::Creator ||
            (r.member == Member::Admin && r.canPostMessages))
            return a;
        // Members (and admins without the post right) get the mute bar.
        a.block = Block::ChannelBar;
        a.action = r.muted ? "Unmute" : "Mute";
        return a;
    }
    if (isGroup && r.member == Member::Left) {
        a.block = Block::JoinGroup;
        a.action = "Join";
        a.text = i18n::tr("telim_left_group");
        return a;
    }
    if (r.member == Member::Restricted && !r.memberCanSendBasic) {
        a.block = Block::Restricted;
        if (r.restrictedUntil > 0) {
            int left = (int)std::max<double>(0, (double)r.restrictedUntil - nowSec);
            a.text = "You are restricted from writing here for " +
                     clockLabel(left);
            a.secondsLeft = left;
        } else {
            a.text = "You are restricted from writing here";
        }
        return a;
    }
    if (isGroup && !admin && !r.canSendBasic) {
        a.block = Block::NoRights;
        a.text = i18n::tr("telim_admins_only");
        return a;
    }
    if (isGroup && !admin && r.slowModeDelay > 0 &&
        r.slowModeExpiresAt > nowSec) {
        a.block = Block::SlowMode;
        a.secondsLeft = (int)std::ceil(r.slowModeExpiresAt - nowSec);
        a.text = "Slow mode is on: you can send again in " +
                 clockLabel(a.secondsLeft);
        return a;
    }
    return a;
}

Mode composerMode(const Availability &a, bool hasText, RecState rec) {
    if (!a.canType()) return Mode::Disabled;
    if (rec == RecState::Recording) return Mode::Recording;
    if (rec == RecState::Locked) return Mode::Locked;
    return hasText ? Mode::Text : Mode::Empty;
}

std::string trailingControl(Mode m, const Availability &a) {
    switch (m) {
        case Mode::Disabled: return "";
        case Mode::Empty: return "mic";
        case Mode::Text:
            return a.block == Block::SlowMode ? "slowmode" : "send";
        case Mode::Recording: return "mic";
        case Mode::Locked: return "send";
    }
    return "";
}

// ------------------------------------------------- voice record gesture

RecordOutcome recordPress(RecordGesture &g, float x, float y, double now) {
    RecordOutcome o;
    if (g.state != RecState::Idle) return o;
    g = RecordGesture{};
    g.state = RecState::Recording;
    g.startX = x;
    g.startY = y;
    g.startedAt = now;
    o.start = true;
    return o;
}

RecordOutcome recordMove(RecordGesture &g, float x, float y) {
    RecordOutcome o;
    if (g.state != RecState::Recording) return o;
    g.dx = x - g.startX;
    g.dy = y - g.startY;
    if (std::fabs(g.dx) > 4 || std::fabs(g.dy) > 4) g.moved = true;
    if (g.dx <= -kCancelDistance) {
        g = RecordGesture{};
        o.cancel = true;
        o.reason = "cancelled";
        return o;
    }
    if (g.dy <= -kLockDistance) {
        g.state = RecState::Locked;
        g.dx = g.dy = 0;
        o.locked = true;
    }
    return o;
}

RecordOutcome recordRelease(RecordGesture &g, double now) {
    RecordOutcome o;
    if (g.state != RecState::Recording) return o;
    double held = now - g.startedAt;
    if (held < kTapSeconds && !g.moved) {
        // A click: keep recording hands-free.
        g.state = RecState::Locked;
        g.dx = g.dy = 0;
        o.locked = true;
        return o;
    }
    double started = g.startedAt;
    g = RecordGesture{};
    if (now - started < kMinSeconds) {
        o.cancel = true;
        o.reason = "too short";
        return o;
    }
    o.send = true;
    return o;
}

RecordOutcome recordEscape(RecordGesture &g) {
    RecordOutcome o;
    if (g.state == RecState::Idle) return o;
    g = RecordGesture{};
    o.cancel = true;
    o.reason = "cancelled";
    return o;
}

RecordOutcome recordSendLocked(RecordGesture &g, double now) {
    RecordOutcome o;
    if (g.state != RecState::Locked) return o;
    double started = g.startedAt;
    g = RecordGesture{};
    if (now - started < kMinSeconds) {
        o.cancel = true;
        o.reason = "too short";
        return o;
    }
    o.send = true;
    return o;
}

RecordOutcome recordCancelLocked(RecordGesture &g) {
    return recordEscape(g);
}

float cancelProgress(const RecordGesture &g) {
    if (g.state != RecState::Recording || g.dx >= 0) return 0;
    return std::min(1.0f, -g.dx / kCancelDistance);
}

// ------------------------------------------------------------ waveform

std::vector<uint8_t> waveformFromLevels(const std::vector<float> &levels,
                                        int count) {
    std::vector<uint8_t> out;
    if (count <= 0) return out;
    out.assign((size_t)count, 0);
    if (levels.empty()) return out;
    float peak = 0;
    for (float v : levels) peak = std::max(peak, v);
    if (peak <= 0) return out;
    size_t n = levels.size();
    for (int i = 0; i < count; i++) {
        size_t a = (size_t)i * n / (size_t)count;
        size_t b = std::max(a + 1, (size_t)(i + 1) * n / (size_t)count);
        float m = 0;
        for (size_t k = a; k < b && k < n; k++) m = std::max(m, levels[k]);
        int v = (int)std::lround(m / peak * 31.0f);
        out[(size_t)i] = (uint8_t)std::clamp(v, 0, 31);
    }
    return out;
}

std::vector<uint8_t> packWaveform5(const std::vector<uint8_t> &samples) {
    size_t bits = samples.size() * 5;
    std::vector<uint8_t> out((bits + 7) / 8, 0);
    for (size_t i = 0; i < samples.size(); i++) {
        uint32_t v = samples[i] & 0x1F;
        size_t bit = i * 5;
        out[bit / 8] |= (uint8_t)((v << (bit % 8)) & 0xFF);
        if (bit % 8 > 3 && bit / 8 + 1 < out.size())
            out[bit / 8 + 1] |= (uint8_t)(v >> (8 - bit % 8));
    }
    return out;
}

std::vector<uint8_t> unpackWaveform5(const std::vector<uint8_t> &packed,
                                     size_t count) {
    std::vector<uint8_t> out;
    size_t avail = packed.size() * 8 / 5;
    if (count > avail) count = avail;
    for (size_t i = 0; i < count; i++) {
        size_t bit = i * 5;
        uint32_t word = packed[bit / 8];
        if (bit / 8 + 1 < packed.size())
            word |= (uint32_t)packed[bit / 8 + 1] << 8;
        out.push_back((uint8_t)((word >> (bit % 8)) & 0x1F));
    }
    return out;
}

std::string base64Encode(const std::vector<uint8_t> &in) {
    static const char *tbl =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    size_t i = 0;
    for (; i + 2 < in.size(); i += 3) {
        uint32_t v = (uint32_t)in[i] << 16 | (uint32_t)in[i + 1] << 8 | in[i + 2];
        out += tbl[(v >> 18) & 63];
        out += tbl[(v >> 12) & 63];
        out += tbl[(v >> 6) & 63];
        out += tbl[v & 63];
    }
    if (i + 1 == in.size()) {
        uint32_t v = (uint32_t)in[i] << 16;
        out += tbl[(v >> 18) & 63];
        out += tbl[(v >> 12) & 63];
        out += "==";
    } else if (i + 2 == in.size()) {
        uint32_t v = (uint32_t)in[i] << 16 | (uint32_t)in[i + 1] << 8;
        out += tbl[(v >> 18) & 63];
        out += tbl[(v >> 12) & 63];
        out += tbl[(v >> 6) & 63];
        out += '=';
    }
    return out;
}

// ---------------------------------------------------------------- paste

namespace {
int hexVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
std::string percentDecode(const std::string &s) {
    std::string out;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '%' && i + 2 < s.size() && hexVal(s[i + 1]) >= 0 &&
            hexVal(s[i + 2]) >= 0) {
            out += (char)(hexVal(s[i + 1]) * 16 + hexVal(s[i + 2]));
            i += 2;
        } else {
            out += s[i];
        }
    }
    return out;
}
}  // namespace

std::vector<std::string> pastedFilePaths(
    const std::string &clip,
    const std::function<bool(const std::string &)> &isFile) {
    std::vector<std::string> paths;
    size_t start = 0;
    while (start <= clip.size()) {
        size_t nl = clip.find('\n', start);
        std::string line = clip.substr(
            start, nl == std::string::npos ? std::string::npos : nl - start);
        start = nl == std::string::npos ? clip.size() + 1 : nl + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
            line.pop_back();
        size_t lead = line.find_first_not_of(' ');
        if (lead == std::string::npos) continue;
        line = line.substr(lead);
        if (line == "copy" || line == "cut") continue;  // gnome-copied-files header
        std::string path;
        if (line.rfind("file://", 0) == 0) {
            path = percentDecode(line.substr(7));
            // file://host/path: drop a host part.
            if (!path.empty() && path[0] != '/') {
                size_t slash = path.find('/');
                if (slash == std::string::npos) return {};
                path = path.substr(slash);
            }
        } else if (line[0] == '/') {
            path = line;
        } else {
            return {};
        }
        if (!isFile(path)) return {};
        paths.push_back(path);
    }
    return paths;
}

bool looksLikeImagePath(const std::string &path) {
    size_t dot = path.rfind('.');
    if (dot == std::string::npos) return false;
    std::string ext = path.substr(dot + 1);
    for (char &c : ext) c = (char)std::tolower((unsigned char)c);
    return ext == "png" || ext == "jpg" || ext == "jpeg" || ext == "webp" ||
           ext == "gif" || ext == "bmp";
}

// ------------------------------------------------------------- layout

int wrappedLineCount(const std::string &text, float width,
                     const std::function<float(const std::string &)> &measure) {
    if (width <= 1) return 1;
    int lines = 0;
    size_t start = 0;
    while (true) {
        size_t nl = text.find('\n', start);
        std::string para = text.substr(
            start, nl == std::string::npos ? std::string::npos : nl - start);
        // Greedy word wrap of one paragraph.
        int pl = 1;
        std::string line;
        size_t i = 0;
        while (i < para.size()) {
            size_t sp = para.find(' ', i);
            std::string word = para.substr(
                i, sp == std::string::npos ? std::string::npos : sp - i + 1);
            i = sp == std::string::npos ? para.size() : sp + 1;
            std::string cand = line + word;
            if (!line.empty() && measure(cand) > width) {
                pl++;
                line = word;
            } else {
                line = cand;
            }
            // A single word wider than the field breaks by width.
            while (measure(line) > width && line.size() > 1) {
                pl++;
                size_t keep = (size_t)std::max(
                    1.0f, (float)line.size() * width / measure(line));
                line = line.substr(std::min(keep, line.size() - 1));
            }
        }
        lines += pl;
        if (nl == std::string::npos) break;
        start = nl + 1;
    }
    return std::max(1, lines);
}

float fieldHeight(const std::string &text, float width, float lineHeight,
                  float padY, float minHeight, float maxHeight,
                  const std::function<float(const std::string &)> &measure) {
    int lines = wrappedLineCount(text, width, measure);
    float h = lines * lineHeight + padY * 2;
    return std::clamp(h, minHeight, maxHeight);
}

bool stripEnterNewline(const std::string &before, const std::string &after,
                       std::string &out) {
    if (after.size() <= before.size() && after == before) return false;
    size_t p = 0;
    while (p < before.size() && p < after.size() && before[p] == after[p]) p++;
    size_t s = 0;
    while (s < before.size() - p && s < after.size() - p &&
           before[before.size() - 1 - s] == after[after.size() - 1 - s])
        s++;
    // The inserted span is after[p, after.size() - s). Backtrack p when a
    // newline was appended right after an existing one (prefix matching
    // can swallow it): the span still contains a newline then.
    size_t endIns = after.size() - s;
    size_t nl = std::string::npos;
    for (size_t i = endIns; i > p; i--)
        if (after[i - 1] == '\n') {
            nl = i - 1;
            break;
        }
    if (nl == std::string::npos) {
        // Pure newline insert next to an identical newline: the diff span
        // is empty but one more byte exists.
        if (after.size() == before.size() + 1 && p < after.size() &&
            after[p] == '\n') {
            nl = p;
        } else {
            return false;
        }
    }
    out = after.substr(0, nl) + after.substr(nl + 1);
    return true;
}

}  // namespace telim::composer
