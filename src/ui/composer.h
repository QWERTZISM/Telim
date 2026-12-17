// Telim — composer logic (batch 3): text formatting, the composer state
// machine (who may write here and what the composer shows), the voice
// recording gesture, waveform packing and clipboard file paste.
//
// Pure logic only (no CUI, no TDLib calls) so every rule here is unit
// tested in tests/test_composer.cpp. Drawing lives in ui/history.cpp,
// capture/encoding in media/voice_recorder.*.
//
// Behaviour reference: tdesktop history/view/controls (compose controls,
// voice record bar) and chat_helpers/message_field (formatting tags) —
// re-implemented from the Telegram API contract, nothing copied.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "json.h"

namespace telim::composer {

// ------------------------------------------------------------ formatting
// The composer is a plain-text field, so formatting is kept in the
// draft as lightweight markup and converted to TDLib entities on send:
//   **bold**  __italic__  ++underline++  ~~strike~~  ||spoiler||
//   `code`  ```pre``` (```lang\n...``` names the language)
//   [text](https://url)
// A backslash escapes the next marker character. A marker without its
// closing partner stays literal text. Shortcuts wrap the selection in
// the same markup (applyFormat), so what you see is what is sent.
enum class Format { Bold, Italic, Underline, Strike, Mono, Spoiler, Link };

struct Entity {
    int offset = 0;  // UTF-16 code units (TDLib's unit)
    int length = 0;
    std::string type;  // td_api textEntityType* name
    std::string url;   // textEntityTypeTextUrl
    std::string language;  // textEntityTypePreCode
};

struct FormattedText {
    std::string text;  // markup removed
    std::vector<Entity> entities;  // sorted by offset, then longer first
};

// UTF-16 length of a UTF-8 string (astral code points count 2).
int utf16Length(const std::string &s);
// Parse composer markup into text + entities.
FormattedText parseMarkup(const std::string &src);
// td_api formattedText object for the parsed text.
Json formattedTextJson(const FormattedText &ft);
// True when the markup produces at least one entity (the plain path is
// kept for unformatted messages).
bool hasFormatting(const std::string &src);

// Wrap (or unwrap, when already wrapped) the byte selection [a, b) of
// `text` in the markup for `f`. An empty selection inserts an empty
// pair with the caret between. Link wraps as [sel](https://) and
// selects the URL part for typing. Mono over several lines uses ```
// fences. selStart/selEnd are the new byte selection.
struct WrapResult {
    std::string text;
    int selStart = 0, selEnd = 0;
};
WrapResult applyFormat(const std::string &text, int a, int b, Format f);

// Map a key chord to a format: Ctrl+B/I/U, Ctrl+Shift+X/M/P, Ctrl+K.
// key is an uppercase ASCII letter. Returns false for other chords.
bool formatForShortcut(char key, bool ctrl, bool shift, Format &out);

// ------------------------------------------------------- composer state
// Who may write in this chat, from the TDLib objects: chat.permissions
// (basic groups / supergroups), the supergroup member status, slow mode
// from supergroupFullInfo, and the chat kind.
enum class Member { Unknown, Member, Admin, Creator, Left, Restricted, Banned };

struct Rights {
    std::string kind;          // data::Chat::kind ("Chat", "Group", "Channel", ...)
    bool canSendBasic = true;  // chat.permissions.can_send_basic_messages
    Member member = Member::Unknown;
    bool canPostMessages = false;  // channel admin right (can_post_messages)
    bool memberCanSendBasic = true;  // chatMemberStatusRestricted permissions
    int64_t restrictedUntil = 0;     // unix seconds, 0 = forever
    int slowModeDelay = 0;           // seconds, 0 = off
    double slowModeExpiresAt = 0;    // unix seconds the next send is allowed
    bool muted = false;              // channel bar shows Mute / Unmute
};

enum class Block {
    None,          // normal composer
    SlowMode,      // composer works, sending waits for the countdown
    JoinChannel,   // not a member of the channel: "Join" bar
    ChannelBar,    // member, not allowed to post: Mute / Unmute bar
    JoinGroup,     // left the group: "Join group" bar
    NoRights,      // group disallows sending for members
    Restricted,    // the user is restricted (maybe until a date)
    Banned,        // banned from the chat
};

struct Availability {
    Block block = Block::None;
    std::string text;    // the disabled bar / hint text ("" when none)
    std::string action;  // button on the bar: "Join", "Mute", "Unmute", ""
    int secondsLeft = 0; // slow mode countdown
    bool canType() const { return block == Block::None || block == Block::SlowMode; }
};

Availability availability(const Rights &r, double nowSec);
// "0:42" style countdown / duration label.
std::string clockLabel(int seconds);

// What the composer row shows right now.
enum class Mode { Empty, Text, Recording, Locked, Disabled };
enum class RecState { Idle, Recording, Locked };
Mode composerMode(const Availability &a, bool hasText, RecState rec);
// The trailing control for a mode: "mic" when the field is empty and
// voice is allowed, "send" when there is text, "slowmode" during a
// slow-mode wait with text, "" when disabled.
std::string trailingControl(Mode m, const Availability &a);

// ------------------------------------------------- voice record gesture
// Hold the mic to record, release to send. A quick click (released
// before kTapSeconds without moving) locks the recording so it keeps
// going hands-free; dragging up by kLockDistance also locks; dragging
// left by kCancelDistance cancels; Esc cancels. Releasing a hold
// shorter than kMinSeconds is discarded as too short.
constexpr float kLockDistance = 60.0f;
constexpr float kCancelDistance = 120.0f;
constexpr double kTapSeconds = 0.35;
constexpr double kMinSeconds = 0.5;

struct RecordGesture {
    RecState state = RecState::Idle;
    float startX = 0, startY = 0;
    float dx = 0, dy = 0;  // pointer offset while holding
    double startedAt = 0;
    bool moved = false;
};

struct RecordOutcome {
    bool start = false;   // begin capture
    bool send = false;    // stop capture and send
    bool cancel = false;  // stop capture and discard
    bool locked = false;  // just entered Locked
    std::string reason;   // why it was cancelled ("too short", "cancelled")
};

RecordOutcome recordPress(RecordGesture &g, float x, float y, double now);
RecordOutcome recordMove(RecordGesture &g, float x, float y);
RecordOutcome recordRelease(RecordGesture &g, double now);
RecordOutcome recordEscape(RecordGesture &g);
RecordOutcome recordSendLocked(RecordGesture &g, double now);
RecordOutcome recordCancelLocked(RecordGesture &g);
// 0..1 progress towards cancel while sliding left (for the hint).
float cancelProgress(const RecordGesture &g);

// ------------------------------------------------------------ waveform
// TDLib's voice-note waveform is up to 100 five-bit samples (0..31),
// bit-packed little-endian into bytes (base64 in the JSON interface).
// waveformFromLevels resamples per-chunk peak levels (0..1) to `count`
// samples, normalised to the loudest one.
std::vector<uint8_t> waveformFromLevels(const std::vector<float> &levels,
                                        int count = 100);
std::vector<uint8_t> packWaveform5(const std::vector<uint8_t> &samples);
std::vector<uint8_t> unpackWaveform5(const std::vector<uint8_t> &packed,
                                     size_t count);
std::string base64Encode(const std::vector<uint8_t> &bytes);

// ---------------------------------------------------------------- paste
// CUI's clipboard is text-only (cui_get_clipboard_text), so images are
// pasted as files: a clipboard holding file paths or file:// URIs (what
// file managers put on the clipboard as text) becomes an attachment.
// Every non-empty line must name an existing file; otherwise the paste
// is ordinary text and an empty vector is returned.
std::vector<std::string> pastedFilePaths(
    const std::string &clip,
    const std::function<bool(const std::string &)> &isFile);
bool looksLikeImagePath(const std::string &path);

// ------------------------------------------------------------- layout
// Composer field height: wrapped lines (measured with `measure`, which
// returns the pixel width of a UTF-8 run) times the line height, plus
// vertical padding, clamped to [minHeight, maxHeight]. Text taller than
// maxHeight scrolls inside the field.
float fieldHeight(const std::string &text, float width, float lineHeight,
                  float padY, float minHeight, float maxHeight,
                  const std::function<float(const std::string &)> &measure);
int wrappedLineCount(const std::string &text, float width,
                     const std::function<float(const std::string &)> &measure);

// Plain Enter in the composer: CUI's textarea inserts '\n' on Enter.
// When Enter and typed characters land in the same frame, the diff is
// more than one newline, which made Return sometimes insert a newline
// instead of sending (batch 2 leftover). This finds the newline inside
// the edited span (the bytes that changed between before and after),
// removes it and returns true; false when no newline was inserted.
bool stripEnterNewline(const std::string &before, const std::string &after,
                       std::string &out);

}  // namespace telim::composer
