// Telim — stickers, emoji and GIFs: logic half (batch 8). See stickers.h.

#include "ui/stickers.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "ui/chat_helpers.h"

namespace telim::stickers {

namespace {

Json obj(const char *type) {
    Json j = Json::makeObj();
    j.set("@type", Json::makeStr(type));
    return j;
}
int64_t gInt(const Json &o, const char *k, int64_t fb = 0) {
    const Json *v = o.find(k);
    return v ? v->asInt(fb) : fb;
}
std::string gStr(const Json &o, const char *k) {
    const Json *v = o.find(k);
    return v ? v->asString() : std::string();
}
bool gBool(const Json &o, const char *k, bool fb = false) {
    const Json *v = o.find(k);
    return v ? v->asBool(fb) : fb;
}
const Json *gArr(const Json &o, const char *k) {
    const Json *v = o.find(k);
    return v && v->isArray() ? v : nullptr;
}
std::string lower(std::string s) {
    for (char &c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}
bool contains(const std::string &hay, const std::string &needle) {
    return lower(hay).find(lower(needle)) != std::string::npos;
}
// file -> (id, local path when complete)
void readFile(const Json *file, int32_t &id, std::string &path) {
    if (!file || !file->isObject()) return;
    id = (int32_t)gInt(*file, "id");
    if (const Json *local = file->find("local"))
        if (gBool(*local, "is_downloading_completed")) path = gStr(*local, "path");
}
void readThumb(const Json &parent, int32_t &id, std::string &path) {
    const Json *t = parent.find("thumbnail");
    if (t && t->isObject()) readFile(t->find("file"), id, path);
}
Json inputFileId(int32_t id) {
    Json f = obj("inputFileId");
    f.set("id", Json::makeInt(id));
    return f;
}
Json replyTo(int64_t messageId) {
    if (messageId == 0) return Json();
    Json r = obj("inputMessageReplyToMessage");
    r.set("message_id", Json::makeInt(messageId));
    r.set("quote", Json());
    r.set("checklist_task_id", Json::makeInt(0));
    return r;
}
Json stickerType(bool customEmoji) {
    return obj(customEmoji ? "stickerTypeCustomEmoji" : "stickerTypeRegular");
}
Json sendMessage(int64_t chatId, int64_t reply, Json content) {
    Json req = obj("sendMessage");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("topic_id", Json());
    req.set("reply_to", replyTo(reply));
    Json opts = obj("messageSendOptions");
    opts.set("disable_notification", Json::makeBool(false));
    opts.set("from_background", Json::makeBool(false));
    // Sending a sticker moves its set to the top (as Telegram apps do).
    opts.set("update_order_of_installed_sticker_sets", Json::makeBool(true));
    req.set("options", opts);
    req.set("reply_markup", Json());
    req.set("input_message_content", std::move(content));
    return req;
}
void decodeUtf8(const std::string &s, std::vector<uint32_t> &out) {
    for (size_t i = 0; i < s.size();) {
        unsigned char c = (unsigned char)s[i];
        uint32_t cp = c;
        int n = 1;
        if (c >= 0xF0) { cp = c & 0x07; n = 4; }
        else if (c >= 0xE0) { cp = c & 0x0F; n = 3; }
        else if (c >= 0xC0) { cp = c & 0x1F; n = 2; }
        for (int k = 1; k < n && i + k < s.size(); k++)
            cp = (cp << 6) | ((unsigned char)s[i + k] & 0x3F);
        out.push_back(cp);
        i += n;
    }
}
std::string encodeUtf8(const std::vector<uint32_t> &cps) {
    std::string out;
    for (uint32_t cp : cps) Json::appendUtf8(out, cp);
    return out;
}

}  // namespace

// ------------------------------------------------------------ stickers
Format formatFromJson(const Json &f) {
    std::string t = f.tdType();
    if (t == "stickerFormatWebp") return Format::Webp;
    if (t == "stickerFormatTgs") return Format::Tgs;
    if (t == "stickerFormatWebm") return Format::Webm;
    return Format::Unknown;
}
const char *formatName(Format f) {
    switch (f) {
        case Format::Webp: return "webp";
        case Format::Tgs: return "tgs";
        case Format::Webm: return "webm";
        default: return "unknown";
    }
}

Sticker parseSticker(const Json &j) {
    Sticker s;
    s.id = gInt(j, "id");
    s.setId = gInt(j, "set_id");
    s.width = (int)gInt(j, "width", 512);
    s.height = (int)gInt(j, "height", 512);
    s.emoji = gStr(j, "emoji");
    if (const Json *f = j.find("format")) s.format = formatFromJson(*f);
    if (const Json *ft = j.find("full_type")) {
        if (ft->tdType() == "stickerFullTypeCustomEmoji")
            s.customEmojiId = gInt(*ft, "custom_emoji_id");
        else if (ft->tdType() == "stickerFullTypeRegular") {
            const Json *pa = ft->find("premium_animation");
            s.premium = pa && pa->isObject();
        }
    }
    readFile(j.find("sticker"), s.fileId, s.localPath);
    if (s.fileId == 0) s.fileId = (int32_t)s.id;
    readThumb(j, s.thumbFileId, s.thumbPath);
    return s;
}

namespace {
void readSetCommon(Set &s, const Json &j) {
    s.id = gInt(j, "id");
    s.title = gStr(j, "title");
    s.name = gStr(j, "name");
    if (const Json *t = j.find("sticker_type")) s.type = t->tdType();
    s.installed = gBool(j, "is_installed");
    s.archived = gBool(j, "is_archived");
    s.official = gBool(j, "is_official");
    s.owned = gBool(j, "is_owned");
    s.viewed = gBool(j, "is_viewed", true);
}
}  // namespace

Set parseSetInfo(const Json &j) {
    Set s;
    readSetCommon(s, j);
    s.size = (int)gInt(j, "size");
    if (const Json *c = gArr(j, "covers"))
        for (const Json &x : c->arr) s.covers.push_back(parseSticker(x));
    return s;
}

Set parseSet(const Json &j) {
    Set s;
    readSetCommon(s, j);
    if (const Json *c = gArr(j, "stickers"))
        for (const Json &x : c->arr) s.stickers.push_back(parseSticker(x));
    s.size = (int)s.stickers.size();
    s.full = true;
    return s;
}

std::vector<SetAction> setActions(const Set &s) {
    if (s.archived) return {SetAction::Unarchive, SetAction::Remove};
    if (!s.installed) return {SetAction::Add};
    if (s.owned) return {SetAction::Archive};  // own sets are archived, not deleted
    return {SetAction::Remove, SetAction::Archive};
}
const char *setActionLabel(SetAction a) {
    switch (a) {
        case SetAction::Add: return "Add stickers";
        case SetAction::Remove: return "Remove";
        case SetAction::Archive: return "Archive";
        case SetAction::Unarchive: return "Unarchive";
    }
    return "";
}
std::string countLabel(int n, bool emoji) {
    std::string unit = emoji ? "emoji" : (n == 1 ? "sticker" : "stickers");
    return std::to_string(n) + " " + unit;
}

void remember(Store &s, const Sticker &st) {
    if (st.fileId == 0) return;
    Sticker &dst = s.byFile[st.fileId];
    std::string path = dst.localPath, thumb = dst.thumbPath;
    dst = st;
    if (dst.localPath.empty()) dst.localPath = path;
    if (dst.thumbPath.empty()) dst.thumbPath = thumb;
}
const Sticker *byFile(const Store &s, int32_t fileId) {
    auto it = s.byFile.find(fileId);
    return it == s.byFile.end() ? nullptr : &it->second;
}

std::vector<int32_t> applyStickers(Store &s, const Json &stickers) {
    std::vector<int32_t> ids;
    if (const Json *a = gArr(stickers, "stickers"))
        for (const Json &x : a->arr) {
            Sticker st = parseSticker(x);
            remember(s, st);
            if (st.fileId) ids.push_back(st.fileId);
        }
    return ids;
}

namespace {
void mergeSet(Store &s, Set in) {
    auto it = s.sets.find(in.id);
    if (it != s.sets.end() && it->second.full && !in.full) {
        // Keep the full sticker list; refresh flags, title and covers.
        it->second.title = in.title;
        it->second.name = in.name;
        it->second.installed = in.installed;
        it->second.archived = in.archived;
        it->second.official = in.official;
        it->second.owned = in.owned;
        it->second.viewed = in.viewed;
        if (!in.covers.empty()) it->second.covers = in.covers;
        return;
    }
    for (const Sticker &st : in.covers) remember(s, st);
    for (const Sticker &st : in.stickers) remember(s, st);
    s.sets[in.id] = std::move(in);
}
}  // namespace

std::vector<int64_t> applySetInfos(Store &s, const Json &stickerSets) {
    std::vector<int64_t> ids;
    if (const Json *a = gArr(stickerSets, "sets"))
        for (const Json &x : a->arr) {
            Set set = parseSetInfo(x);
            if (!set.id) continue;
            ids.push_back(set.id);
            mergeSet(s, std::move(set));
        }
    return ids;
}

void applyTrending(Store &s, const Json &t, bool append) {
    std::vector<int64_t> ids = applySetInfos(s, t);
    if (!append) s.trending.clear();
    for (int64_t id : ids)
        if (std::find(s.trending.begin(), s.trending.end(), id) == s.trending.end())
            s.trending.push_back(id);
    s.trendingTotal = (int)gInt(t, "total_count", (int64_t)s.trending.size());
    s.trendingLoaded = true;
}

const Set &applySet(Store &s, const Json &stickerSet) {
    Set set = parseSet(stickerSet);
    int64_t id = set.id;
    mergeSet(s, std::move(set));
    return s.sets[id];
}

void applyChange(Store &s, int64_t setId, bool installed, bool archived) {
    Set &set = s.sets[setId];
    set.id = setId;
    set.installed = installed;
    set.archived = archived;
    std::vector<int64_t> &list =
        set.type == "stickerTypeCustomEmoji" ? s.installedEmoji : s.installed;
    auto it = std::find(list.begin(), list.end(), setId);
    if (installed && !archived) {
        if (it == list.end()) list.insert(list.begin(), setId);  // new sets go on top
    } else if (it != list.end()) {
        list.erase(it);
    }
}

void toggleFavourite(Store &s, int32_t fileId, bool add) {
    auto it = std::find(s.favourites.begin(), s.favourites.end(), fileId);
    if (it != s.favourites.end()) s.favourites.erase(it);
    if (add) s.favourites.insert(s.favourites.begin(), fileId);
}
bool isFavourite(const Store &s, int32_t fileId) {
    return std::find(s.favourites.begin(), s.favourites.end(), fileId) != s.favourites.end();
}
void noteRecent(Store &s, int32_t fileId) {
    auto it = std::find(s.recent.begin(), s.recent.end(), fileId);
    if (it != s.recent.end()) s.recent.erase(it);
    s.recent.insert(s.recent.begin(), fileId);
    if ((int)s.recent.size() > kRecentMax) s.recent.resize(kRecentMax);
}

bool applyUpdate(Store &s, const Json &u) {
    std::string t = u.tdType();
    auto ids32 = [&](const char *k) {
        std::vector<int32_t> v;
        if (const Json *a = gArr(u, k))
            for (const Json &x : a->arr) v.push_back((int32_t)x.asInt());
        return v;
    };
    auto allKnown = [&](const std::vector<int32_t> &v) {
        for (int32_t id : v)
            if (!s.byFile.count(id)) return false;
        return true;
    };
    if (t == "updateRecentStickers") {
        if (gBool(u, "is_attached")) return true;  // attached (mask) list: not shown
        s.recent = ids32("sticker_ids");
        if (!allKnown(s.recent)) s.needRecent = true;
        return true;
    }
    if (t == "updateFavoriteStickers") {
        s.favourites = ids32("sticker_ids");
        if (!allKnown(s.favourites)) s.needFavourites = true;
        return true;
    }
    if (t == "updateInstalledStickerSets") {
        const Json *st = u.find("sticker_type");
        bool emoji = st && st->tdType() == "stickerTypeCustomEmoji";
        if (st && st->tdType() == "stickerTypeMask") return true;
        std::vector<int64_t> ids;
        if (const Json *a = gArr(u, "sticker_set_ids"))
            for (const Json &x : a->arr) ids.push_back(x.asInt());
        (emoji ? s.installedEmoji : s.installed) = ids;
        for (auto &kv : s.sets) {
            if (kv.second.type != (emoji ? "stickerTypeCustomEmoji" : "stickerTypeRegular"))
                continue;
            bool in = std::find(ids.begin(), ids.end(), kv.first) != ids.end();
            if (in) { kv.second.installed = true; kv.second.archived = false; }
            else kv.second.installed = false;
        }
        for (int64_t id : ids)
            if (!s.sets.count(id)) s.needInstalled = true;
        return true;
    }
    if (t == "updateTrendingStickerSets") {
        const Json *st = u.find("sticker_type");
        if (st && st->tdType() != "stickerTypeRegular") return true;
        if (const Json *sets = u.find("sticker_sets")) applyTrending(s, *sets, false);
        return true;
    }
    return false;
}

std::vector<const Sticker *> resolve(const Store &s, const std::vector<int32_t> &ids) {
    std::vector<const Sticker *> out;
    for (int32_t id : ids)
        if (const Sticker *st = byFile(s, id)) out.push_back(st);
    return out;
}

std::vector<const Set *> installedSets(const Store &s, const std::string &query) {
    std::vector<const Set *> out;
    for (int64_t id : s.installed) {
        auto it = s.sets.find(id);
        if (it == s.sets.end()) continue;
        if (!query.empty() && !contains(it->second.title, query) &&
            !contains(it->second.name, query))
            continue;
        out.push_back(&it->second);
    }
    return out;
}

// ------------------------------------------------------------ emoji
const std::vector<EmojiCategory> &emojiCategories() {
    static const std::vector<EmojiCategory> cats = {
        {"Smileys & People", "😀",
         {"😀", "😃", "😄", "😁", "😆", "😅", "😂", "🤣", "😊", "😇", "🙂", "🙃",
          "😉", "😌", "😍", "🥰", "😘", "😋", "😛", "😜", "🤪", "🤨", "🧐", "🤓",
          "😎", "🥳", "😏", "😒", "😞", "😔", "😟", "😕", "🙁", "😣", "😖", "😫",
          "😩", "🥺", "😢", "😭", "😤", "😠", "😡", "🤯", "😳", "🥵", "🥶", "😱",
          "🤔", "🤗", "🤭", "🤫", "😴", "🤤", "😷", "🤒", "👋", "🤚", "✋", "🖐",
          "👌", "🤌", "✌", "🤞", "🤟", "🤘", "🤙", "👈", "👉", "👆", "👇", "👍",
          "👎", "✊", "👊", "👏", "🙌", "👐", "🤲", "🙏", "💪", "👀", "👶", "🧒",
          "👦", "👧", "🧑", "👨", "👩", "🧓", "👴", "👵"}},
        {"Animals & Nature", "🐶",
         {"🐶", "🐱", "🐭", "🐹", "🐰", "🦊", "🐻", "🐼", "🐨", "🐯", "🦁", "🐮",
          "🐷", "🐸", "🐵", "🐔", "🐧", "🐦", "🦆", "🦅", "🦉", "🐺", "🐴", "🦄",
          "🐝", "🦋", "🐌", "🐞", "🐢", "🐍", "🐙", "🐬", "🐳", "🦈", "🌵", "🌲",
          "🌳", "🌴", "🌱", "🌿", "🍀", "🍁", "🍂", "🌸", "🌼", "🌻", "🌹", "🌷",
          "🌙", "⭐", "🌟", "🔥", "🌈", "☀", "⛅", "❄", "🌊", "💧"}},
        {"Food & Drink", "🍔",
         {"🍏", "🍎", "🍐", "🍊", "🍋", "🍌", "🍉", "🍇", "🍓", "🍒", "🍑", "🥭",
          "🍍", "🥥", "🥝", "🍅", "🥑", "🥦", "🥕", "🌽", "🌶", "🥐", "🍞", "🧀",
          "🥚", "🍳", "🥞", "🥓", "🍗", "🍖", "🌭", "🍔", "🍟", "🍕", "🌮", "🌯",
          "🍝", "🍜", "🍣", "🍱", "🍩", "🍪", "🎂", "🍰", "🍫", "🍿", "☕", "🍵",
          "🥤", "🍺", "🍷", "🥂"}},
        {"Activity", "⚽",
         {"⚽", "🏀", "🏈", "⚾", "🎾", "🏐", "🏉", "🎱", "🏓", "🏸", "🥅", "🏒",
          "⛳", "🏹", "🎣", "🥊", "🥋", "⛸", "🎿", "🏂", "🏋", "🚴", "🏊", "🏄",
          "🧗", "🏆", "🥇", "🥈", "🥉", "🏅", "🎖", "🎫", "🎪", "🎭", "🎨", "🎬",
          "🎤", "🎧", "🎼", "🎹", "🥁", "🎷", "🎺", "🎸", "🎻", "🎲", "🎯", "🎮"}},
        {"Travel & Places", "🚗",
         {"🚗", "🚕", "🚙", "🚌", "🚎", "🏎", "🚓", "🚑", "🚒", "🚐", "🚚", "🚜",
          "🛴", "🚲", "🛵", "🏍", "✈", "🚀", "🛸", "🚁", "⛵", "🚤", "🚢", "⚓",
          "🚉", "🚇", "🗺", "🗽", "🗼", "🏰", "🏯", "🏟", "🎡", "🎢", "⛲", "🏖",
          "🏝", "🏜", "🌋", "⛰", "🏔", "🗻", "🏕", "🏠", "🏡", "🏢", "🏥", "🏦",
          "🏨", "🏫", "⛪", "🕌"}},
        {"Objects", "💡",
         {"⌚", "📱", "💻", "⌨", "🖥", "🖨", "🖱", "💾", "💿", "📷", "📹", "🎥",
          "📞", "☎", "📺", "📻", "⏰", "⌛", "📡", "🔋", "🔌", "💡", "🔦", "🕯",
          "💸", "💵", "💰", "💳", "💎", "⚖", "🔧", "🔨", "🛠", "⚙", "🔫", "💣",
          "🔪", "🛡", "🔮", "💊", "💉", "🧬", "🔬", "🔭", "🧹", "🧺", "🎁", "🎈",
          "🎉", "🎊", "✉", "📦", "📝", "📚", "📎", "✂", "🔒", "🔑"}},
        {"Symbols", "❤",
         {"❤", "🧡", "💛", "💚", "💙", "💜", "🖤", "🤍", "🤎", "💔", "❣", "💕",
          "💞", "💓", "💗", "💖", "💘", "💝", "☮", "✝", "☪", "🕉", "☯", "✡",
          "♈", "♉", "♊", "♋", "♌", "♍", "♎", "♏", "♐", "♑", "♒", "♓",
          "⛔", "🚫", "❌", "⭕", "❗", "❓", "‼", "⁉", "💯", "✅", "☑", "✔",
          "➕", "➖", "➗", "✖", "♻", "⚠", "🔔", "🔕", "🎵", "🎶", "💤", "💬"}},
        {"Flags", "🏁",
         {"🏁", "🚩", "🎌", "🏴", "🏳", "🏳️‍🌈", "🇮🇷", "🇺🇸", "🇬🇧", "🇩🇪", "🇫🇷",
          "🇮🇹", "🇪🇸", "🇯🇵", "🇨🇳", "🇮🇳", "🇧🇷", "🇨🇦", "🇦🇺", "🇷🇺", "🇹🇷",
          "🇺🇦", "🇳🇱", "🇸🇪", "🇳🇴", "🇫🇮", "🇩🇰", "🇨🇭", "🇦🇪", "🇰🇷", "🇲🇽"}},
    };
    return cats;
}

namespace {
// Bases that take a Fitzpatrick modifier (hands, people), by first
// code point. A starter set: the hands and people in emojiCategories.
const std::set<uint32_t> &toneBases() {
    static const std::set<uint32_t> b = {
        0x1F44B, 0x1F91A, 0x270B, 0x1F590, 0x1F44C, 0x1F90C, 0x270C, 0x1F91E,
        0x1F91F, 0x1F918, 0x1F919, 0x1F448, 0x1F449, 0x1F446, 0x1F447, 0x1F44D,
        0x1F44E, 0x270A, 0x1F44A, 0x1F44F, 0x1F64C, 0x1F450, 0x1F932, 0x1F64F,
        0x1F4AA, 0x1F476, 0x1F9D2, 0x1F466, 0x1F467, 0x1F9D1, 0x1F468, 0x1F469,
        0x1F9D3, 0x1F474, 0x1F475, 0x1F3CB, 0x1F6B4, 0x1F3CA, 0x1F3C4, 0x1F9D7,
        0x1F3C2};
    return b;
}
bool isTone(uint32_t cp) { return cp >= 0x1F3FB && cp <= 0x1F3FF; }
}  // namespace

bool supportsSkinTone(const std::string &emoji) {
    std::vector<uint32_t> cps;
    decodeUtf8(emoji, cps);
    return !cps.empty() && toneBases().count(cps[0]) != 0;
}
std::string stripSkinTone(const std::string &emoji) {
    std::vector<uint32_t> cps, out;
    decodeUtf8(emoji, cps);
    for (uint32_t cp : cps)
        if (!isTone(cp)) out.push_back(cp);
    return encodeUtf8(out);
}
std::string withSkinTone(const std::string &emoji, int tone) {
    std::string base = stripSkinTone(emoji);
    if (tone < 1 || tone > 5 || !supportsSkinTone(base)) return base;
    std::vector<uint32_t> cps, out;
    decodeUtf8(base, cps);
    out.push_back(cps[0]);
    out.push_back(0x1F3FA + (uint32_t)tone);
    size_t i = 1;
    if (i < cps.size() && cps[i] == 0xFE0F) i++;  // the modifier replaces VS16
    for (; i < cps.size(); i++) out.push_back(cps[i]);
    return encodeUtf8(out);
}
const char *skinToneSwatch(int tone) {
    static const char *sw[] = {"👋", "👋🏻", "👋🏼", "👋🏽", "👋🏾", "👋🏿"};
    return (tone >= 0 && tone <= 5) ? sw[tone] : sw[0];
}

void RecentEmoji::note(const std::string &emoji) {
    std::string base = stripSkinTone(emoji);
    auto it = std::find(list.begin(), list.end(), base);
    if (it != list.end()) list.erase(it);
    list.insert(list.begin(), base);
    if ((int)list.size() > kRecentEmojiMax) list.resize(kRecentEmojiMax);
}

std::vector<std::string> parseEmojiKeywords(const Json &k) {
    std::vector<std::string> out;
    if (const Json *a = gArr(k, "emoji_keywords"))
        for (const Json &x : a->arr) {
            std::string e = gStr(x, "emoji");
            if (!e.empty() && std::find(out.begin(), out.end(), e) == out.end())
                out.push_back(e);
        }
    return out;
}

std::vector<std::string> searchEmoji(const std::string &query,
                                     const std::vector<std::string> &server) {
    std::vector<std::string> out;
    auto add = [&](const std::string &e) {
        if (!e.empty() && std::find(out.begin(), out.end(), e) == out.end()) out.push_back(e);
    };
    for (const std::string &e : server) add(e);
    if (query.empty()) return out;
    for (const chathelpers::EmojiEntry &e : chathelpers::emojiTable())
        if (contains(e.name, query) || contains(e.shortcode, query)) add(e.emoji);
    for (const EmojiCategory &c : emojiCategories())
        if (contains(c.name, query))
            for (const std::string &e : c.emoji) add(e);
    return out;
}

// ------------------------------------------------------------ custom emoji
const Sticker *CustomEmojiCache::get(int64_t id) {
    auto it = map_.find(id);
    if (it == map_.end()) return nullptr;
    lru_.splice(lru_.begin(), lru_, it->second.second);
    return &it->second.first;
}
void CustomEmojiCache::want(int64_t id) {
    if (id == 0 || map_.count(id) || pending_.count(id) || failed_.count(id)) return;
    if (std::find(queue_.begin(), queue_.end(), id) != queue_.end()) return;
    queue_.push_back(id);
}
std::vector<int64_t> CustomEmojiCache::takeBatch() {
    size_t n = std::min(queue_.size(), kCustomEmojiBatch);
    std::vector<int64_t> out(queue_.begin(), queue_.begin() + n);
    queue_.erase(queue_.begin(), queue_.begin() + n);
    for (int64_t id : out) pending_.insert(id);
    return out;
}
void CustomEmojiCache::put(const Sticker &s) {
    auto it = map_.find(s.customEmojiId);
    if (it != map_.end()) {
        it->second.first = s;
        lru_.splice(lru_.begin(), lru_, it->second.second);
        return;
    }
    lru_.push_front(s.customEmojiId);
    map_[s.customEmojiId] = {s, lru_.begin()};
    while (map_.size() > cap_) {
        int64_t old = lru_.back();
        lru_.pop_back();
        map_.erase(old);
    }
}
void CustomEmojiCache::apply(const std::vector<int64_t> &asked, const Json &stickers) {
    std::set<int64_t> got;
    if (const Json *a = gArr(stickers, "stickers"))
        for (const Json &x : a->arr) {
            Sticker s = parseSticker(x);
            if (!s.customEmojiId) continue;
            got.insert(s.customEmojiId);
            pending_.erase(s.customEmojiId);
            put(s);
        }
    for (int64_t id : asked)
        if (!got.count(id)) {
            pending_.erase(id);
            failed_.insert(id);
        }
}
void CustomEmojiCache::fail(const std::vector<int64_t> &asked) {
    for (int64_t id : asked) {
        pending_.erase(id);
        failed_.insert(id);
    }
}
std::string customEmojiFallback(const std::string &alt) { return alt.empty() ? "?" : alt; }

// ------------------------------------------------------------ frame cache
const std::vector<uint8_t> *FrameCache::get(const FrameKey &k) {
    auto it = map_.find(k);
    if (it == map_.end()) return nullptr;
    lru_.splice(lru_.begin(), lru_, it->second.second);
    return &it->second.first;
}
void FrameCache::put(const FrameKey &k, std::vector<uint8_t> rgba) {
    if (rgba.size() > budget_) return;
    auto it = map_.find(k);
    if (it != map_.end()) {
        bytes_ -= it->second.first.size();
        lru_.erase(it->second.second);
        map_.erase(it);
    }
    bytes_ += rgba.size();
    lru_.push_front(k);
    map_.emplace(k, std::make_pair(std::move(rgba), lru_.begin()));
    while (bytes_ > budget_ && !lru_.empty()) {
        FrameKey old = lru_.back();
        lru_.pop_back();
        auto o = map_.find(old);
        bytes_ -= o->second.first.size();
        map_.erase(o);
    }
}
void FrameCache::dropFile(int32_t fileId) {
    for (auto it = map_.begin(); it != map_.end();) {
        if (it->first.fileId == fileId) {
            bytes_ -= it->second.first.size();
            lru_.erase(it->second.second);
            it = map_.erase(it);
        } else {
            ++it;
        }
    }
}
int frameAt(double seconds, double fps, int frames) {
    if (frames <= 0 || fps <= 0 || seconds < 0) return 0;
    long long f = (long long)std::floor(seconds * fps);
    return (int)(f % frames);
}

// ------------------------------------------------------------ GIFs
Animation parseAnimation(const Json &j) {
    Animation a;
    a.width = (int)gInt(j, "width");
    a.height = (int)gInt(j, "height");
    a.duration = (int)gInt(j, "duration");
    a.fileName = gStr(j, "file_name");
    a.mimeType = gStr(j, "mime_type");
    readFile(j.find("animation"), a.fileId, a.localPath);
    readThumb(j, a.thumbFileId, a.thumbPath);
    return a;
}
std::vector<Animation> parseAnimations(const Json &j) {
    std::vector<Animation> out;
    if (const Json *a = gArr(j, "animations"))
        for (const Json &x : a->arr) {
            Animation an = parseAnimation(x);
            if (an.fileId) out.push_back(an);
        }
    return out;
}
void applyGifResults(GifSearch &g, const std::string &query, const Json &r, bool append) {
    if (!append || g.query != query) g.results.clear();
    g.query = query;
    g.queryId = gInt(r, "inline_query_id");
    g.nextOffset = gStr(r, "next_offset");
    g.loading = false;
    g.error.clear();
    if (const Json *a = gArr(r, "results"))
        for (const Json &x : a->arr) {
            if (x.tdType() != "inlineQueryResultAnimation") continue;
            GifResult res;
            res.id = gStr(x, "id");
            res.title = gStr(x, "title");
            if (const Json *an = x.find("animation")) res.animation = parseAnimation(*an);
            if (!res.id.empty()) g.results.push_back(res);
        }
}
int64_t botUserIdFromChat(const Json &chat) {
    const Json *t = chat.find("type");
    if (!t || t->tdType() != "chatTypePrivate") return 0;
    return gInt(*t, "user_id");
}
bool isSavedGif(const std::vector<Animation> &saved, int32_t fileId) {
    for (const Animation &a : saved)
        if (a.fileId == fileId) return true;
    return false;
}

// ------------------------------------------------------------ requests
Json installedSetsRequest(bool customEmoji) {
    Json r = obj("getInstalledStickerSets");
    r.set("sticker_type", stickerType(customEmoji));
    return r;
}
Json setRequest(int64_t setId) {
    Json r = obj("getStickerSet");
    r.set("set_id", Json::makeInt(setId));
    return r;
}
Json searchSetByNameRequest(const std::string &name) {
    Json r = obj("searchStickerSet");
    r.set("name", Json::makeStr(name));
    r.set("ignore_cache", Json::makeBool(false));
    return r;
}
Json trendingRequest(int offset, int limit) {
    Json r = obj("getTrendingStickerSets");
    r.set("sticker_type", stickerType(false));
    r.set("offset", Json::makeInt(offset));
    r.set("limit", Json::makeInt(limit));
    return r;
}
Json searchStickersRequest(const std::string &query, int limit) {
    Json r = obj("searchStickers");
    r.set("sticker_type", stickerType(false));
    // An emoji query searches by emoji; words go to the keyword search.
    bool ascii = std::all_of(query.begin(), query.end(),
                             [](char c) { return (unsigned char)c < 0x80; });
    r.set("emojis", Json::makeStr(ascii ? "" : query));
    r.set("query", Json::makeStr(ascii ? query : ""));
    Json langs = Json::makeArr();
    langs.push(Json::makeStr("en"));
    r.set("input_language_codes", langs);
    r.set("offset", Json::makeInt(0));
    r.set("limit", Json::makeInt(limit));
    return r;
}
Json searchSetsRequest(const std::string &query) {
    Json r = obj("searchStickerSets");
    r.set("sticker_type", stickerType(false));
    r.set("query", Json::makeStr(query));
    return r;
}
Json changeSetRequest(int64_t setId, bool installed, bool archived) {
    Json r = obj("changeStickerSet");
    r.set("set_id", Json::makeInt(setId));
    r.set("is_installed", Json::makeBool(installed));
    r.set("is_archived", Json::makeBool(archived));
    return r;
}
Json recentRequest() {
    Json r = obj("getRecentStickers");
    r.set("is_attached", Json::makeBool(false));
    return r;
}
Json addRecentRequest(int32_t fileId) {
    Json r = obj("addRecentSticker");
    r.set("is_attached", Json::makeBool(false));
    r.set("sticker", inputFileId(fileId));
    return r;
}
Json favouritesRequest() { return obj("getFavoriteStickers"); }
Json favouriteRequest(int32_t fileId, bool add) {
    Json r = obj(add ? "addFavoriteSticker" : "removeFavoriteSticker");
    r.set("sticker", inputFileId(fileId));
    return r;
}
Json sendStickerRequest(int64_t chatId, const Sticker &s, int64_t reply) {
    Json in = obj("inputSticker");
    in.set("sticker", inputFileId(s.fileId));
    in.set("thumbnail", Json());
    in.set("width", Json::makeInt(s.width));
    in.set("height", Json::makeInt(s.height));
    Json content = obj("inputMessageSticker");
    content.set("sticker", in);
    content.set("emoji", Json::makeStr(s.emoji));
    return sendMessage(chatId, reply, content);
}
Json searchEmojisRequest(const std::string &text) {
    Json r = obj("searchEmojis");
    r.set("text", Json::makeStr(text));
    Json langs = Json::makeArr();
    langs.push(Json::makeStr("en"));
    r.set("input_language_codes", langs);
    return r;
}
Json customEmojiRequest(const std::vector<int64_t> &ids) {
    Json r = obj("getCustomEmojiStickers");
    Json a = Json::makeArr();
    for (int64_t id : ids) a.push(Json::makeInt(id));
    r.set("custom_emoji_ids", a);
    return r;
}
Json savedAnimationsRequest() { return obj("getSavedAnimations"); }
Json savedAnimationRequest(int32_t fileId, bool add) {
    Json r = obj(add ? "addSavedAnimation" : "removeSavedAnimation");
    r.set("animation", inputFileId(fileId));
    return r;
}
Json sendAnimationRequest(int64_t chatId, const Animation &a, int64_t reply) {
    Json in = obj("inputAnimation");
    in.set("animation", inputFileId(a.fileId));
    in.set("thumbnail", Json());
    in.set("added_sticker_file_ids", Json::makeArr());
    in.set("duration", Json::makeInt(a.duration));
    in.set("width", Json::makeInt(a.width));
    in.set("height", Json::makeInt(a.height));
    Json content = obj("inputMessageAnimation");
    content.set("animation", in);
    Json cap = obj("formattedText");
    cap.set("text", Json::makeStr(""));
    cap.set("entities", Json::makeArr());
    content.set("caption", cap);
    content.set("show_caption_above_media", Json::makeBool(false));
    content.set("has_spoiler", Json::makeBool(false));
    return sendMessage(chatId, reply, content);
}
Json resolveBotRequest(const std::string &username) {
    Json r = obj("searchPublicChat");
    r.set("username", Json::makeStr(username));
    return r;
}
Json gifQueryRequest(int64_t botUserId, int64_t chatId, const std::string &query,
                     const std::string &offset) {
    Json r = obj("getInlineQueryResults");
    r.set("bot_user_id", Json::makeInt(botUserId));
    r.set("chat_id", Json::makeInt(chatId));
    r.set("user_location", Json());
    r.set("query", Json::makeStr(query));
    r.set("offset", Json::makeStr(offset));
    return r;
}
Json sendGifResultRequest(int64_t chatId, int64_t queryId, const std::string &resultId,
                          int64_t reply) {
    Json r = obj("sendInlineQueryResultMessage");
    r.set("chat_id", Json::makeInt(chatId));
    r.set("topic_id", Json());
    r.set("reply_to", replyTo(reply));
    r.set("options", Json());
    r.set("query_id", Json::makeInt(queryId));
    r.set("result_id", Json::makeStr(resultId));
    // The @gif bot's name is hidden, as Telegram apps do for GIF search.
    r.set("hide_via_bot", Json::makeBool(true));
    return r;
}
Json downloadRequest(int32_t fileId, int priority) {
    Json r = obj("downloadFile");
    r.set("file_id", Json::makeInt(fileId));
    r.set("priority", Json::makeInt(priority));
    r.set("offset", Json::makeInt(0));
    r.set("limit", Json::makeInt(0));
    r.set("synchronous", Json::makeBool(false));
    return r;
}

// ------------------------------------------------------------ picker
const char *tabLabel(Tab t) {
    switch (t) {
        case Tab::Emoji: return "Emoji";
        case Tab::Stickers: return "Stickers";
        case Tab::Gifs: return "GIFs";
    }
    return "";
}

std::vector<StickerSection> stickerSections(const Store &s, const std::string &query) {
    std::vector<StickerSection> out;
    if (!query.empty()) {
        StickerSection found;
        found.kind = Section::Recent;
        found.title = "Stickers";
        // Server results only for this query (stale ones are dropped).
        const bool fresh = s.searchQuery == query;
        if (fresh) found.stickers = resolve(s, s.searchStickers);
        // Offline / before the answer: stickers whose emoji matches.
        if (found.stickers.empty() && !fresh)
            for (const auto &kv : s.byFile)
                if (!kv.second.emoji.empty() && kv.second.emoji == query &&
                    kv.second.customEmojiId == 0)
                    found.stickers.push_back(&kv.second);
        if (!found.stickers.empty()) out.push_back(found);
        std::vector<int64_t> setIds = fresh ? s.searchSets : std::vector<int64_t>{};
        for (const Set *set : installedSets(s, query))
            if (std::find(setIds.begin(), setIds.end(), set->id) == setIds.end())
                setIds.push_back(set->id);
        for (int64_t id : setIds) {
            auto it = s.sets.find(id);
            if (it == s.sets.end()) continue;
            StickerSection sec;
            sec.kind = Section::Set;
            sec.setId = id;
            sec.title = it->second.title;
            for (const Sticker &st : it->second.full ? it->second.stickers : it->second.covers)
                sec.stickers.push_back(&st);
            out.push_back(sec);
        }
        return out;
    }
    StickerSection recent;
    recent.kind = Section::Recent;
    recent.title = "Recently used";
    recent.stickers = resolve(s, s.recent);
    if (!recent.stickers.empty()) out.push_back(recent);
    StickerSection fav;
    fav.kind = Section::Favourites;
    fav.title = "Favourites";
    fav.stickers = resolve(s, s.favourites);
    if (!fav.stickers.empty()) out.push_back(fav);
    for (const Set *set : installedSets(s, "")) {
        StickerSection sec;
        sec.kind = Section::Set;
        sec.setId = set->id;
        sec.title = set->title;
        for (const Sticker &st : set->full ? set->stickers : set->covers)
            sec.stickers.push_back(&st);
        out.push_back(sec);
    }
    return out;
}

int moveFocus(int focus, int count, int cols, int dx, int dy) {
    if (count <= 0) return -1;
    if (cols < 1) cols = 1;
    if (focus < 0) return 0;
    int f = focus + dx + dy * cols;
    if (dy != 0 && (f < 0 || f >= count)) return focus;  // no wrap vertically
    return std::max(0, std::min(count - 1, f));
}

// ------------------------------------------------------------ mock
namespace {
Sticker mockSticker(int32_t fileId, int64_t setId, const char *emoji, Format f) {
    Sticker s;
    s.id = fileId;
    s.fileId = fileId;
    s.setId = setId;
    s.emoji = emoji;
    s.format = f;
    return s;
}
}  // namespace

Store mockStore() {
    Store s;
    Set cats;
    cats.id = 7001;
    cats.title = "Pocket Cats";
    cats.name = "pocket_cats";
    cats.installed = true;
    cats.full = true;
    const char *catEmoji[] = {"😺", "😸", "😹", "😻", "😼", "😽", "🙀", "😿", "😾", "🐱", "🐈", "🐾"};
    for (int i = 0; i < 12; i++)
        cats.stickers.push_back(mockSticker(900100 + i, 7001, catEmoji[i], Format::Webp));
    cats.size = 12;
    Set anim;
    anim.id = 7002;
    anim.title = "Bouncy Shapes";
    anim.name = "bouncy_shapes";
    anim.installed = true;
    anim.full = true;
    const char *animEmoji[] = {"🎉", "🔥", "💙", "⭐", "👍", "🎈"};
    for (int i = 0; i < 6; i++)
        anim.stickers.push_back(mockSticker(900200 + i, 7002, animEmoji[i], Format::Tgs));
    anim.size = 6;
    Set hello;
    hello.id = 7003;
    hello.title = "Hello Friends";
    hello.name = "hello_friends";
    hello.installed = false;
    hello.full = true;
    const char *helloEmoji[] = {"👋", "🤗", "😊", "🙌", "☕", "🌞", "🌙", "💬"};
    for (int i = 0; i < 8; i++)
        hello.stickers.push_back(mockSticker(900300 + i, 7003, helloEmoji[i], Format::Webm));
    hello.size = 8;
    for (int i = 0; i < 4; i++) hello.covers.push_back(hello.stickers[i]);
    Set food;
    food.id = 7004;
    food.title = "Snack Time";
    food.name = "snack_time";
    food.archived = true;
    food.full = true;
    const char *foodEmoji[] = {"🍕", "🍩", "🍔", "🍟", "🍪", "🍿"};
    for (int i = 0; i < 6; i++)
        food.stickers.push_back(mockSticker(900400 + i, 7004, foodEmoji[i], Format::Webp));
    food.size = 6;
    for (int i = 0; i < 4; i++) food.covers.push_back(food.stickers[i]);
    for (Set *set : {&cats, &anim, &hello, &food})
        for (const Sticker &st : set->stickers) remember(s, st);
    s.sets[cats.id] = cats;
    s.sets[anim.id] = anim;
    s.sets[hello.id] = hello;
    s.sets[food.id] = food;
    s.installed = {7001, 7002};
    s.trending = {7003, 7004};
    s.trendingTotal = 2;
    s.trendingLoaded = true;
    s.recent = {900203, 900101, 900200, 900107};
    s.favourites = {900103, 900201};
    return s;
}

std::vector<Animation> mockSavedGifs() {
    std::vector<Animation> out;
    const char *names[] = {"cat-typing.mp4", "thumbs-up.mp4", "party.mp4", "facepalm.mp4"};
    for (int i = 0; i < 4; i++) {
        Animation a;
        a.fileId = 900500 + i;
        a.fileName = names[i];
        a.mimeType = "video/mp4";
        a.width = 320;
        a.height = i % 2 ? 240 : 180;
        a.duration = 2 + i;
        out.push_back(a);
    }
    return out;
}

std::vector<GifResult> mockGifResults(const std::string &query) {
    std::vector<GifResult> out;
    std::string q = query.empty() ? "gif" : query;
    for (int i = 0; i < 6; i++) {
        GifResult r;
        r.id = "mock-" + q + "-" + std::to_string(i);
        r.title = q + " #" + std::to_string(i + 1);
        r.animation.fileId = 900600 + i;
        r.animation.fileName = q + ".mp4";
        r.animation.mimeType = "video/mp4";
        r.animation.width = 320;
        r.animation.height = 200 + (i % 3) * 40;
        r.animation.duration = 3;
        out.push_back(r);
    }
    return out;
}

std::string mockEmojiFor(const Sticker &s) { return s.emoji.empty() ? "🙂" : s.emoji; }

std::string mockLottieJson(uint32_t rgb) {
    // Original animation written for Telim: a rounded square that turns
    // a full circle and pulses (scale 80% -> 110% -> 80%) over 2 s.
    char col[64];
    std::snprintf(col, sizeof col, "%.3f,%.3f,%.3f,1", ((rgb >> 16) & 0xFF) / 255.0,
                  ((rgb >> 8) & 0xFF) / 255.0, (rgb & 0xFF) / 255.0);
    std::string c = col;
    std::string ease = "\"i\":{\"x\":[0.4],\"y\":[1]},\"o\":{\"x\":[0.6],\"y\":[0]}";
    std::string ease3 = "\"i\":{\"x\":[0.4,0.4,0.4],\"y\":[1,1,1]},\"o\":{\"x\":[0.6,0.6,0.6],\"y\":[0,0,0]}";
    return std::string("{\"v\":\"5.5.2\",\"fr\":30,\"ip\":0,\"op\":60,\"w\":512,\"h\":512,") +
           "\"nm\":\"telim-mock\",\"ddd\":0,\"assets\":[],\"layers\":[{\"ddd\":0,\"ind\":1," +
           "\"ty\":4,\"nm\":\"shape\",\"sr\":1,\"ip\":0,\"op\":60,\"st\":0,\"bm\":0,\"ks\":{" +
           "\"o\":{\"a\":0,\"k\":100}," +
           "\"r\":{\"a\":1,\"k\":[{\"t\":0,\"s\":[0]," + ease + "},{\"t\":60,\"s\":[360]}]}," +
           "\"p\":{\"a\":0,\"k\":[256,256,0]},\"a\":{\"a\":0,\"k\":[0,0,0]}," +
           "\"s\":{\"a\":1,\"k\":[{\"t\":0,\"s\":[80,80,100]," + ease3 + "},{\"t\":30,\"s\":[110,110,100]," +
           ease3 + "},{\"t\":60,\"s\":[80,80,100]}]}}," +
           "\"shapes\":[{\"ty\":\"gr\",\"nm\":\"g\",\"it\":[" +
           "{\"ty\":\"rc\",\"nm\":\"r\",\"d\":1,\"p\":{\"a\":0,\"k\":[0,0]},\"s\":{\"a\":0,\"k\":[260,260]},\"r\":{\"a\":0,\"k\":64}}," +
           "{\"ty\":\"fl\",\"nm\":\"f\",\"c\":{\"a\":0,\"k\":[" + c + "]},\"o\":{\"a\":0,\"k\":100},\"r\":1}," +
           "{\"ty\":\"tr\",\"p\":{\"a\":0,\"k\":[0,0]},\"a\":{\"a\":0,\"k\":[0,0]},\"s\":{\"a\":0,\"k\":[100,100]}," +
           "\"r\":{\"a\":0,\"k\":0},\"o\":{\"a\":0,\"k\":100}}]}]}]}";
}

}  // namespace telim::stickers
