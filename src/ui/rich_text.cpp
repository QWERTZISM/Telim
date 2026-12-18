// Telim — rich text layout, see rich_text.h.
#include "rich_text.h"

#include <algorithm>
#include <cctype>

namespace telim::richtext {

uint32_t styleForType(const std::string &type) {
    if (type == "textEntityTypeBold") return kBold;
    if (type == "textEntityTypeItalic") return kItalic;
    if (type == "textEntityTypeUnderline") return kUnderline;
    if (type == "textEntityTypeStrikethrough") return kStrike;
    if (type == "textEntityTypeSpoiler") return kSpoiler;
    if (type == "textEntityTypeCode") return kCode;
    if (type == "textEntityTypePre" || type == "textEntityTypePreCode")
        return kPre;
    if (type == "textEntityTypeUrl" || type == "textEntityTypeTextUrl" ||
        type == "textEntityTypeEmailAddress")
        return kLink;
    if (type == "textEntityTypeMention" ||
        type == "textEntityTypeMentionName" ||
        type == "textEntityTypeHashtag" || type == "textEntityTypeCashtag" ||
        type == "textEntityTypeBotCommand" ||
        type == "textEntityTypePhoneNumber")
        return kEntity;
    if (type == "textEntityTypeCustomEmoji") return kCustomEmoji;
    return kPlain;
}

int64_t customEmojiIdOf(const std::string &url) {
    if (url.rfind("ce:", 0) != 0) return 0;
    try {
        return std::stoll(url.substr(3));
    } catch (...) {
        return 0;
    }
}

std::vector<data::TextEntity> entitiesFromFormattedText(const Json &ft) {
    return data::parseTextEntities(ft);
}

namespace {

// Length in bytes of the UTF-8 sequence starting with byte c.
size_t seqLen(unsigned char c) {
    if (c < 0x80) return 1;
    if ((c >> 5) == 0x6) return 2;
    if ((c >> 4) == 0xE) return 3;
    if ((c >> 3) == 0x1E) return 4;
    return 1;  // stray continuation byte: step over it
}

}  // namespace

size_t byteOffsetForUtf16(const std::string &s, int u16) {
    if (u16 <= 0) return 0;
    size_t i = 0;
    int units = 0;
    while (i < s.size() && units < u16) {
        size_t n = seqLen((unsigned char)s[i]);
        units += n == 4 ? 2 : 1;
        i += n;
    }
    return std::min(i, s.size());
}

std::vector<Span> buildSpans(const std::string &text,
                             const std::vector<data::TextEntity> &entities) {
    std::vector<Span> out;
    if (text.empty()) return out;
    // Per-byte style, url index and spoiler id.
    std::vector<uint32_t> style(text.size(), kPlain);
    std::vector<int> urlIdx(text.size(), -1);
    std::vector<int> spoiler(text.size(), -1);
    std::vector<std::string> urls;
    for (size_t ei = 0; ei < entities.size(); ei++) {
        const data::TextEntity &e = entities[ei];
        uint32_t st = styleForType(e.type);
        if (st == kPlain || e.length <= 0) continue;
        size_t a = byteOffsetForUtf16(text, e.offset);
        size_t b = byteOffsetForUtf16(text, e.offset + e.length);
        if (a >= b) continue;
        int ui = -1;
        if (st == kLink) {
            std::string url = e.url;
            std::string covered = text.substr(a, b - a);
            if (url.empty()) {
                url = e.type == "textEntityTypeEmailAddress"
                          ? "mailto:" + covered
                          : covered;
                if (e.type == "textEntityTypeUrl" &&
                    url.find("://") == std::string::npos)
                    url = "https://" + url;
            }
            urls.push_back(url);
            ui = (int)urls.size() - 1;
        } else if (st == kCustomEmoji) {
            urls.push_back("ce:" + std::to_string(e.customEmojiId));
            ui = (int)urls.size() - 1;
        }
        for (size_t i = a; i < b; i++) {
            style[i] |= st;
            if (ui >= 0) urlIdx[i] = ui;
            if (st == kSpoiler) spoiler[i] = (int)ei;
        }
    }
    size_t i = 0;
    while (i < text.size()) {
        size_t j = i + 1;
        while (j < text.size() && style[j] == style[i] &&
               urlIdx[j] == urlIdx[i] && spoiler[j] == spoiler[i])
            j++;
        // Never split inside a UTF-8 sequence (entities are UTF-16
        // aligned, so this only guards malformed offsets).
        while (j < text.size() && ((unsigned char)text[j] & 0xC0) == 0x80) j++;
        Span sp;
        sp.text = text.substr(i, j - i);
        sp.style = style[i];
        if (urlIdx[i] >= 0) sp.url = urls[urlIdx[i]];
        sp.spoilerId = spoiler[i];
        out.push_back(std::move(sp));
        i = j;
    }
    return out;
}

namespace {

struct Piece {
    std::string text;
    uint32_t style;
    const std::string *url;
    int spoilerId;
    bool newline;  // hard break (the '\n' itself is not drawn)
};

bool sameRun(const Run &r, const Piece &p) {
    return r.style == p.style && r.url == *p.url && r.spoilerId == p.spoilerId;
}

bool isSpace(const std::string &s) {
    return !s.empty() && std::all_of(s.begin(), s.end(),
                                     [](char c) { return c == ' ' || c == '\t'; });
}

// Trailing-space width excluded from the ink width.
float inkWidth(const Line &line, const Measure &measure) {
    for (size_t k = line.runs.size(); k-- > 0;) {
        const Run &r = line.runs[k];
        size_t end = r.text.find_last_not_of(" \t");
        if (end == std::string::npos) continue;
        if (end + 1 == r.text.size()) return r.x + r.w;
        return r.x + measure(r.text.substr(0, end + 1), r.style);
    }
    return 0;
}

}  // namespace

std::vector<Line> layout(const std::vector<Span> &spans, float maxWidth,
                         const Measure &measure) {
    std::vector<Line> lines;
    if (spans.empty()) return lines;
    static const std::string kNoUrl;
    // 1. Tokenise into words (with their trailing spaces), spaces and
    //    hard breaks. Pre spans become one piece per source line.
    std::vector<Piece> pieces;
    for (const Span &sp : spans) {
        const std::string *url = sp.url.empty() ? &kNoUrl : &sp.url;
        const std::string &t = sp.text;
        size_t i = 0;
        while (i < t.size()) {
            if (t[i] == '\n') {
                pieces.push_back({"", sp.style, url, sp.spoilerId, true});
                i++;
                continue;
            }
            size_t j = i;
            if (sp.style & kPre) {
                while (j < t.size() && t[j] != '\n') j++;
            } else {
                while (j < t.size() && t[j] != ' ' && t[j] != '\n') j++;
                while (j < t.size() && t[j] == ' ') j++;
            }
            pieces.push_back({t.substr(i, j - i), sp.style, url,
                              sp.spoilerId, false});
            i = j;
        }
    }
    // 2. Greedy fill.
    Line cur;
    float x = 0;
    auto flush = [&]() {
        cur.width = inkWidth(cur, measure);
        lines.push_back(std::move(cur));
        cur = Line{};
        x = 0;
    };
    auto append = [&](const Piece &p, const std::string &txt, float w) {
        if (!cur.runs.empty() && sameRun(cur.runs.back(), p)) {
            cur.runs.back().text += txt;
            cur.runs.back().w += w;
        } else {
            Run r;
            r.text = txt;
            r.style = p.style;
            r.url = *p.url;
            r.spoilerId = p.spoilerId;
            r.x = x;
            r.w = w;
            cur.runs.push_back(std::move(r));
        }
        x += w;
    };
    // Break a piece by characters into chunks that fit maxWidth.
    auto appendByChars = [&](const Piece &p) {
        size_t i = 0;
        const std::string &t = p.text;
        while (i < t.size()) {
            size_t j = i, lastFit = i;
            float lastW = 0;
            while (j < t.size()) {
                size_t n = seqLen((unsigned char)t[j]);
                float w = measure(t.substr(i, j + n - i), p.style);
                if (x + w > maxWidth && j > i) break;
                j += n;
                lastFit = j;
                lastW = w;
                if (x + w > maxWidth) break;  // single char wider than line
            }
            if (lastFit == i) {  // nothing fits on a non-empty line
                flush();
                continue;
            }
            append(p, t.substr(i, lastFit - i), lastW);
            i = lastFit;
            if (i < t.size()) flush();
        }
    };
    bool prevPre = false;
    for (size_t k = 0; k < pieces.size(); k++) {
        const Piece &p = pieces[k];
        bool pre = (p.style & kPre) != 0;
        // A pre block starts and ends on its own lines. The break that
        // ends the line the block interrupted is the block edge itself,
        // so a '\n' right at the edge does not add an empty line.
        bool edge = pre != prevPre && !cur.runs.empty();
        if (edge) flush();
        prevPre = pre;
        if (p.newline) {
            if (edge) continue;
            cur.pre = pre;
            flush();
            continue;
        }
        cur.pre = pre;
        float w = measure(p.text, p.style);
        if (pre) {
            if (x + w <= maxWidth) append(p, p.text, w);
            else appendByChars(p);
            continue;
        }
        if (x + w <= maxWidth || (x == 0 && isSpace(p.text))) {
            append(p, p.text, w);
            continue;
        }
        // Does the word fit without its trailing spaces?
        size_t end = p.text.find_last_not_of(' ');
        std::string word = end == std::string::npos ? std::string()
                                                    : p.text.substr(0, end + 1);
        float ww = word.empty() ? 0 : measure(word, p.style);
        if (!word.empty() && x + ww <= maxWidth) {
            append(p, p.text, w);  // spaces may overhang; ink width ignores them
            continue;
        }
        if (x > 0) flush();
        if (ww <= maxWidth) append(p, p.text, w);
        else appendByChars(p);
    }
    if (!cur.runs.empty()) flush();
    return lines;
}

std::vector<Line> layoutText(const std::string &text,
                             const std::vector<data::TextEntity> &entities,
                             float maxWidth, const Measure &measure) {
    return layout(buildSpans(text, entities), maxWidth, measure);
}

bool isOpenableUrl(const std::string &url) {
    auto starts = [&](const char *p) {
        size_t n = std::char_traits<char>::length(p);
        if (url.size() < n) return false;
        for (size_t i = 0; i < n; i++)
            if (std::tolower((unsigned char)url[i]) != p[i]) return false;
        return true;
    };
    return starts("http://") || starts("https://") || starts("mailto:") ||
           starts("tg://");
}

}  // namespace telim::richtext
