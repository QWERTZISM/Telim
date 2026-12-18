// Telim — stickers, emoji and GIFs: logic half (batch 8).
//
// The composer's emoji button opens one picker popover with three tabs:
// Emoji (categories, recent, skin tones, keyword search), Stickers
// (recent, favourites, installed sets, trending, search, and a set box
// with add / remove / archive) and GIFs (saved animations plus search
// through the inline GIF bot, @gif by default). Custom emoji inside
// messages are fetched with getCustomEmojiStickers into a bounded cache;
// until a sticker is known (or when it can't be drawn) the entity's alt
// text is drawn instead.
//
// Behaviour reference: tdesktop `chat_helpers/tabbed_selector`,
// `stickers_list_widget`, `emoji_list_widget`, `gifs_list_widget`,
// `boxes/sticker_set_box` as documented behaviour only (tdesktop is
// GPLv3, no code copied). Fluid: DESIGN_SYSTEM "Composer" (emoji/sticker
// picker), radii panel 16, tabs 28–32 high with a focus indicator.
//
// This file is the logic half (parsing, lists, caches, request shapes,
// mock data; no drawing). stickers_view.cpp draws and routes. Unit-tested
// by tests/test_stickers_emoji.cpp.
//
// TDLib (td_api.tl master, checked 19 Dec 2026):
//   getInstalledStickerSets sticker_type = StickerSets
//   getStickerSet set_id = StickerSet
//   getTrendingStickerSets sticker_type offset limit = TrendingStickerSets
//   searchStickers sticker_type emojis query input_language_codes offset
//       limit = Stickers
//   searchStickerSets sticker_type query = StickerSets
//   changeStickerSet set_id is_installed is_archived = Ok
//   getRecentStickers is_attached = Stickers
//   addRecentSticker is_attached sticker:InputFile = Stickers
//   getFavoriteStickers = Stickers
//   addFavoriteSticker / removeFavoriteSticker sticker:InputFile = Ok
//   searchEmojis text input_language_codes = EmojiKeywords
//   getCustomEmojiStickers custom_emoji_ids = Stickers
//   getSavedAnimations = Animations
//   addSavedAnimation / removeSavedAnimation animation:InputFile = Ok
//   getInlineQueryResults bot_user_id chat_id user_location query offset
//   sendInlineQueryResultMessage chat_id topic_id reply_to options
//       query_id result_id hide_via_bot
//   inputMessageSticker sticker:inputSticker emoji
//   inputMessageAnimation animation:inputAnimation caption
//       show_caption_above_media has_spoiler
//   updateRecentStickers is_attached sticker_ids:vector<int32>
//   updateFavoriteStickers sticker_ids:vector<int32>
//   updateInstalledStickerSets sticker_type sticker_set_ids
//   updateTrendingStickerSets sticker_type sticker_sets
//   updateSavedAnimations animation_ids:vector<int32>

#pragma once

#include <cstdint>
#include <list>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "json.h"

