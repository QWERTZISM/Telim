// Telim — rich text: TDLib formatting entities laid out for bubbles.
//
// Behaviour reference: tdesktop `ui/text/` (Ui::Text::String) as a
// behaviour description only — tdesktop is GPLv3, no code copied. The
// layout here is Telim's own: a message's formattedText (text plus
// textEntity list, offsets in UTF-16 code units, td_api.tl
// `textEntity` / `textEntityType*`) is cut into styled spans, then
// greedily wrapped into lines of runs. The history view turns runs into
// draw commands (font per style, underline / strike lines, code and
// pre backgrounds, spoiler covers, link hit rectangles).
//
// Style mapping (what the bubble draws):
//   Bold                  -> medium weight (CUI has Inter Regular and
//                            Medium only; Medium is the bold face)
//   Italic                -> an oblique face when one is installed on the
//                            system (setItalicFont), else upright text
//                            in the secondary ink (documented limit)
//   Underline / Strike    -> 1px line under / through the run
//   Spoiler               -> covered until clicked (per message, per
//                            spoiler entity)
//   Code                  -> monospace run on a tinted rounded box
//   Pre / PreCode         -> monospace block lines on a tinted block
//   Url / TextUrl / Email -> link ink + click opens the URL
//   Mention / MentionName / Hashtag / Cashtag / BotCommand / Phone
//                         -> link ink (no click action in this batch)
//
// Pure logic (no CUI): tested in tests/test_stories_inspector.cpp.

#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "data/model.h"
#include "json.h"

namespace telim::richtext {

enum Style : uint32_t {
    kPlain = 0,
    kBold = 1u << 0,
    kItalic = 1u << 1,
    kUnderline = 1u << 2,
    kStrike = 1u << 3,
    kSpoiler = 1u << 4,
    kCode = 1u << 5,
    kPre = 1u << 6,
    kLink = 1u << 7,   // clickable URL (url field set)
    kEntity = 1u << 8, // link-coloured, not clickable (mention, hashtag...)
    kCustomEmoji = 1u << 9, // custom emoji: url is "ce:<id>"; the alt text is the fallback
};

// Style bits for one td_api textEntityType name ("textEntityTypeBold").
// Unknown / unrendered types return kPlain.
uint32_t styleForType(const std::string &type);
// The custom emoji id of a kCustomEmoji run ("ce:<id>" -> id), else 0.
int64_t customEmojiIdOf(const std::string &url);

// Entities from a td_api `formattedText` object (its "entities" array).
std::vector<data::TextEntity> entitiesFromFormattedText(const Json &ft);

// Byte offset in UTF-8 `s` of UTF-16 offset `u16` (clamped to s.size()).
size_t byteOffsetForUtf16(const std::string &s, int u16);

// A maximal piece of text with one style.
struct Span {
    std::string text;
    uint32_t style = kPlain;
    std::string url;     // kLink: what a click opens
    int spoilerId = -1;  // index of the spoiler entity covering it
};

// Cut `text` into spans by `entities` (UTF-16 offsets, any order,
// overlapping allowed: styles combine). Out-of-range entities are
// clamped; empty input yields no spans.
std::vector<Span> buildSpans(const std::string &text,
                             const std::vector<data::TextEntity> &entities);

// One positioned run on a line.
struct Run {
    std::string text;
    uint32_t style = kPlain;
    std::string url;
    int spoilerId = -1;
    float x = 0;  // from the line's left edge
    float w = 0;
};

struct Line {
    std::vector<Run> runs;
    float width = 0;  // ink width (trailing spaces excluded)
    bool pre = false; // a line inside a pre block
};

// Width of `s` drawn with `style` (the caller maps style to a font).
using Measure = std::function<float(const std::string &s, uint32_t style)>;

// Greedy word wrap of the spans into lines no wider than maxWidth.
// '\n' breaks a line; pre spans start and end on their own lines and are
// not word-wrapped (an over-wide pre line is cut by characters). A word
// wider than maxWidth is broken by characters. Adjacent pieces with the
// same style, url and spoiler on a line merge into one run.
std::vector<Line> layout(const std::vector<Span> &spans, float maxWidth,
                         const Measure &measure);

// Convenience: text + entities -> lines.
std::vector<Line> layoutText(const std::string &text,
                             const std::vector<data::TextEntity> &entities,
                             float maxWidth, const Measure &measure);

// True when the URL is safe to hand to the system opener (http, https,
// mailto, tg). Anything else (javascript:, file:) is refused.
bool isOpenableUrl(const std::string &url);

}  // namespace telim::richtext
