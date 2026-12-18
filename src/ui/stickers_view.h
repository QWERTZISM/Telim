// Telim — stickers, emoji and GIFs: the picker popover and the sticker
// set box (batch 8).
//
// The popover is anchored to the composer's emoji button (Fluid panel,
// radius 16) and has three tabs: Emoji, Stickers, GIFs, a search field,
// and a grid. Arrow keys move a focus ring over the grid, Enter picks.
// Right-click on a sticker: add to / remove from favourites, view its
// set; on a GIF: save / remove. A set header (or a trending set) opens
// the set box with Add / Remove / Archive.
//
// Picks are queued in View::choices; main.cpp sends them for the open
// chat (sendFor) after the history frame. Live requests go through
// ApiWrap's TdClient and their answers come back through applyFrame
// (consumed); sticker / animation updates are observed, not consumed.
// Logic and request shapes live in stickers.h (unit-tested).

#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include <cui/cui.h>

#include "apiwrap/api_wrap.h"
#include "data/model.h"
#include "json.h"
#include "media/ffmpeg_util.h"
#include "media/sticker_anim.h"
#include "ui/stickers.h"

namespace telim::stickers {

struct Choice {
    enum class Kind { Emoji, Sticker, SavedGif, InlineGif };
    Kind kind = Kind::Emoji;
    std::string emoji;
    Sticker sticker;
    Animation animation;
    std::string resultId;  // InlineGif
    int64_t queryId = 0;   // InlineGif
};

// One drawable per file: a texture plus, for animated stickers, the
// decoder and the frame shown last.
struct Drawable {
    cui_texture tex = 0;
    int size = 0;
    bool failed = false;
    bool animated = false;
    int shownFrame = -1;
    int frames = 0;
    double fps = 0;
    std::unique_ptr<media::LottieAnimation> lottie;
    std::string videoPath;  // WEBM: frames live in View::frames, re-decoded on a miss
    uint64_t lastUsed = 0;
};
constexpr size_t kDrawableCap = 96;

struct View {
    // ---- popover
    Tab tab = Tab::Emoji;
    char search[128] = "";
    std::string lastSearch;
    double searchChangedAt = 0;
    std::string searchSent;  // the query last sent to the server
    bool openRequest = false;  // open the popover this frame (debug / keyboard)
    bool open = false;         // the popover was open last frame
    int focus = -1;            // keyboard focus cell in the current grid
    int gridCount = 0;         // cells in the current grid (last frame)
    int gridCols = 1;
    // ---- emoji
    int emojiCategory = 0;
    int skinTone = 0;
    RecentEmoji recentEmoji;
    std::vector<std::string> serverEmoji;
    std::string serverEmojiQuery;
    // ---- stickers
    Store store;
    bool storeRequested = false;
    bool trendingRequested = false;
    std::set<int64_t> setRequested;  // getStickerSet in flight / done
    // ---- set box
    bool boxOpen = false;
    int64_t boxSet = 0;
    std::string boxName;       // opened by name (t.me/addstickers/<name>)
    bool boxBusy = false;
    std::string boxError;
    // ---- GIFs
    std::vector<Animation> savedGifs;
    bool savedRequested = false;
    GifSearch gif;
    // ---- custom emoji in messages
    CustomEmojiCache customEmoji;
    // ---- files and frames
    std::map<int32_t, Drawable> drawables;
    std::map<int32_t, std::string> paths;  // file id -> local path (updateFile)
    std::set<int32_t> downloads;           // downloadFile sent
    FrameCache frames;
    uint64_t tick = 0;
    double clock = 0;           // seconds since start (drawPopover keeps it)
    bool anyAnimated = false;   // an animated sticker was drawn this frame
    std::map<std::string, cui_rect> cellRects;  // hover: last frame's cell rects
    // ---- requests in flight
    struct Op {
        int kind = 0;
        int64_t id = 0;
        int32_t fileId = 0;
        bool flag = false;
        std::string text;
        std::vector<int64_t> ids;
    };
    std::map<int64_t, Op> ops;
    // ---- out
    std::vector<Choice> choices;  // picks this frame (main.cpp sends them)
    std::string toast;
    bool mockSeeded = false;
    bool dark = false;
    std::string debugLabel;  // shown in the popover footer in mock mode
};

// Live: request installed sets, recent, favourites, trending, saved GIFs
// once (and anything an update said is missing). Mock: seed the store.
void ensureLoaded(View &v, data::Session &session, ApiWrap &api, bool mock);
// Route a TDLib frame: answers to our requests are consumed (true);
// sticker / animation / file updates are read and not consumed (false).
bool applyFrame(View &v, const Json &frame);
// The popover. Call right after the composer's emoji button (it anchors
// to the last widget); `toggled` = the button was clicked this frame.
void drawPopover(cui_ctx *ui, View &v, data::Session &session, ApiWrap &api,
                 int64_t chatId, bool mock, bool toggled);
// The sticker set box (modal). Call once per frame from the overlays.
void drawSetBox(cui_ctx *ui, View &v, data::Session &session, ApiWrap &api, bool mock);
void openSetBox(View &v, int64_t setId, ApiWrap &api, bool mock);
// Send / act on a pick for `chatId` (live: through ApiWrap with a local
// echo; mock: a local message). Clears v.choices.
void sendChoices(cui_ctx *ui, View &v, data::Session &session, ApiWrap &api, int64_t chatId,
                 int64_t replyTo, bool mock);
// Queue the custom emoji of these messages and send one batched
// getCustomEmojiStickers (live) for ids not known yet.
void requestCustomEmoji(View &v, const std::vector<int64_t> &ids, ApiWrap &api, bool mock);
// A custom emoji's texture: the cached sticker (downloaded on demand,
// animated), or 0 while it isn't known / ready (the caller draws the alt
// text instead; unknown ids are queued for requestCustomEmoji).
cui_texture customEmojiTexture(cui_ctx *ui, View &v, ApiWrap &api, int64_t customEmojiId,
                               bool mock);
// Per-frame clock + bookkeeping; call once per frame before drawing.
void beginFrame(View &v);

// Mock debug: TELIM_DEBUG_PICKER=emoji|stickers|gifs|set|search.
void applyDebug(View &v, const std::string &what, ApiWrap &api);

// The texture for a sticker at `size` px (decoding / animating as
// needed); 0 while it isn't available.
cui_texture stickerTexture(cui_ctx *ui, View &v, const Sticker &s, int size, bool mock,
                           bool animate);

// Send-path helper shared by tests: the full request each pick becomes
// (live), or a null Json for emoji (inserted into the draft instead).
Json requestFor(const Choice &c, int64_t chatId, int64_t replyTo);

}  // namespace telim::stickers