namespace telim::stickers {

// ------------------------------------------------------------ stickers
enum class Format { Webp, Tgs, Webm, Unknown };
Format formatFromJson(const Json &stickerFormat);  // stickerFormat*
const char *formatName(Format f);                  // "webp" / "tgs" / "webm"

struct Sticker {
    int64_t id = 0;          // sticker.id
    int32_t fileId = 0;      // sticker.sticker.id (send / favourite by it)
    int64_t setId = 0;
    int width = 512, height = 512;
    std::string emoji;
    Format format = Format::Webp;
    int64_t customEmojiId = 0;  // stickerFullTypeCustomEmoji
    bool premium = false;       // stickerFullTypeRegular.premium_animation
    std::string localPath;      // sticker file once downloaded
    int32_t thumbFileId = 0;
    std::string thumbPath;
    bool animated() const { return format == Format::Tgs || format == Format::Webm; }
};
Sticker parseSticker(const Json &sticker);

struct Set {
    int64_t id = 0;
    std::string title;
    std::string name;
    std::string type = "stickerTypeRegular";
    bool installed = false;
    bool archived = false;
    bool official = false;
    bool owned = false;
    bool viewed = true;
    int size = 0;                  // sticker count (stickerSetInfo.size)
    std::vector<Sticker> covers;   // stickerSetInfo.covers
    std::vector<Sticker> stickers; // full set (stickerSet.stickers)
    bool full = false;             // stickers holds the whole set
    int count() const { return full ? (int)stickers.size() : size; }
};
Set parseSetInfo(const Json &stickerSetInfo);
Set parseSet(const Json &stickerSet);

// What a set's box offers (tdesktop sticker_set_box: Add / Remove, plus
// archive for installed sets; an archived set can be re-added).
enum class SetAction { Add, Remove, Archive, Unarchive };
std::vector<SetAction> setActions(const Set &s);
const char *setActionLabel(SetAction a);
// "12 stickers" / "1 sticker".
std::string countLabel(int n, bool emoji = false);

// The client-side sticker store. Sets by id, the installed order (as
// TDLib gives it), trending, recent and favourites (sticker file ids in
// TDLib's order) and every sticker seen, by file id.
struct Store {
    std::map<int64_t, Set> sets;
    std::vector<int64_t> installed;       // stickerTypeRegular
    std::vector<int64_t> installedEmoji;  // stickerTypeCustomEmoji
    std::vector<int64_t> trending;
    int trendingTotal = 0;
    bool trendingLoaded = false;
    std::vector<int32_t> recent;      // newest first
    std::vector<int32_t> favourites;  // newest first
    std::unordered_map<int32_t, Sticker> byFile;
    // Search (stickers by emoji / keyword, sets by title).
    std::string searchQuery;
    std::vector<int32_t> searchStickers;
    std::vector<int64_t> searchSets;
    bool searchLoading = false;
    // Flags a refetch is needed (an update named a sticker not seen yet).
    bool needRecent = false;
    bool needFavourites = false;
    bool needInstalled = false;
};
void remember(Store &s, const Sticker &st);
const Sticker *byFile(const Store &s, int32_t fileId);
// stickers (getRecentStickers / getFavoriteStickers / searchStickers
// answers) -> file ids, each sticker remembered.
std::vector<int32_t> applyStickers(Store &s, const Json &stickers);
// stickerSets (getInstalledStickerSets / searchStickerSets) -> set ids,
// each set merged (a full set already known keeps its stickers).
std::vector<int64_t> applySetInfos(Store &s, const Json &stickerSets);
void applyTrending(Store &s, const Json &trendingStickerSets, bool append);
// stickerSet (getStickerSet / searchStickerSet) -> the full set.
const Set &applySet(Store &s, const Json &stickerSet);
// The local half of changeStickerSet (and its update): moves the set in
// or out of the installed list.
void applyChange(Store &s, int64_t setId, bool installed, bool archived);
// Favourites (add puts it first; cap 5 for non-Premium is TDLib's).
void toggleFavourite(Store &s, int32_t fileId, bool add);
bool isFavourite(const Store &s, int32_t fileId);
// After a send: move to the front of recent (cap kRecentMax).
void noteRecent(Store &s, int32_t fileId);
constexpr int kRecentMax = 20;
// update* frames. Returns true when the frame was one of ours (they are
// never consumed: the Session reads some of them too).
bool applyUpdate(Store &s, const Json &update);
// The stickers of a list (file ids) that are known.
std::vector<const Sticker *> resolve(const Store &s, const std::vector<int32_t> &ids);
// Sets for the Stickers tab: installed regular sets, filtered by title /
// name (case-insensitive ASCII) when `query` is set.
std::vector<const Set *> installedSets(const Store &s, const std::string &query);

// ------------------------------------------------------------ emoji
struct EmojiCategory {
    const char *name;   // "Smileys & People"
    const char *icon;   // the tab glyph (an emoji)
    std::vector<std::string> emoji;
};
const std::vector<EmojiCategory> &emojiCategories();
// Skin tones: 0 none, 1..5 = U+1F3FB..U+1F3FF.
bool supportsSkinTone(const std::string &emoji);
std::string withSkinTone(const std::string &emoji, int tone);
std::string stripSkinTone(const std::string &emoji);
const char *skinToneSwatch(int tone);  // the hand emoji in that tone

struct RecentEmoji {
    std::vector<std::string> list;  // newest first, base form
    void note(const std::string &emoji);
};
constexpr int kRecentEmojiMax = 32;
// emojiKeywords -> emoji, deduplicated, in the server's order.
std::vector<std::string> parseEmojiKeywords(const Json &emojiKeywords);
// Local search (Telim's keyword table, then category names) merged with
// server results (first) — deduplicated.
std::vector<std::string> searchEmoji(const std::string &query,
                                     const std::vector<std::string> &server);

// ------------------------------------------------------------ custom emoji
// Bounded LRU of custom emoji stickers by custom emoji id. `want` queues
// ids not known and not requested; `takeBatch` hands out at most
// kCustomEmojiBatch for one getCustomEmojiStickers; ids the server didn't
// return are marked failed (drawn as text from then on).
constexpr size_t kCustomEmojiCap = 256;
constexpr size_t kCustomEmojiBatch = 200;  // TDLib's per-request limit
class CustomEmojiCache {
public:
    explicit CustomEmojiCache(size_t cap = kCustomEmojiCap) : cap_(cap) {}
    const Sticker *get(int64_t id);   // touches (LRU)
    bool failed(int64_t id) const { return failed_.count(id) != 0; }
    bool pending(int64_t id) const { return pending_.count(id) != 0; }
    void want(int64_t id);
    std::vector<int64_t> takeBatch();
    // A getCustomEmojiStickers answer for `asked`.
    void apply(const std::vector<int64_t> &asked, const Json &stickers);
    void fail(const std::vector<int64_t> &asked);
    size_t size() const { return map_.size(); }
    size_t queued() const { return queue_.size(); }
private:
    void put(const Sticker &s);
    size_t cap_;
    std::list<int64_t> lru_;  // front = newest
    std::unordered_map<int64_t, std::pair<Sticker, std::list<int64_t>::iterator>> map_;
    std::vector<int64_t> queue_;
    std::set<int64_t> pending_;
    std::set<int64_t> failed_;
};
// What a custom emoji run draws: the sticker when known, else the alt
// text (the entity's own characters), else "?".
std::string customEmojiFallback(const std::string &altText);

// ------------------------------------------------------------ frame cache
// Decoded RGBA frames of animated stickers, by (file id, frame, size),
// bounded by bytes (LRU). Shared by TGS and WEBM playback.
struct FrameKey {
    int32_t fileId = 0;
    int frame = 0;
    int size = 0;
    bool operator<(const FrameKey &o) const {
        if (fileId != o.fileId) return fileId < o.fileId;
        if (frame != o.frame) return frame < o.frame;
        return size < o.size;
    }
};
constexpr size_t kFrameCacheBytes = 24u << 20;  // 24 MiB
class FrameCache {
public:
    explicit FrameCache(size_t budget = kFrameCacheBytes) : budget_(budget) {}
    const std::vector<uint8_t> *get(const FrameKey &k);
    void put(const FrameKey &k, std::vector<uint8_t> rgba);
    void dropFile(int32_t fileId);
    size_t bytes() const { return bytes_; }
    size_t count() const { return map_.size(); }
    size_t budget() const { return budget_; }
private:
    size_t budget_;
    size_t bytes_ = 0;
    std::list<FrameKey> lru_;
    std::map<FrameKey, std::pair<std::vector<uint8_t>, std::list<FrameKey>::iterator>> map_;
};
// The frame to show `seconds` into a looping animation.
int frameAt(double seconds, double fps, int frames);

// ------------------------------------------------------------ GIFs
struct Animation {
    int32_t fileId = 0;
    int width = 0, height = 0;
    int duration = 0;
    std::string fileName;
    std::string mimeType;
    int32_t thumbFileId = 0;
    std::string localPath;
    std::string thumbPath;
};
Animation parseAnimation(const Json &animation);
std::vector<Animation> parseAnimations(const Json &animations);

struct GifResult {
    std::string id;     // inline result id
    std::string title;
    Animation animation;
};
struct GifSearch {
    std::string botUsername = "gif";   // option animation_search_bot_username
    int64_t botUserId = 0;
    bool botResolving = false;
    std::string query;                 // the query of `results`
    int64_t queryId = 0;               // inline_query_id
    std::vector<GifResult> results;
    std::string nextOffset;
    bool loading = false;
    std::string error;
};
// inlineQueryResults -> GIF rows (inlineQueryResultAnimation only).
void applyGifResults(GifSearch &g, const std::string &query, const Json &inlineQueryResults,
                     bool append);
// searchPublicChat answer (chat with type privateChat) -> bot user id.
int64_t botUserIdFromChat(const Json &chat);
bool isSavedGif(const std::vector<Animation> &saved, int32_t fileId);

// ------------------------------------------------------------ requests
Json installedSetsRequest(bool customEmoji = false);
Json setRequest(int64_t setId);
Json searchSetByNameRequest(const std::string &name);
Json trendingRequest(int offset, int limit);
Json searchStickersRequest(const std::string &query, int limit);
Json searchSetsRequest(const std::string &query);
Json changeSetRequest(int64_t setId, bool installed, bool archived);
Json recentRequest();
Json addRecentRequest(int32_t fileId);
Json favouritesRequest();
Json favouriteRequest(int32_t fileId, bool add);
Json sendStickerRequest(int64_t chatId, const Sticker &s, int64_t replyTo);
Json searchEmojisRequest(const std::string &text);
Json customEmojiRequest(const std::vector<int64_t> &ids);
Json savedAnimationsRequest();
Json savedAnimationRequest(int32_t fileId, bool add);
Json sendAnimationRequest(int64_t chatId, const Animation &a, int64_t replyTo);
Json resolveBotRequest(const std::string &username);
Json gifQueryRequest(int64_t botUserId, int64_t chatId, const std::string &query,
                     const std::string &offset);
Json sendGifResultRequest(int64_t chatId, int64_t queryId, const std::string &resultId,
                          int64_t replyTo);
Json downloadRequest(int32_t fileId, int priority);

// ------------------------------------------------------------ picker
enum class Tab { Emoji = 0, Stickers = 1, Gifs = 2 };
const char *tabLabel(Tab t);
// Sections of the Stickers tab, top to bottom (the section strip).
enum class Section { Recent, Favourites, Set, Trending };
struct StickerSection {
    Section kind = Section::Set;
    int64_t setId = 0;
    std::string title;
    std::vector<const Sticker *> stickers;
};
// Recent, Favourites (when non-empty), then installed sets in order; a
// search shows found stickers, then matching sets.
std::vector<StickerSection> stickerSections(const Store &s, const std::string &query);

// Keyboard navigation in a grid of `count` cells, `cols` per row: Left /
// Right / Up / Down move the focus, clamped. -1 starts at 0.
int moveFocus(int focus, int count, int cols, int dx, int dy);

// ------------------------------------------------------------ mock
// An offline store: two installed sets (one animated), a trending set,
// recent and favourites. File ids are mock ids (900xxx).
Store mockStore();
std::vector<Animation> mockSavedGifs();
// Offline GIF results for a query (labelled as such in the UI).
std::vector<GifResult> mockGifResults(const std::string &query);
// The custom emoji id the mock chat uses (its sticker is mock file
// 900205, animated).
constexpr int64_t kMockCustomEmojiId = 5000000000000001LL;
// The emoji a mock sticker shows (its static fallback).
std::string mockEmojiFor(const Sticker &s);
// An original Lottie animation (a pulsing, rotating rounded square) as
// Lottie JSON — used by the mock animated set and the TGS tests.
std::string mockLottieJson(uint32_t rgb);

}  // namespace telim::stickers
