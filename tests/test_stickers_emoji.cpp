// Telim — batch 8 tests: stickers, emoji and GIFs. Sticker / set
// parsing (formats, custom emoji, local paths), the sticker store
// (installed / trending / recent / favourites, merges that keep full
// sets, install / remove / archive), sticker updates, the set box
// actions, emoji categories, skin tones, recent emoji and keyword
// search, the custom emoji cache (batching, LRU, failures) and the
// frame cache (byte budget, LRU), GIF parsing and inline results, every
// TDLib request shape, the picker sections and keyboard focus, the mock
// data, TGS through rlottie (when linked) and WEBM through FFmpeg, and
// the view routing (answers consumed, updates observed, sends).
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <set>
#include <string>
#include <vector>

#include "apiwrap/api_wrap.h"
#include "data/model.h"
#include "json.h"
#include "media/sticker_anim.h"
#include "media_gen.h"
#include "tdlib_client.h"
#include "ui/rich_text.h"
#include "ui/stickers.h"
#include "ui/stickers_view.h"

static int failures = 0;
static int checks = 0;
#define CHECK(cond) do { \
    checks++; \
    if (!(cond)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } \
} while (0)

namespace {

using telim::Json;
namespace st = telim::stickers;

Json parse(const std::string &s) {
    Json j;
    bool ok = telim::JsonParser(s).parse(j);
    if (!ok) std::printf("bad json: %s\n", s.c_str());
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
// Through the wire and back (what TDLib would receive).
Json wire(const Json &j) { return parse(j.dump()); }

std::string stickerJson(int64_t id, int64_t setId, const char *emoji, const char *format,
                        int64_t customEmojiId = 0, const char *path = "") {
    std::string full = customEmojiId
                           ? "{\"@type\":\"stickerFullTypeCustomEmoji\",\"custom_emoji_id\":\"" +
                                 std::to_string(customEmojiId) + "\",\"needs_repainting\":false}"
                           : std::string("{\"@type\":\"stickerFullTypeRegular\",\"premium_animation\":null}");
    std::string local = std::string("{\"path\":\"") + path +
                        "\",\"is_downloading_completed\":" + (path[0] ? "true" : "false") + "}";
    return "{\"@type\":\"sticker\",\"id\":\"" + std::to_string(id) + "\",\"set_id\":\"" +
           std::to_string(setId) + "\",\"width\":512,\"height\":512,\"emoji\":\"" + emoji +
           "\",\"format\":{\"@type\":\"" + format + "\"},\"full_type\":" + full +
           ",\"thumbnail\":{\"@type\":\"thumbnail\",\"width\":128,\"height\":128,\"file\":{\"@type\":"
           "\"file\",\"id\":" + std::to_string(id + 50000) +
           ",\"local\":{\"path\":\"\",\"is_downloading_completed\":false}}},"
           "\"sticker\":{\"@type\":\"file\",\"id\":" + std::to_string(id) + ",\"local\":" + local + "}}";
}
std::string setInfoJson(int64_t id, const char *title, bool installed, bool archived, int size,
                        const std::string &covers = "") {
    return "{\"@type\":\"stickerSetInfo\",\"id\":\"" + std::to_string(id) + "\",\"title\":\"" + title +
           "\",\"name\":\"n" + std::to_string(id) + "\",\"is_installed\":" + (installed ? "true" : "false") +
           ",\"is_archived\":" + (archived ? "true" : "false") +
           ",\"is_official\":false,\"is_owned\":false,\"is_viewed\":true,"
           "\"sticker_type\":{\"@type\":\"stickerTypeRegular\"},\"size\":" + std::to_string(size) +
           ",\"covers\":[" + covers + "]}";
}
std::string fullSetJson(int64_t id, const char *title, int n) {
    std::string stickers;
    for (int i = 0; i < n; i++) {
        if (i) stickers += ",";
        stickers += stickerJson(id * 100 + i, id, "\xF0\x9F\x98\x80", "stickerFormatWebp");
    }
    return "{\"@type\":\"stickerSet\",\"id\":\"" + std::to_string(id) + "\",\"title\":\"" + title +
           "\",\"name\":\"n" + std::to_string(id) +
           "\",\"is_installed\":true,\"is_archived\":false,\"is_official\":true,\"is_owned\":false,"
           "\"sticker_type\":{\"@type\":\"stickerTypeRegular\"},\"stickers\":[" + stickers +
           "],\"emojis\":[]}";
}

// ---------------------------------------------------------------- parsing
void testParse() {
    st::Sticker s = st::parseSticker(parse(stickerJson(41, 7, "\xF0\x9F\x94\xA5", "stickerFormatTgs", 0, "/tmp/a.tgs")));
    CHECK(s.id == 41 && s.fileId == 41 && s.setId == 7);
    CHECK(s.format == st::Format::Tgs && s.animated());
    CHECK(s.emoji == "\xF0\x9F\x94\xA5");
    CHECK(s.localPath == "/tmp/a.tgs");
    CHECK(s.thumbFileId == 50041 && s.thumbPath.empty());
    CHECK(s.customEmojiId == 0 && !s.premium);
    st::Sticker ce = st::parseSticker(parse(stickerJson(42, 8, "x", "stickerFormatWebm", 987654321012345LL)));
    CHECK(ce.customEmojiId == 987654321012345LL);
    CHECK(ce.format == st::Format::Webm && ce.localPath.empty());
    CHECK(st::parseSticker(parse(stickerJson(43, 8, "x", "stickerFormatWebp"))).format == st::Format::Webp);
    CHECK(st::formatFromJson(parse("{\"@type\":\"stickerFormatNew\"}")) == st::Format::Unknown);
    CHECK(std::string(st::formatName(st::Format::Tgs)) == "tgs");
    CHECK(std::string(st::formatName(st::Format::Webm)) == "webm");

    st::Set info = st::parseSetInfo(parse(setInfoJson(77, "Cats", true, false, 24,
                                                       stickerJson(1, 77, "a", "stickerFormatWebp"))));
    CHECK(info.id == 77 && info.title == "Cats" && info.name == "n77");
    CHECK(info.installed && !info.archived && !info.full);
    CHECK(info.size == 24 && info.count() == 24 && info.covers.size() == 1);
    st::Set full = st::parseSet(parse(fullSetJson(78, "Dogs", 3)));
    CHECK(full.full && full.count() == 3 && full.official);
    CHECK(full.stickers[2].fileId == 7802);
}

// ---------------------------------------------------------------- store
void testStore() {
    st::Store s;
    std::vector<int64_t> ids = st::applySetInfos(
        s, parse("{\"@type\":\"stickerSets\",\"total_count\":2,\"sets\":[" + setInfoJson(1, "A", true, false, 5) +
                 "," + setInfoJson(2, "Bee", true, false, 6) + "]}"));
    CHECK(ids.size() == 2 && ids[0] == 1 && ids[1] == 2);
    s.installed = ids;
    // A full set survives a later info merge (flags refresh, stickers stay).
    Json fullJson = parse(fullSetJson(1, "A", 4));
    const st::Set &full = st::applySet(s, fullJson);
    CHECK(full.full && full.stickers.size() == 4);
    st::applySetInfos(s, parse("{\"@type\":\"stickerSets\",\"sets\":[" + setInfoJson(1, "A renamed", true, true, 5) + "]}"));
    CHECK(s.sets[1].full && s.sets[1].stickers.size() == 4);
    CHECK(s.sets[1].title == "A renamed" && s.sets[1].archived);
    CHECK(st::byFile(s, 102) != nullptr && st::byFile(s, 999) == nullptr);

    // Trending: replace / append, total.
    st::applyTrending(s, parse("{\"@type\":\"trendingStickerSets\",\"total_count\":9,\"sets\":[" +
                               setInfoJson(5, "T5", false, false, 3) + "]}"), false);
    st::applyTrending(s, parse("{\"@type\":\"trendingStickerSets\",\"total_count\":9,\"sets\":[" +
                               setInfoJson(6, "T6", false, false, 3) + "," + setInfoJson(5, "T5", false, false, 3) + "]}"), true);
    CHECK(s.trending.size() == 2 && s.trending[0] == 5 && s.trending[1] == 6);
    CHECK(s.trendingTotal == 9 && s.trendingLoaded);
    st::applyTrending(s, parse("{\"@type\":\"trendingStickerSets\",\"total_count\":1,\"sets\":[" +
                               setInfoJson(6, "T6", false, false, 3) + "]}"), false);
    CHECK(s.trending.size() == 1 && s.trending[0] == 6);

    // Install / remove / archive.
    st::applyChange(s, 6, true, false);
    CHECK(s.installed.front() == 6 && s.sets[6].installed);
    st::applyChange(s, 6, true, true);
    CHECK(std::find(s.installed.begin(), s.installed.end(), 6) == s.installed.end());
    CHECK(s.sets[6].archived);
    st::applyChange(s, 2, false, false);
    CHECK(std::find(s.installed.begin(), s.installed.end(), 2) == s.installed.end());
    CHECK(!s.sets[2].installed);

    // Recent / favourites.
    std::vector<int32_t> r = st::applyStickers(
        s, parse("{\"@type\":\"stickers\",\"stickers\":[" + stickerJson(501, 1, "a", "stickerFormatWebp") + "," +
                 stickerJson(502, 1, "b", "stickerFormatTgs") + "]}"));
    CHECK(r.size() == 2 && r[0] == 501 && st::byFile(s, 502)->format == st::Format::Tgs);
    s.recent = r;
    st::noteRecent(s, 502);
    CHECK(s.recent[0] == 502 && s.recent.size() == 2);
    for (int i = 0; i < 30; i++) st::noteRecent(s, 600 + i);
    CHECK((int)s.recent.size() == st::kRecentMax && s.recent[0] == 629);
    st::toggleFavourite(s, 501, true);
    st::toggleFavourite(s, 502, true);
    CHECK(s.favourites[0] == 502 && st::isFavourite(s, 501));
    st::toggleFavourite(s, 501, false);
    CHECK(!st::isFavourite(s, 501) && s.favourites.size() == 1);
    st::toggleFavourite(s, 502, true);  // no duplicate
    CHECK(s.favourites.size() == 1);
    CHECK(st::resolve(s, {501, 999, 502}).size() == 2);

    // Remembering a sticker keeps an already-known local path.
    st::Sticker known = *st::byFile(s, 501);
    known.localPath = "/cache/501.webp";
    st::remember(s, known);
    st::Sticker fresh = known;
    fresh.localPath.clear();
    st::remember(s, fresh);
    CHECK(st::byFile(s, 501)->localPath == "/cache/501.webp");

    // Installed list filter.
    st::Store f = st::mockStore();
    CHECK(st::installedSets(f, "").size() == 2);
    CHECK(st::installedSets(f, "pocket").size() == 1);
    CHECK(st::installedSets(f, "BOUNCY").size() == 1);
    CHECK(st::installedSets(f, "zzz").empty());
}

void testUpdates() {
    st::Store s = st::mockStore();
    CHECK(st::applyUpdate(s, parse("{\"@type\":\"updateRecentStickers\",\"is_attached\":false,\"sticker_ids\":[900101,900102]}")));
    CHECK(s.recent.size() == 2 && s.recent[0] == 900101 && !s.needRecent);
    CHECK(st::applyUpdate(s, parse("{\"@type\":\"updateRecentStickers\",\"is_attached\":false,\"sticker_ids\":[12345]}")));
    CHECK(s.needRecent);
    // Attached (mask) recents are ignored.
    std::vector<int32_t> before = s.recent;
    CHECK(st::applyUpdate(s, parse("{\"@type\":\"updateRecentStickers\",\"is_attached\":true,\"sticker_ids\":[1]}")));
    CHECK(s.recent == before);
    CHECK(st::applyUpdate(s, parse("{\"@type\":\"updateFavoriteStickers\",\"sticker_ids\":[900300]}")));
    CHECK(s.favourites.size() == 1 && s.favourites[0] == 900300 && !s.needFavourites);
    CHECK(st::applyUpdate(s, parse("{\"@type\":\"updateFavoriteStickers\",\"sticker_ids\":[777]}")));
    CHECK(s.needFavourites);
    CHECK(st::applyUpdate(s, parse("{\"@type\":\"updateInstalledStickerSets\",\"sticker_type\":{\"@type\":\"stickerTypeRegular\"},\"sticker_set_ids\":[\"7002\",\"7003\"]}")));
    CHECK(s.installed.size() == 2 && s.installed[0] == 7002 && s.installed[1] == 7003);
    CHECK(s.sets[7003].installed && !s.sets[7001].installed && !s.needInstalled);
    CHECK(st::applyUpdate(s, parse("{\"@type\":\"updateInstalledStickerSets\",\"sticker_type\":{\"@type\":\"stickerTypeRegular\"},\"sticker_set_ids\":[\"123\"]}")));
    CHECK(s.needInstalled);
    CHECK(st::applyUpdate(s, parse("{\"@type\":\"updateInstalledStickerSets\",\"sticker_type\":{\"@type\":\"stickerTypeCustomEmoji\"},\"sticker_set_ids\":[\"55\"]}")));
    CHECK(s.installedEmoji.size() == 1 && s.installed.size() == 1);
    CHECK(st::applyUpdate(s, parse("{\"@type\":\"updateInstalledStickerSets\",\"sticker_type\":{\"@type\":\"stickerTypeMask\"},\"sticker_set_ids\":[]}")));
    CHECK(s.installed.size() == 1);  // masks don't touch the regular list
    CHECK(st::applyUpdate(s, parse("{\"@type\":\"updateTrendingStickerSets\",\"sticker_type\":{\"@type\":\"stickerTypeRegular\"},\"sticker_sets\":{\"@type\":\"trendingStickerSets\",\"total_count\":1,\"sets\":[" +
                                   setInfoJson(88, "New", false, false, 2) + "]}}")));
    CHECK(s.trending.size() == 1 && s.trending[0] == 88);
    CHECK(!st::applyUpdate(s, parse("{\"@type\":\"updateNewMessage\"}")));
}

void testSetActions() {
    st::Set s;
    s.installed = false;
    auto a = st::setActions(s);
    CHECK(a.size() == 1 && a[0] == st::SetAction::Add);
    s.installed = true;
    a = st::setActions(s);
    CHECK(a.size() == 2 && a[0] == st::SetAction::Remove && a[1] == st::SetAction::Archive);
    s.archived = true;
    a = st::setActions(s);
    CHECK(a.size() == 2 && a[0] == st::SetAction::Unarchive);
    s.archived = false;
    s.owned = true;
    a = st::setActions(s);
    CHECK(a.size() == 1 && a[0] == st::SetAction::Archive);
    CHECK(std::string(st::setActionLabel(st::SetAction::Add)) == "Add stickers");
    CHECK(std::string(st::setActionLabel(st::SetAction::Remove)) == "Remove");
    CHECK(st::countLabel(1) == "1 sticker");
    CHECK(st::countLabel(12) == "12 stickers");
    CHECK(st::countLabel(5, true) == "5 emoji");
}

// ---------------------------------------------------------------- emoji
bool validUtf8(const std::string &s) {
    for (size_t i = 0; i < s.size();) {
        unsigned char c = (unsigned char)s[i];
        int n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
        if (!n || i + n > s.size()) return false;
        for (int k = 1; k < n; k++)
            if (((unsigned char)s[i + k] & 0xC0) != 0x80) return false;
        i += n;
    }
    return true;
}

void testEmoji() {
    const auto &cats = st::emojiCategories();
    CHECK(cats.size() == 8);
    std::set<std::string> all;
    bool utf8 = true, nonEmpty = true;
    for (const auto &c : cats) {
        if (c.emoji.size() < 20) nonEmpty = false;
        for (const auto &e : c.emoji) {
            if (!validUtf8(e) || e.empty()) utf8 = false;
            all.insert(e);
        }
        if (!validUtf8(c.icon)) utf8 = false;
    }
    CHECK(utf8 && nonEmpty);
    CHECK(all.size() > 350);

    const std::string thumbs = "\xF0\x9F\x91\x8D";          // U+1F44D
    const std::string thumbsMed = "\xF0\x9F\x91\x8D\xF0\x9F\x8F\xBD";  // + U+1F3FD
    CHECK(st::supportsSkinTone(thumbs));
    CHECK(!st::supportsSkinTone("\xF0\x9F\x8D\x95"));  // pizza
    CHECK(st::withSkinTone(thumbs, 3) == thumbsMed);
    CHECK(st::withSkinTone(thumbsMed, 0) == thumbs);
    CHECK(st::stripSkinTone(thumbsMed) == thumbs);
    CHECK(st::withSkinTone(thumbsMed, 5) == thumbs + "\xF0\x9F\x8F\xBF");
    CHECK(st::withSkinTone("\xF0\x9F\x8D\x95", 2) == "\xF0\x9F\x8D\x95");
    // VS16 is replaced by the modifier: U+270C U+FE0F -> U+270C U+1F3FB.
    CHECK(st::withSkinTone("\xE2\x9C\x8C\xEF\xB8\x8F", 1) == "\xE2\x9C\x8C\xF0\x9F\x8F\xBB");
    CHECK(validUtf8(st::skinToneSwatch(4)) && std::string(st::skinToneSwatch(9)) == st::skinToneSwatch(0));

    st::RecentEmoji r;
    r.note(thumbs);
    r.note("\xF0\x9F\x98\x82");
    r.note(thumbsMed);  // same base: moves to the front, stored without the tone
    CHECK(r.list.size() == 2 && r.list[0] == thumbs);
    for (int i = 0; i < 50; i++) r.note(std::string(1, (char)('a' + i % 26)) + std::to_string(i));
    CHECK((int)r.list.size() == st::kRecentEmojiMax);

    std::vector<std::string> kw = st::parseEmojiKeywords(parse(
        "{\"@type\":\"emojiKeywords\",\"emoji_keywords\":[{\"emoji\":\"A\",\"keyword\":\"x\"},"
        "{\"emoji\":\"B\",\"keyword\":\"y\"},{\"emoji\":\"A\",\"keyword\":\"z\"}]}"));
    CHECK(kw.size() == 2 && kw[0] == "A" && kw[1] == "B");
    std::vector<std::string> found = st::searchEmoji("food", {"S"});
    CHECK(!found.empty() && found[0] == "S");
    CHECK(found.size() > 20);  // the whole "Food & Drink" category matches
    std::vector<std::string> grin = st::searchEmoji("grin", {});
    CHECK(!grin.empty());
    CHECK(st::searchEmoji("", {}).empty());
    CHECK(st::searchEmoji("", {"S"}).size() == 1);
}

// ---------------------------------------------------------------- caches
void testCustomEmojiCache() {
    st::CustomEmojiCache c(3);
    for (int64_t id = 1; id <= 5; id++) c.want(id);
    c.want(2);  // no duplicates
    c.want(0);  // ignored
    CHECK(c.queued() == 5);
    std::vector<int64_t> b = c.takeBatch();
    CHECK(b.size() == 5 && c.queued() == 0 && c.pending(3));
    c.want(3);  // pending: not queued again
    CHECK(c.queued() == 0);
    std::string stickers = "{\"@type\":\"stickers\",\"stickers\":[" +
                           stickerJson(11, 9, "a", "stickerFormatTgs", 1) + "," +
                           stickerJson(12, 9, "b", "stickerFormatWebp", 2) + "," +
                           stickerJson(13, 9, "c", "stickerFormatWebp", 3) + "," +
                           stickerJson(14, 9, "d", "stickerFormatWebp", 4) + "]}";
    c.apply(b, parse(stickers));
    CHECK(c.size() == 3);           // capped (LRU)
    CHECK(c.get(1) == nullptr);     // oldest evicted
    CHECK(c.get(4) && c.get(4)->fileId == 14);
    CHECK(c.failed(5) && !c.pending(5));  // not returned: drawn as text
    c.want(5);
    CHECK(c.queued() == 0);
    // get() touches: 2 survives the next insert, 3 doesn't.
    CHECK(c.get(2));
    c.want(6);
    c.apply(c.takeBatch(), parse("{\"@type\":\"stickers\",\"stickers\":[" + stickerJson(16, 9, "e", "stickerFormatWebp", 6) + "]}"));
    CHECK(c.get(2) && !c.get(3) && c.get(6));
    // Errors mark the batch failed.
    c.want(7);
    std::vector<int64_t> b2 = c.takeBatch();
    c.fail(b2);
    CHECK(c.failed(7) && !c.pending(7));
    // Batches are capped at TDLib's 200.
    st::CustomEmojiCache big;
    for (int64_t id = 1; id <= 450; id++) big.want(id);
    CHECK(big.takeBatch().size() == st::kCustomEmojiBatch);
    CHECK(big.queued() == 250);
    CHECK(st::customEmojiFallback("") == "?");
    CHECK(st::customEmojiFallback("\xF0\x9F\x98\x80") == "\xF0\x9F\x98\x80");
}

void testFrameCache() {
    st::FrameCache f(1000);
    f.put({1, 0, 10}, std::vector<uint8_t>(400, 1));
    f.put({1, 1, 10}, std::vector<uint8_t>(400, 2));
    CHECK(f.count() == 2 && f.bytes() == 800);
    CHECK(f.get({1, 0, 10}) && (*f.get({1, 0, 10}))[0] == 1);  // touches frame 0
    f.put({2, 0, 10}, std::vector<uint8_t>(400, 3));
    CHECK(f.bytes() <= 1000 && f.count() == 2);
    CHECK(f.get({1, 1, 10}) == nullptr);  // least recently used went
    CHECK(f.get({1, 0, 10}) && f.get({2, 0, 10}));
    f.put({2, 0, 10}, std::vector<uint8_t>(100, 4));  // replace keeps the byte count right
    CHECK(f.bytes() == 500);
    f.put({9, 0, 10}, std::vector<uint8_t>(2000, 5));  // larger than the budget: refused
    CHECK(f.get({9, 0, 10}) == nullptr && f.bytes() == 500);
    f.dropFile(2);
    CHECK(f.count() == 1 && f.bytes() == 400);
    CHECK(st::FrameCache().budget() == st::kFrameCacheBytes);
    CHECK(st::frameAt(0, 30, 60) == 0);
    CHECK(st::frameAt(1.0, 30, 60) == 30);
    CHECK(st::frameAt(2.5, 30, 60) == 15);  // loops
    CHECK(st::frameAt(1, 0, 60) == 0 && st::frameAt(1, 30, 0) == 0);
}

// ---------------------------------------------------------------- GIFs
std::string animationJson(int id, const char *name) {
    return "{\"@type\":\"animation\",\"duration\":3,\"width\":320,\"height\":240,\"file_name\":\"" +
           std::string(name) + "\",\"mime_type\":\"video/mp4\",\"has_stickers\":false,"
           "\"thumbnail\":{\"@type\":\"thumbnail\",\"file\":{\"@type\":\"file\",\"id\":" + std::to_string(id + 1) +
           ",\"local\":{\"path\":\"/c/t.jpg\",\"is_downloading_completed\":true}}},"
           "\"animation\":{\"@type\":\"file\",\"id\":" + std::to_string(id) +
           ",\"local\":{\"path\":\"\",\"is_downloading_completed\":false}}}";
}

void testGifs() {
    std::vector<st::Animation> a = st::parseAnimations(parse(
        "{\"@type\":\"animations\",\"animations\":[" + animationJson(10, "a.mp4") + "," + animationJson(20, "b.mp4") + "]}"));
    CHECK(a.size() == 2 && a[0].fileId == 10 && a[1].fileName == "b.mp4");
    CHECK(a[0].thumbFileId == 11 && a[0].thumbPath == "/c/t.jpg" && a[0].localPath.empty());
    CHECK(a[0].width == 320 && a[0].duration == 3);
    CHECK(st::isSavedGif(a, 20) && !st::isSavedGif(a, 21));

    st::GifSearch g;
    std::string results =
        "{\"@type\":\"inlineQueryResults\",\"inline_query_id\":\"555\",\"next_offset\":\"25\",\"results\":["
        "{\"@type\":\"inlineQueryResultAnimation\",\"id\":\"r1\",\"title\":\"Cat\",\"animation\":" + animationJson(30, "c.mp4") + "},"
        "{\"@type\":\"inlineQueryResultArticle\",\"id\":\"r2\",\"title\":\"no\"},"
        "{\"@type\":\"inlineQueryResultAnimation\",\"id\":\"r3\",\"title\":\"Dog\",\"animation\":" + animationJson(40, "d.mp4") + "}]}";
    st::applyGifResults(g, "cat", parse(results), false);
    CHECK(g.results.size() == 2 && g.results[0].id == "r1" && g.results[1].animation.fileId == 40);
    CHECK(g.queryId == 555 && g.nextOffset == "25" && g.query == "cat" && !g.loading);
    st::applyGifResults(g, "cat", parse(results), true);
    CHECK(g.results.size() == 4);
    st::applyGifResults(g, "dog", parse(results), true);  // new query: replaced
    CHECK(g.results.size() == 2 && g.query == "dog");
    CHECK(st::botUserIdFromChat(parse("{\"@type\":\"chat\",\"id\":140267078,\"type\":{\"@type\":\"chatTypePrivate\",\"user_id\":140267078}}")) == 140267078);
    CHECK(st::botUserIdFromChat(parse("{\"@type\":\"chat\",\"type\":{\"@type\":\"chatTypeSupergroup\",\"supergroup_id\":1}}")) == 0);
}

// ---------------------------------------------------------------- requests
void testRequests() {
    Json r = wire(st::installedSetsRequest());
    CHECK(r.tdType() == "getInstalledStickerSets" && at(r, "sticker_type").tdType() == "stickerTypeRegular");
    CHECK(at(wire(st::installedSetsRequest(true)), "sticker_type").tdType() == "stickerTypeCustomEmoji");
    r = wire(st::setRequest(123456789012LL));
    CHECK(r.tdType() == "getStickerSet" && num(r, "set_id") == 123456789012LL);
    r = wire(st::searchSetByNameRequest("pocket_cats"));
    CHECK(r.tdType() == "searchStickerSet" && str(r, "name") == "pocket_cats" && !boolean(r, "ignore_cache"));
    r = wire(st::trendingRequest(20, 20));
    CHECK(r.tdType() == "getTrendingStickerSets" && num(r, "offset") == 20 && num(r, "limit") == 20);
    CHECK(at(r, "sticker_type").tdType() == "stickerTypeRegular");
    r = wire(st::searchStickersRequest("cat", 50));
    CHECK(r.tdType() == "searchStickers" && str(r, "query") == "cat" && str(r, "emojis").empty());
    CHECK(num(r, "limit") == 50 && num(r, "offset") == 0 && at(r, "input_language_codes").arr.size() == 1);
    r = wire(st::searchStickersRequest("\xF0\x9F\x98\xBA", 50));
    CHECK(str(r, "emojis") == "\xF0\x9F\x98\xBA" && str(r, "query").empty());
    r = wire(st::searchSetsRequest("cats"));
    CHECK(r.tdType() == "searchStickerSets" && str(r, "query") == "cats");
    r = wire(st::changeSetRequest(77, true, false));
    CHECK(r.tdType() == "changeStickerSet" && num(r, "set_id") == 77 && boolean(r, "is_installed") && !boolean(r, "is_archived"));
    r = wire(st::changeSetRequest(77, true, true));
    CHECK(boolean(r, "is_archived"));
    r = wire(st::recentRequest());
    CHECK(r.tdType() == "getRecentStickers" && !boolean(r, "is_attached") && r.find("is_attached"));
    r = wire(st::addRecentRequest(55));
    CHECK(r.tdType() == "addRecentSticker" && at(r, "sticker").tdType() == "inputFileId" && num(at(r, "sticker"), "id") == 55);
    CHECK(wire(st::favouritesRequest()).tdType() == "getFavoriteStickers");
    r = wire(st::favouriteRequest(9, true));
    CHECK(r.tdType() == "addFavoriteSticker" && num(at(r, "sticker"), "id") == 9);
    CHECK(wire(st::favouriteRequest(9, false)).tdType() == "removeFavoriteSticker");

    st::Sticker s;
    s.fileId = 31;
    s.width = 512;
    s.height = 480;
    s.emoji = "\xF0\x9F\x90\xB1";
    r = wire(st::sendStickerRequest(-100, s, 42));
    CHECK(r.tdType() == "sendMessage" && num(r, "chat_id") == -100);
    const Json &content = at(r, "input_message_content");
    CHECK(content.tdType() == "inputMessageSticker" && str(content, "emoji") == s.emoji);
    CHECK(at(content, "sticker").tdType() == "inputSticker");
    CHECK(num(at(at(content, "sticker"), "sticker"), "id") == 31 && num(at(content, "sticker"), "height") == 480);
    CHECK(at(r, "reply_to").tdType() == "inputMessageReplyToMessage" && num(at(r, "reply_to"), "message_id") == 42);
    CHECK(boolean(at(r, "options"), "update_order_of_installed_sticker_sets"));
    CHECK(wire(st::sendStickerRequest(-100, s, 0)).find("reply_to")->isNull());

    r = wire(st::searchEmojisRequest("happy"));
    CHECK(r.tdType() == "searchEmojis" && str(r, "text") == "happy" && at(r, "input_language_codes").arr.size() == 1);
    r = wire(st::customEmojiRequest({5000000000001LL, 7}));
    CHECK(r.tdType() == "getCustomEmojiStickers" && at(r, "custom_emoji_ids").arr.size() == 2);
    CHECK(at(r, "custom_emoji_ids").arr[0].asInt() == 5000000000001LL);
    CHECK(wire(st::savedAnimationsRequest()).tdType() == "getSavedAnimations");
    r = wire(st::savedAnimationRequest(12, true));
    CHECK(r.tdType() == "addSavedAnimation" && num(at(r, "animation"), "id") == 12);
    CHECK(wire(st::savedAnimationRequest(12, false)).tdType() == "removeSavedAnimation");
    st::Animation a;
    a.fileId = 66;
    a.width = 320;
    a.height = 240;
    a.duration = 4;
    r = wire(st::sendAnimationRequest(5, a, 0));
    const Json &ac = at(r, "input_message_content");
    CHECK(r.tdType() == "sendMessage" && ac.tdType() == "inputMessageAnimation");
    CHECK(at(ac, "animation").tdType() == "inputAnimation" && num(at(at(ac, "animation"), "animation"), "id") == 66);
    CHECK(num(at(ac, "animation"), "duration") == 4 && at(ac, "caption").tdType() == "formattedText");
    CHECK(!boolean(ac, "has_spoiler") && ac.find("show_caption_above_media"));
    r = wire(st::resolveBotRequest("gif"));
    CHECK(r.tdType() == "searchPublicChat" && str(r, "username") == "gif");
    r = wire(st::gifQueryRequest(140267078, 5, "cats", "25"));
    CHECK(r.tdType() == "getInlineQueryResults" && num(r, "bot_user_id") == 140267078);
    CHECK(num(r, "chat_id") == 5 && str(r, "query") == "cats" && str(r, "offset") == "25");
    CHECK(r.find("user_location") && r.find("user_location")->isNull());
    r = wire(st::sendGifResultRequest(5, 555, "r1", 9));
    CHECK(r.tdType() == "sendInlineQueryResultMessage" && num(r, "query_id") == 555 && str(r, "result_id") == "r1");
    CHECK(boolean(r, "hide_via_bot") && num(at(r, "reply_to"), "message_id") == 9);
    r = wire(st::downloadRequest(77, 8));
    CHECK(r.tdType() == "downloadFile" && num(r, "file_id") == 77 && num(r, "priority") == 8 && !boolean(r, "synchronous"));
}

// ---------------------------------------------------------------- picker
void testPicker() {
    CHECK(std::string(st::tabLabel(st::Tab::Emoji)) == "Emoji");
    CHECK(std::string(st::tabLabel(st::Tab::Stickers)) == "Stickers");
    CHECK(std::string(st::tabLabel(st::Tab::Gifs)) == "GIFs");
    st::Store s = st::mockStore();
    auto secs = st::stickerSections(s, "");
    CHECK(secs.size() == 4);
    CHECK(secs[0].kind == st::Section::Recent && secs[0].stickers.size() == 4);
    CHECK(secs[1].kind == st::Section::Favourites && secs[1].stickers.size() == 2);
    CHECK(secs[2].setId == 7001 && secs[2].stickers.size() == 12 && secs[3].setId == 7002);
    s.favourites.clear();
    CHECK(st::stickerSections(s, "").size() == 3);
    // Offline search: by emoji, then sets by title.
    auto byEmoji = st::stickerSections(s, "\xF0\x9F\x98\xBA");
    CHECK(!byEmoji.empty() && byEmoji[0].stickers.size() == 1);
    auto byTitle = st::stickerSections(s, "bouncy");
    CHECK(byTitle.size() == 1 && byTitle[0].setId == 7002);
    // Server results win once they are in.
    s.searchQuery = "cat";
    s.searchStickers = {900102};
    s.searchSets = {7003};
    auto server = st::stickerSections(s, "cat");
    // Found stickers, the server's sets, then installed sets that match.
    CHECK(server.size() == 3 && server[0].stickers.size() == 1 && server[1].setId == 7003);
    CHECK(server.size() == 3 && server[2].setId == 7001);
    CHECK(st::stickerSections(s, "zzz").empty());  // stale results are not shown

    CHECK(st::moveFocus(-1, 10, 5, 1, 0) == 0);
    CHECK(st::moveFocus(0, 10, 5, 1, 0) == 1);
    CHECK(st::moveFocus(1, 10, 5, 0, 1) == 6);
    CHECK(st::moveFocus(6, 10, 5, 0, 1) == 6);   // no row below
    CHECK(st::moveFocus(0, 10, 5, -1, 0) == 0);  // clamped
    CHECK(st::moveFocus(9, 10, 5, 1, 0) == 9);
    CHECK(st::moveFocus(3, 0, 5, 1, 0) == -1);
}

void testMock() {
    st::Store s = st::mockStore();
    CHECK(s.installed.size() == 2 && s.trending.size() == 2);
    CHECK(s.sets[7002].stickers[0].format == st::Format::Tgs);
    CHECK(s.sets[7003].stickers[0].format == st::Format::Webm && !s.sets[7003].installed);
    CHECK(s.sets[7004].archived);
    CHECK(st::resolve(s, s.recent).size() == s.recent.size());
    CHECK(st::mockSavedGifs().size() == 4);
    auto g = st::mockGifResults("dance");
    CHECK(g.size() == 6 && g[0].title.find("dance") == 0 && g[0].animation.fileId != 0);
    CHECK(st::mockEmojiFor(st::Sticker{}) == "\xF0\x9F\x99\x82");
    Json lottie = parse(st::mockLottieJson(0x2163E8));
    CHECK(lottie.isObject() && num(lottie, "fr") == 30 && num(lottie, "op") == 60);
    CHECK(at(lottie, "layers").arr.size() == 1);
}

// ---------------------------------------------------------------- media
bool writeWebm(const std::string &path, int w, int h, int frames, int fps) {
    telim::test::OutFile out;
    if (!out.open(path, "webm")) return false;
    int s = out.addStreamByName("libvpx-vp9");
    if (s < 0) return false;
    AVCodecContext *enc = out.stream(s).enc;
    enc->width = w;
    enc->height = h;
    enc->pix_fmt = AV_PIX_FMT_YUV420P;
    enc->time_base = AVRational{1, fps};
    enc->bit_rate = 200000;
    if (!out.begin()) return false;
    for (int i = 0; i < frames; i++) {
        telim::media::Image pat = telim::test::makeTestPattern(w, h, i * 7);
        AVFrame *frame = telim::test::allocFrame(AV_PIX_FMT_YUV420P, w, h);
        if (!frame) return false;
        if (!telim::test::convertRgba(pat, frame, AV_PIX_FMT_YUV420P)) {
            av_frame_free(&frame);
            return false;
        }
        frame->pts = i;
        bool ok = out.sendFrame(s, frame);
        av_frame_free(&frame);
        if (!ok) return false;
    }
    return out.finish();
}

int opaquePixels(const telim::media::Image &img) {
    int n = 0;
    for (size_t i = 3; i < img.rgba.size(); i += 4)
        if (img.rgba[i] > 200) n++;
    return n;
}

void testMedia() {
    namespace md = telim::media;
    const std::string json = st::mockLottieJson(0xC52E48);
    std::vector<uint8_t> gz;
    CHECK(md::gzipBytes(json, gz) && gz.size() < json.size() && gz[0] == 0x1F && gz[1] == 0x8B);
    std::string back;
    CHECK(md::gunzipBytes(gz, back) && back == json);
    CHECK(md::gunzipBytes(std::vector<uint8_t>(json.begin(), json.end()), back) && back == json);
    std::vector<uint8_t> junk = {0x1F, 0x8B, 1, 2, 3, 4, 5};
    CHECK(!md::gunzipBytes(junk, back));
    CHECK(!md::gunzipBytes({}, back));

    telim::test::TempMediaDir dir;
    CHECK(dir.ok());
    md::LottieAnimation anim;
    if (md::lottieAvailable()) {
        CHECK(anim.loadTgs(gz, "test-1"));
        CHECK(anim.valid() && anim.frameCount() == 60 && anim.frameRate() == 30);
        md::Image f0, f30;
        CHECK(anim.render(0, 128, f0) && f0.valid() && f0.w == 128);
        CHECK(anim.render(30, 128, f30) && f30.valid());
        int o0 = opaquePixels(f0), o30 = opaquePixels(f30);
        CHECK(o0 > 1000 && o30 > o0);  // the shape grows from 80% to 110%
        CHECK(f0.rgba[0 + 3] == 0);    // a transparent corner
        // Colour: straight RGBA, the fill's red (0xC5) at the centre.
        size_t c = ((size_t)64 * 128 + 64) * 4;
        CHECK(f0.rgba[c] > 0xB0 && f0.rgba[c] < 0xD8 && f0.rgba[c + 3] == 255);
        CHECK(!anim.render(0, 0, f0));
        std::string tgs = dir.path("mock.tgs");
        {
            std::ofstream o(tgs, std::ios::binary);
            o.write((const char *)gz.data(), (std::streamsize)gz.size());
        }
        md::LottieAnimation fromFile;
        CHECK(fromFile.loadFile(tgs) && fromFile.frameCount() == 60);
        md::LottieAnimation bad;
        CHECK(!bad.loadJson("{\"v\":1}", "bad"));
        CHECK(!bad.loadFile(dir.path("missing.tgs")));
    } else {
        // Without rlottie the build still decodes nothing and says so.
        CHECK(!anim.loadTgs(gz, "x") && !anim.valid());
        md::Image img;
        CHECK(!anim.render(0, 64, img));
        std::printf("note: rlottie not linked, TGS checks reduced\n");
    }
    // WEBM (VP9) through FFmpeg.
    std::string webm = dir.path("s.webm");
    bool wrote = writeWebm(webm, 96, 96, 15, 30);
    CHECK(wrote);
    if (wrote) {
        std::vector<md::Image> frames;
        double fps = 0;
        CHECK(md::decodeVideoSticker(webm, 64, 100, frames, fps));
        CHECK(frames.size() >= 10 && frames.size() <= 15);
        CHECK(fps > 20 && fps < 40);
        CHECK(!frames.empty() && frames[0].w == 64 && frames[0].h == 64);
        std::vector<md::Image> capped;
        CHECK(md::decodeVideoSticker(webm, 64, 4, capped, fps) && capped.size() == 4);
        md::Image still;
        CHECK(md::decodeStillSticker(webm, 48, still) && still.w == 48);
    }
    std::vector<md::Image> none;
    double fps = 0;
    CHECK(!md::decodeVideoSticker(dir.path("nope.webm"), 64, 10, none, fps));
    md::Image still;
    std::string png = dir.path("p.png");
    CHECK(telim::test::writePngFile(telim::test::makeTestPattern(40, 20, 0), png));
    CHECK(md::decodeStillSticker(png, 64, still) && still.w == 64 && still.h == 64);
    // Aspect kept: a 2:1 image leaves transparent bands top and bottom.
    CHECK(still.rgba[3] == 0 && still.rgba[((size_t)32 * 64 + 32) * 4 + 3] == 255);
}

// ---------------------------------------------------------------- view
Json answer(const std::string &body, int64_t extra) {
    Json j = parse(body);
    j.set("@extra", Json::makeInt(extra));
    return j;
}
int64_t extraOf(const st::View &v, int kind) {
    for (const auto &kv : v.ops)
        if (kv.second.kind == kind) return kv.first;
    return 0;
}

void testViewRouting() {
    telim::data::Session s;
    telim::TdClient td;
    telim::ApiWrap api(td, s);
    st::View v;
    // Live: the first load asks for installed sets, recent, favourites.
    st::ensureLoaded(v, s, api, false);
    CHECK(v.storeRequested && v.ops.size() == 3);
    int64_t inst = extraOf(v, 1), rec = extraOf(v, 2), fav = extraOf(v, 3);
    CHECK(inst && rec && fav);
    st::ensureLoaded(v, s, api, false);
    CHECK(v.ops.size() == 3);  // once
    CHECK(st::applyFrame(v, answer("{\"@type\":\"stickerSets\",\"total_count\":1,\"sets\":[" +
                                   setInfoJson(91, "Ninety", true, false, 3) + "]}", inst)));
    CHECK(v.store.installed.size() == 1 && v.store.installed[0] == 91);
    CHECK(st::applyFrame(v, answer("{\"@type\":\"stickers\",\"stickers\":[" + stickerJson(5, 91, "a", "stickerFormatWebp") + "]}", rec)));
    CHECK(v.store.recent.size() == 1 && v.store.recent[0] == 5);
    CHECK(st::applyFrame(v, answer("{\"@type\":\"stickers\",\"stickers\":[]}", fav)));
    CHECK(v.store.favourites.empty() && v.ops.empty());
    // Installed sets without stickers get their full set requested.
    st::ensureLoaded(v, s, api, false);
    int64_t setExtra = extraOf(v, 5);
    CHECK(setExtra && v.setRequested.count(91));
    CHECK(st::applyFrame(v, answer(fullSetJson(91, "Ninety", 3), setExtra)));
    CHECK(v.store.sets[91].full && v.store.sets[91].stickers.size() == 3);
    // Stickers tab: trending once; GIFs tab: saved GIFs and the bot.
    v.tab = st::Tab::Stickers;
    st::ensureLoaded(v, s, api, false);
    int64_t tr = extraOf(v, 4);
    CHECK(tr && v.trendingRequested);
    CHECK(st::applyFrame(v, answer("{\"@type\":\"trendingStickerSets\",\"total_count\":1,\"sets\":[" +
                                   setInfoJson(92, "Hot", false, false, 4) + "],\"is_premium\":false}", tr)));
    CHECK(v.store.trending.size() == 1);
    v.tab = st::Tab::Gifs;
    st::ensureLoaded(v, s, api, false);
    int64_t sg = extraOf(v, 10), bot = extraOf(v, 12);
    CHECK(sg && bot && v.gif.botResolving);
    CHECK(st::applyFrame(v, answer("{\"@type\":\"animations\",\"animations\":[" + animationJson(70, "x.mp4") + "]}", sg)));
    CHECK(v.savedGifs.size() == 1);
    CHECK(st::applyFrame(v, answer("{\"@type\":\"chat\",\"id\":140267078,\"type\":{\"@type\":\"chatTypePrivate\",\"user_id\":140267078}}", bot)));
    CHECK(v.gif.botUserId == 140267078 && !v.gif.botResolving);
    // A failed bot lookup is shown, not retried every frame.
    st::View v2;
    v2.tab = st::Tab::Gifs;
    st::ensureLoaded(v2, s, api, false);
    int64_t bot2 = extraOf(v2, 12);
    CHECK(st::applyFrame(v2, answer("{\"@type\":\"error\",\"code\":400,\"message\":\"USERNAME_NOT_OCCUPIED\"}", bot2)));
    CHECK(!v2.gif.error.empty() && v2.gif.botUserId == 0);
    size_t n2 = v2.ops.size();
    st::ensureLoaded(v2, s, api, false);
    CHECK(v2.ops.size() == n2);

    // Updates are observed, not consumed.
    CHECK(!st::applyFrame(v, parse("{\"@type\":\"updateFavoriteStickers\",\"sticker_ids\":[5]}")));
    CHECK(v.store.favourites.size() == 1);
    CHECK(!st::applyFrame(v, parse("{\"@type\":\"updateSavedAnimations\",\"animation_ids\":[70,71]}")));
    CHECK(!v.savedRequested);  // 71 is new: refetch
    CHECK(!st::applyFrame(v, parse("{\"@type\":\"updateSavedAnimations\",\"animation_ids\":[]}")));
    CHECK(v.savedGifs.empty());
    // Downloads finish through updateFile.
    v.downloads.insert(300);
    CHECK(!st::applyFrame(v, parse("{\"@type\":\"updateFile\",\"file\":{\"@type\":\"file\",\"id\":300,\"local\":{\"path\":\"/c/300.webp\",\"is_downloading_completed\":true}}}")));
    CHECK(v.paths[300] == "/c/300.webp");
    CHECK(!st::applyFrame(v, parse("{\"@type\":\"updateFile\",\"file\":{\"@type\":\"file\",\"id\":301,\"local\":{\"path\":\"/c/301\",\"is_downloading_completed\":true}}}")));
    CHECK(!v.paths.count(301));  // not ours
    // Unknown @extra: not consumed.
    CHECK(!st::applyFrame(v, answer("{\"@type\":\"ok\"}", 999999)));

    // Custom emoji: one batched request, answers fill the cache.
    st::requestCustomEmoji(v, {11, 12, 11}, api, false);
    int64_t ce = extraOf(v, 15);
    CHECK(ce && v.customEmoji.pending(11) && v.customEmoji.pending(12));
    CHECK(st::applyFrame(v, answer("{\"@type\":\"stickers\",\"stickers\":[" + stickerJson(400, 9, "a", "stickerFormatWebp", 11) + "]}", ce)));
    CHECK(v.customEmoji.get(11) && v.customEmoji.failed(12));
    st::requestCustomEmoji(v, {11, 12}, api, false);
    CHECK(extraOf(v, 15) == 0);  // nothing new to ask
    CHECK(st::customEmojiTexture(nullptr, v, api, 0, false) == 0);
    CHECK(st::customEmojiTexture(nullptr, v, api, 11, false) == 0);  // not downloaded yet
    CHECK(v.downloads.count(400) && extraOf(v, 16));

    // Set box: open (live asks for the set), change, error toast.
    st::openSetBox(v, 92, api, false);
    CHECK(v.boxOpen && v.boxSet == 92 && extraOf(v, 5));
    int64_t boxSet = extraOf(v, 5);
    CHECK(st::applyFrame(v, answer("{\"@type\":\"error\",\"code\":400,\"message\":\"STICKERSET_INVALID\"}", boxSet)));
    CHECK(!v.boxError.empty());
    // Favourite error reverts the optimistic toggle.
    st::toggleFavourite(v.store, 5, false);
    v.ops[777001] = st::View::Op{9, 0, 5, false, "", {}};
    CHECK(st::applyFrame(v, answer("{\"@type\":\"error\",\"code\":400,\"message\":\"X\"}", 777001)));
    CHECK(st::isFavourite(v.store, 5) && !v.toast.empty());
    // changeStickerSet ok -> local state + toast.
    v.ops[777002] = st::View::Op{8, 92, 0, true, "Stickers added", {0}};
    CHECK(st::applyFrame(v, answer("{\"@type\":\"ok\"}", 777002)));
    CHECK(v.store.installed.front() == 92 && v.toast == "Stickers added" && !v.boxBusy);
    // GIF search answer / error.
    v.ops[777003] = st::View::Op{13, 0, 0, false, "cats", {}};
    CHECK(st::applyFrame(v, answer("{\"@type\":\"inlineQueryResults\",\"inline_query_id\":\"8\",\"next_offset\":\"\",\"results\":[{\"@type\":\"inlineQueryResultAnimation\",\"id\":\"q\",\"title\":\"t\",\"animation\":" + animationJson(80, "q.mp4") + "}]}", 777003)));
    CHECK(v.gif.query == "cats" && v.gif.results.size() == 1 && v.gif.queryId == 8);
    v.ops[777004] = st::View::Op{13, 0, 0, false, "dogs", {}};
    CHECK(st::applyFrame(v, answer("{\"@type\":\"error\",\"code\":400,\"message\":\"BOT_RESPONSE_TIMEOUT\"}", 777004)));
    CHECK(v.gif.results.empty() && !v.gif.error.empty());
    // Emoji keyword answer.
    v.ops[777005] = st::View::Op{14, 0, 0, false, "smile", {}};
    CHECK(st::applyFrame(v, answer("{\"@type\":\"emojiKeywords\",\"emoji_keywords\":[{\"emoji\":\"S\",\"keyword\":\"smile\"}]}", 777005)));
    CHECK(v.serverEmojiQuery == "smile" && v.serverEmoji.size() == 1);

    // Sends: request shape per choice; emoji is not a request.
    st::Choice c;
    c.kind = st::Choice::Kind::Emoji;
    CHECK(st::requestFor(c, 5, 0).isNull());
    c.kind = st::Choice::Kind::Sticker;
    c.sticker = v.store.sets[91].stickers[0];
    CHECK(st::requestFor(c, 5, 0).tdType() == "sendMessage");
    c.kind = st::Choice::Kind::InlineGif;
    c.resultId = "q";
    c.queryId = 8;
    CHECK(st::requestFor(c, 5, 0).tdType() == "sendInlineQueryResultMessage");
    c.kind = st::Choice::Kind::SavedGif;
    CHECK(at(st::requestFor(c, 5, 0), "input_message_content").tdType() == "inputMessageAnimation");

    // Live send: a local echo + addRecentSticker; recent updated.
    telim::data::Chat chat;
    chat.id = 5;
    chat.title = "Alice";
    chat.kind = "Private";
    s.addChat(chat);
    st::Choice sc;
    sc.kind = st::Choice::Kind::Sticker;
    sc.sticker = v.store.sets[91].stickers[1];
    v.choices.push_back(sc);
    size_t before = s.chat(5)->messages.size();
    st::sendChoices(nullptr, v, s, api, 5, 0, false);
    CHECK(v.choices.empty() && s.chat(5)->messages.size() == before + 1);
    CHECK(v.store.recent[0] == sc.sticker.fileId && extraOf(v, 18));
    // Mock send: a sticker message with the sticker's file id.
    st::View mv;
    st::ensureLoaded(mv, s, api, true);
    CHECK(mv.mockSeeded && mv.store.installed.size() == 2 && mv.savedGifs.size() == 4);
    CHECK(!mv.recentEmoji.list.empty() && mv.ops.empty());
    st::Choice ms;
    ms.kind = st::Choice::Kind::Sticker;
    ms.sticker = mv.store.sets[7002].stickers[0];
    mv.choices.push_back(ms);
    st::Choice mg;
    mg.kind = st::Choice::Kind::SavedGif;
    mg.animation = mv.savedGifs[0];
    mv.choices.push_back(mg);
    before = s.chat(5)->messages.size();
    st::sendChoices(nullptr, mv, s, api, 5, 0, true);
    const auto &msgs = s.chat(5)->messages;
    CHECK(msgs.size() == before + 2);
    CHECK(msgs[msgs.size() - 2].media.kind == "sticker" && msgs[msgs.size() - 2].media.fileId == ms.sticker.fileId);
    CHECK(msgs[msgs.size() - 2].media.isAnimatedSticker);
    CHECK(msgs.back().media.kind == "animation" && msgs.back().mine);
    // Mock set box / debug hooks.
    st::View dv;
    st::applyDebug(dv, "set", api);
    CHECK(dv.openRequest && dv.boxOpen && dv.boxSet == 7003 && dv.ops.empty());
    st::View sv;
    st::applyDebug(sv, "search", api);
    CHECK(sv.tab == st::Tab::Stickers && std::string(sv.search) == "cat");
    st::View gv;
    st::applyDebug(gv, "gifs", api);
    CHECK(gv.tab == st::Tab::Gifs && gv.openRequest);
}

// Custom emoji entities reach the bubble layout (rich text).
void testCustomEmojiEntities() {
    Json ft = parse("{\"@type\":\"formattedText\",\"text\":\"hi \xF0\x9F\x98\x80!\",\"entities\":[{\"@type\":\"textEntity\",\"offset\":3,\"length\":2,\"type\":{\"@type\":\"textEntityTypeCustomEmoji\",\"custom_emoji_id\":\"5368324170671202286\"}}]}");
    std::vector<telim::data::TextEntity> es = telim::data::parseTextEntities(ft);
    CHECK(es.size() == 1 && es[0].customEmojiId == 5368324170671202286LL);
    CHECK(telim::richtext::styleForType("textEntityTypeCustomEmoji") == telim::richtext::kCustomEmoji);
    auto spans = telim::richtext::buildSpans("hi \xF0\x9F\x98\x80!", es);
    CHECK(spans.size() == 3);
    CHECK(spans.size() == 3 && (spans[1].style & telim::richtext::kCustomEmoji));
    CHECK(spans.size() == 3 && telim::richtext::customEmojiIdOf(spans[1].url) == 5368324170671202286LL);
    CHECK(spans.size() == 3 && spans[1].text == "\xF0\x9F\x98\x80");
    CHECK(telim::richtext::customEmojiIdOf("https://x") == 0);
    CHECK(telim::richtext::customEmojiIdOf("ce:junk") == 0);
    // Sticker messages read the format (TGS / WEBM) from sticker.format.
    telim::data::Session s;
    telim::data::Chat chat;
    chat.id = 9;
    chat.kind = "Private";
    s.addChat(chat);
}

}  // namespace

int main() {
    testParse();
    testStore();
    testUpdates();
    testSetActions();
    testEmoji();
    testCustomEmojiCache();
    testFrameCache();
    testGifs();
    testRequests();
    testPicker();
    testMock();
    testMedia();
    testViewRouting();
    testCustomEmojiEntities();
    std::printf("stickers_emoji: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
