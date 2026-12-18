// Telim — settings fill-in (batch 9): pure helpers + frame routing.
// Fresh code (see settings_extra.h).

#include "ui/settings_extra.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "apiwrap/api_wrap.h"
#include "tdlib_client.h"

namespace telim::settingsx {

namespace {

Json obj(const char *type) {
    Json j = Json::makeObj();
    j.set("@type", Json::makeStr(type));
    return j;
}
int64_t num(const Json &j, const char *k, int64_t fb = 0) {
    const Json *v = j.find(k);
    return v ? v->asInt(fb) : fb;
}
std::string text(const Json &j, const char *k) {
    const Json *v = j.find(k);
    return v ? v->asString() : std::string();
}
bool flag(const Json &j, const char *k, bool fb = false) {
    const Json *v = j.find(k);
    if (!v) return fb;
    if (v->type == Json::Type::Bool) return v->boolean;
    return v->asInt(fb ? 1 : 0) != 0;
}
Json idArray(const std::vector<int64_t> &ids) {
    Json a = Json::makeArr();
    for (int64_t id : ids) a.push(Json::makeInt(id));
    return a;
}
std::vector<int64_t> readIds(const Json &j, const char *k) {
    std::vector<int64_t> out;
    const Json *a = j.find(k);
    if (a && a->isArray())
        for (const Json &v : a->arr) out.push_back(v.asInt());
    return out;
}
std::string urlDecode(const std::string &s) {
    std::string out;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '%' && i + 2 < s.size()) {
            char hex[3] = {s[i + 1], s[i + 2], 0};
            out += (char)std::strtol(hex, nullptr, 16);
            i += 2;
        } else if (s[i] == '+') {
            out += ' ';
        } else {
            out += s[i];
        }
    }
    return out;
}
Json parseJsonOrNull(const std::string &s) {
    Json j;
    if (!JsonParser(s).parse(j)) return Json();
    return j;
}
size_t utf8Length(const std::string &s) {
    size_t n = 0;
    for (unsigned char c : s)
        if ((c & 0xC0) != 0x80) n++;
    return n;
}

}  // namespace

// ---------------------------------------------------------------- storage
std::string fileTypeLabel(const std::string &t) {
    static const std::pair<const char *, const char *> kLabels[] = {
        {"fileTypePhoto", "Photos"},
        {"fileTypeVideo", "Videos"},
        {"fileTypeDocument", "Files"},
        {"fileTypeAudio", "Music"},
        {"fileTypeVoiceNote", "Voice messages"},
        {"fileTypeVideoNote", "Video messages"},
        {"fileTypeAnimation", "GIFs"},
        {"fileTypeSticker", "Stickers"},
        {"fileTypeThumbnail", "Thumbnails"},
        {"fileTypeProfilePhoto", "Profile photos"},
        {"fileTypeWallpaper", "Backgrounds"},
        {"fileTypeSecret", "Secret chat files"},
        {"fileTypeSecretThumbnail", "Secret chat thumbnails"},
        {"fileTypeSecure", "Passport files"},
        {"fileTypeNotificationSound", "Notification sounds"},
        {"fileTypePhotoStory", "Story photos"},
        {"fileTypeVideoStory", "Story videos"},
        {"fileTypeSelfDestructingPhoto", "Self-destructing photos"},
        {"fileTypeSelfDestructingVideo", "Self-destructing videos"},
        {"fileTypeSelfDestructingVideoNote", "Self-destructing video messages"},
        {"fileTypeSelfDestructingVoiceNote", "Self-destructing voice messages"},
    };
    for (const auto &kv : kLabels)
        if (t == kv.first) return kv.second;
    return "Other";
}

std::string formatBytes(int64_t b) {
    char buf[32];
    if (b < 1024) {
        std::snprintf(buf, sizeof buf, "%lld B", (long long)b);
    } else if (b < 1024 * 1024) {
        std::snprintf(buf, sizeof buf, "%.1f KB", b / 1024.0);
    } else if (b < 1024LL * 1024 * 1024) {
        std::snprintf(buf, sizeof buf, "%.1f MB", b / (1024.0 * 1024));
    } else {
        std::snprintf(buf, sizeof buf, "%.2f GB", b / (1024.0 * 1024 * 1024));
    }
    return buf;
}

bool parseStorageStats(const Json &j, StorageStats &out) {
    if (j.tdType() != "storageStatistics") return false;
    out = StorageStats{};
    out.loaded = true;
    out.size = num(j, "size");
    out.count = (int)num(j, "count");
    std::map<std::string, StorageByType> totals;
    if (const Json *chats = j.find("by_chat"); chats && chats->isArray()) {
        for (const Json &c : chats->arr) {
            StorageByChat bc;
            bc.chatId = num(c, "chat_id");
            bc.size = num(c, "size");
            bc.count = (int)num(c, "count");
            if (const Json *types = c.find("by_file_type");
                types && types->isArray()) {
                for (const Json &t : types->arr) {
                    StorageByType bt;
                    const Json *ft = t.find("file_type");
                    bt.type = ft ? ft->tdType() : "";
                    bt.size = num(t, "size");
                    bt.count = (int)num(t, "count");
                    bc.types.push_back(bt);
                    StorageByType &tot = totals[bt.type];
                    tot.type = bt.type;
                    tot.size += bt.size;
                    tot.count += bt.count;
                }
            }
            out.chats.push_back(bc);
        }
    }
    for (auto &kv : totals) out.totals.push_back(kv.second);
    std::sort(out.totals.begin(), out.totals.end(),
              [](const StorageByType &a, const StorageByType &b) {
                  return a.size > b.size;
              });
    std::sort(out.chats.begin(), out.chats.end(),
              [](const StorageByChat &a, const StorageByChat &b) {
                  return a.size > b.size;
              });
    return true;
}

bool parseStorageFast(const Json &j, StorageFast &out) {
    if (j.tdType() != "storageStatisticsFast") return false;
    out.loaded = true;
    out.filesSize = num(j, "files_size");
    out.fileCount = (int)num(j, "file_count");
    out.databaseSize = num(j, "database_size");
    out.languagePackSize = num(j, "language_pack_database_size");
    out.logSize = num(j, "log_size");
    return true;
}

Json storageStatsRequest(int chatLimit) {
    Json r = obj("getStorageStatistics");
    r.set("chat_limit", Json::makeInt(chatLimit));
    return r;
}

Json storageFastRequest() { return obj("getStorageStatisticsFast"); }

Json clearCacheRequest(const std::vector<std::string> &fileTypes,
                       const std::vector<int64_t> &chatIds) {
    Json r = obj("optimizeStorage");
    r.set("size", Json::makeInt(0));
    r.set("ttl", Json::makeInt(0));
    r.set("count", Json::makeInt(0));
    r.set("immunity_delay", Json::makeInt(0));
    Json types = Json::makeArr();
    for (const std::string &t : fileTypes) types.push(obj(t.c_str()));
    r.set("file_types", types);
    r.set("chat_ids", idArray(chatIds));
    r.set("exclude_chat_ids", Json::makeArr());
    r.set("return_deleted_file_statistics", Json::makeBool(true));
    r.set("chat_limit", Json::makeInt(20));
    return r;
}

Json keepMediaRequest(int days, int64_t maxBytes) {
    Json r = obj("optimizeStorage");
    r.set("size", Json::makeInt(maxBytes > 0 ? maxBytes : -1));
    r.set("ttl", Json::makeInt(days > 0 ? (int64_t)days * 86400 : -1));
    r.set("count", Json::makeInt(-1));
    r.set("immunity_delay", Json::makeInt(-1));
    r.set("file_types", Json::makeArr());
    r.set("chat_ids", Json::makeArr());
    r.set("exclude_chat_ids", Json::makeArr());
    r.set("return_deleted_file_statistics", Json::makeBool(false));
    r.set("chat_limit", Json::makeInt(0));
    return r;
}

// ---------------------------------------------------------- auto-download
bool parseAutoDl(const Json &j, AutoDl &a) {
    if (j.tdType() != "autoDownloadSettings") return false;
    a.enabled = flag(j, "is_auto_download_enabled", true);
    a.maxPhoto = num(j, "max_photo_file_size");
    a.maxVideo = num(j, "max_video_file_size");
    a.maxOther = num(j, "max_other_file_size");
    a.videoUploadBitrate = (int32_t)num(j, "video_upload_bitrate");
    a.preloadLargeVideos = flag(j, "preload_large_videos");
    a.preloadNextAudio = flag(j, "preload_next_audio");
    a.preloadStories = flag(j, "preload_stories");
    a.lessDataForCalls = flag(j, "use_less_data_for_calls");
    return true;
}

bool parseAutoDlPresets(const Json &j, AutoDl presets[3]) {
    if (j.tdType() != "autoDownloadSettingsPresets") return false;
    const char *keys[] = {"low", "medium", "high"};
    for (int i = 0; i < 3; i++) {
        const Json *p = j.find(keys[i]);
        if (!p || !parseAutoDl(*p, presets[i])) return false;
    }
    return true;
}

Json autoDlJson(const AutoDl &a) {
    Json j = obj("autoDownloadSettings");
    j.set("is_auto_download_enabled", Json::makeBool(a.enabled));
    j.set("max_photo_file_size", Json::makeInt(a.maxPhoto));
    j.set("max_video_file_size", Json::makeInt(a.maxVideo));
    j.set("max_other_file_size", Json::makeInt(a.maxOther));
    j.set("video_upload_bitrate", Json::makeInt(a.videoUploadBitrate));
    j.set("preload_large_videos", Json::makeBool(a.preloadLargeVideos));
    j.set("preload_next_audio", Json::makeBool(a.preloadNextAudio));
    j.set("preload_stories", Json::makeBool(a.preloadStories));
    j.set("use_less_data_for_calls", Json::makeBool(a.lessDataForCalls));
    return j;
}

Json autoDlPresetsRequest() { return obj("getAutoDownloadSettingsPresets"); }

const char *networkType(int n) {
    switch (n) {
        case 1: return "networkTypeMobile";
        case 2: return "networkTypeMobileRoaming";
        case 3: return "networkTypeOther";
        default: return "networkTypeWiFi";
    }
}

const char *networkLabel(int n) {
    switch (n) {
        case 1: return "Mobile data";
        case 2: return "Roaming";
        case 3: return "Other networks";
        default: return "Wi-Fi";
    }
}

Json setAutoDlRequest(const AutoDl &a, int network) {
    Json r = obj("setAutoDownloadSettings");
    r.set("settings", autoDlJson(a));
    r.set("type", obj(networkType(network)));
    return r;
}

int matchPreset(const AutoDl &a, const AutoDl presets[3]) {
    for (int i = 0; i < 3; i++) {
        const AutoDl &p = presets[i];
        if (a.enabled == p.enabled && a.maxPhoto == p.maxPhoto &&
            a.maxVideo == p.maxVideo && a.maxOther == p.maxOther &&
            a.preloadLargeVideos == p.preloadLargeVideos &&
            a.preloadNextAudio == p.preloadNextAudio &&
            a.preloadStories == p.preloadStories)
            return i;
    }
    return -1;
}

// ---------------------------------------------------------------- proxy
bool parseProxy(const Json &j, Proxy &p) {
    if (j.tdType() != "addedProxy") return false;
    p = Proxy{};
    p.id = (int32_t)num(j, "id");
    p.enabled = flag(j, "is_enabled");
    p.lastUsed = (int32_t)num(j, "last_used_date");
    p.comment = text(j, "comment");
    const Json *px = j.find("proxy");
    if (!px) return false;
    p.server = text(*px, "server");
    p.port = (int32_t)num(*px, "port");
    const Json *type = px->find("type");
    std::string t = type ? type->tdType() : "";
    if (t == "proxyTypeSocks5") {
        p.kind = Proxy::Kind::Socks5;
        p.username = text(*type, "username");
        p.password = text(*type, "password");
    } else if (t == "proxyTypeHttp") {
        p.kind = Proxy::Kind::Http;
        p.username = text(*type, "username");
        p.password = text(*type, "password");
    } else if (t == "proxyTypeMtproto") {
        p.kind = Proxy::Kind::Mtproto;
        p.secret = text(*type, "secret");
    } else {
        return false;  // proxyTypeWeb etc.: not editable here
    }
    return true;
}

bool parseProxies(const Json &j, std::vector<Proxy> &out) {
    if (j.tdType() != "addedProxies") return false;
    out.clear();
    if (const Json *a = j.find("proxies"); a && a->isArray()) {
        for (const Json &v : a->arr) {
            Proxy p;
            if (parseProxy(v, p)) out.push_back(p);
        }
    }
    return true;
}

std::string validateProxy(const Proxy &p) {
    if (p.server.empty()) return "Enter the server address.";
    for (char c : p.server)
        if (c == ' ' || c == '/' || c == '?') return "The server address is not valid.";
    if (p.port <= 0 || p.port > 65535) return "The port must be 1–65535.";
    if (p.kind == Proxy::Kind::Mtproto) {
        if (p.secret.size() < 32) return "Enter the proxy secret (hex or base64).";
    }
    return "";
}

bool parseProxyLink(const std::string &url, Proxy &out) {
    std::string u = url;
    Proxy::Kind kind;
    std::string q;
    auto after = [&](const char *prefix) -> bool {
        if (u.rfind(prefix, 0) == 0) {
            q = u.substr(std::strlen(prefix));
            return true;
        }
        return false;
    };
    if (after("tg://proxy?") || after("https://t.me/proxy?") ||
        after("t.me/proxy?")) {
        kind = Proxy::Kind::Mtproto;
    } else if (after("tg://socks?") || after("https://t.me/socks?") ||
               after("t.me/socks?")) {
        kind = Proxy::Kind::Socks5;
    } else {
        return false;
    }
    Proxy p;
    p.kind = kind;
    size_t start = 0;
    while (start < q.size()) {
        size_t amp = q.find('&', start);
        std::string kv = q.substr(start, amp == std::string::npos ? std::string::npos
                                                                  : amp - start);
        size_t eq = kv.find('=');
        if (eq != std::string::npos) {
            std::string k = kv.substr(0, eq), v = urlDecode(kv.substr(eq + 1));
            if (k == "server") p.server = v;
            else if (k == "port") p.port = std::atoi(v.c_str());
            else if (k == "secret") p.secret = v;
            else if (k == "user") p.username = v;
            else if (k == "pass") p.password = v;
        }
        if (amp == std::string::npos) break;
        start = amp + 1;
    }
    if (p.server.empty() || p.port <= 0) return false;
    out = p;
    return true;
}

Json proxyJson(const Proxy &p) {
    Json j = obj("proxy");
    j.set("server", Json::makeStr(p.server));
    j.set("port", Json::makeInt(p.port));
    Json type;
    if (p.kind == Proxy::Kind::Mtproto) {
        type = obj("proxyTypeMtproto");
        type.set("secret", Json::makeStr(p.secret));
    } else if (p.kind == Proxy::Kind::Http) {
        type = obj("proxyTypeHttp");
        type.set("username", Json::makeStr(p.username));
        type.set("password", Json::makeStr(p.password));
        type.set("http_only", Json::makeBool(false));
    } else {
        type = obj("proxyTypeSocks5");
        type.set("username", Json::makeStr(p.username));
        type.set("password", Json::makeStr(p.password));
    }
    j.set("type", type);
    return j;
}

Json getProxiesRequest() { return obj("getProxies"); }

Json addProxyRequest(const Proxy &p, bool enable) {
    Json r = obj("addProxy");
    r.set("proxy", proxyJson(p));
    r.set("enable", Json::makeBool(enable));
    r.set("comment", Json::makeStr(p.comment));
    return r;
}

Json editProxyRequest(const Proxy &p, bool enable) {
    Json r = obj("editProxy");
    r.set("proxy_id", Json::makeInt(p.id));
    r.set("proxy", proxyJson(p));
    r.set("enable", Json::makeBool(enable));
    r.set("comment", Json::makeStr(p.comment));
    return r;
}

Json enableProxyRequest(int32_t id) {
    Json r = obj("enableProxy");
    r.set("proxy_id", Json::makeInt(id));
    return r;
}

Json disableProxyRequest() { return obj("disableProxy"); }

Json removeProxyRequest(int32_t id) {
    Json r = obj("removeProxy");
    r.set("proxy_id", Json::makeInt(id));
    return r;
}

Json pingProxyRequest(const Proxy &p) {
    Json r = obj("pingProxy");
    r.set("proxy", proxyJson(p));
    return r;
}

std::string proxyTitle(const Proxy &p) {
    const char *k = p.kind == Proxy::Kind::Mtproto ? "MTProto"
                    : p.kind == Proxy::Kind::Socks5 ? "SOCKS5"
                                                    : "HTTP";
    return p.server + ":" + std::to_string(p.port) + "  ·  " + k;
}

// ---------------------------------------------------------------- folders
FolderDraft draftFromFolder(const data::ChatFolder &f) {
    FolderDraft d;
    d.id = f.id;
    d.name = f.name;
    d.icon = f.iconEmoji;
    d.colorId = f.colorId;
    d.shareable = f.isShareable;
    d.includeContacts = f.includeContacts;
    d.includeNonContacts = f.includeNonContacts;
    d.includeGroups = f.includeGroups;
    d.includeChannels = f.includeChannels;
    d.includeBots = f.includeBots;
    d.excludeMuted = f.excludeMuted;
    d.excludeRead = f.excludeRead;
    d.excludeArchived = f.excludeArchived;
    d.pinned = f.pinnedChatIds;
    d.included = f.includedChatIds;
    d.excluded = f.excludedChatIds;
    return d;
}

bool parseFolderJson(const Json &j, FolderDraft &d) {
    if (j.tdType() != "chatFolder") return false;
    d = FolderDraft{};
    if (const Json *n = j.find("name")) {
        if (const Json *t = n->find("text")) d.name = text(*t, "text");
    }
    if (const Json *ic = j.find("icon")) d.icon = text(*ic, "name");
    d.colorId = (int32_t)num(j, "color_id", -1);
    d.shareable = flag(j, "is_shareable");
    d.pinned = readIds(j, "pinned_chat_ids");
    d.included = readIds(j, "included_chat_ids");
    d.excluded = readIds(j, "excluded_chat_ids");
    d.excludeMuted = flag(j, "exclude_muted");
    d.excludeRead = flag(j, "exclude_read");
    d.excludeArchived = flag(j, "exclude_archived");
    d.includeContacts = flag(j, "include_contacts");
    d.includeNonContacts = flag(j, "include_non_contacts");
    d.includeBots = flag(j, "include_bots");
    d.includeGroups = flag(j, "include_groups");
    d.includeChannels = flag(j, "include_channels");
    return true;
}

Json folderJson(const FolderDraft &d) {
    Json f = obj("chatFolder");
    Json name = obj("chatFolderName");
    Json ft = obj("formattedText");
    ft.set("text", Json::makeStr(d.name));
    ft.set("entities", Json::makeArr());
    name.set("text", ft);
    name.set("animate_custom_emoji", Json::makeBool(false));
    f.set("name", name);
    Json icon = obj("chatFolderIcon");
    icon.set("name", Json::makeStr(d.icon));
    f.set("icon", icon);
    f.set("color_id", Json::makeInt(d.colorId));
    f.set("is_shareable", Json::makeBool(d.shareable));
    f.set("pinned_chat_ids", idArray(d.pinned));
    f.set("included_chat_ids", idArray(d.included));
    f.set("excluded_chat_ids", idArray(d.excluded));
    f.set("exclude_muted", Json::makeBool(d.excludeMuted));
    f.set("exclude_read", Json::makeBool(d.excludeRead));
    f.set("exclude_archived", Json::makeBool(d.excludeArchived));
    f.set("include_contacts", Json::makeBool(d.includeContacts));
    f.set("include_non_contacts", Json::makeBool(d.includeNonContacts));
    f.set("include_bots", Json::makeBool(d.includeBots));
    f.set("include_groups", Json::makeBool(d.includeGroups));
    f.set("include_channels", Json::makeBool(d.includeChannels));
    return f;
}

std::string validateFolder(const FolderDraft &d) {
    size_t len = utf8Length(d.name);
    if (len == 0) return "Enter a folder name.";
    if (len > 12) return "Folder names can be up to 12 characters.";
    bool any = !d.included.empty() || !d.pinned.empty() || d.includeContacts ||
               d.includeNonContacts || d.includeGroups || d.includeChannels ||
               d.includeBots;
    if (!any) return "Add at least one chat or chat type.";
    return "";
}

Json createFolderRequest(const FolderDraft &d) {
    Json r = obj("createChatFolder");
    r.set("folder", folderJson(d));
    return r;
}

Json editFolderRequest(const FolderDraft &d) {
    Json r = obj("editChatFolder");
    r.set("chat_folder_id", Json::makeInt(d.id));
    r.set("folder", folderJson(d));
    return r;
}

Json deleteFolderRequest(int32_t id) {
    Json r = obj("deleteChatFolder");
    r.set("chat_folder_id", Json::makeInt(id));
    r.set("leave_chat_ids", Json::makeArr());
    return r;
}

Json reorderFoldersRequest(const std::vector<int32_t> &ids, int32_t mainPos) {
    Json r = obj("reorderChatFolders");
    Json a = Json::makeArr();
    for (int32_t id : ids) a.push(Json::makeInt(id));
    r.set("chat_folder_ids", a);
    r.set("main_chat_list_position", Json::makeInt(mainPos));
    return r;
}

Json recommendedFoldersRequest() { return obj("getRecommendedChatFolders"); }

Json folderLinksRequest(int32_t id) {
    Json r = obj("getChatFolderInviteLinks");
    r.set("chat_folder_id", Json::makeInt(id));
    return r;
}

Json createFolderLinkRequest(int32_t id, const std::string &name,
                             const std::vector<int64_t> &chatIds) {
    Json r = obj("createChatFolderInviteLink");
    r.set("chat_folder_id", Json::makeInt(id));
    r.set("name", Json::makeStr(name));
    r.set("chat_ids", idArray(chatIds));
    return r;
}

Json deleteFolderLinkRequest(int32_t id, const std::string &link) {
    Json r = obj("deleteChatFolderInviteLink");
    r.set("chat_folder_id", Json::makeInt(id));
    r.set("invite_link", Json::makeStr(link));
    return r;
}

bool parseRecommended(const Json &j, std::vector<Recommended> &out) {
    if (j.tdType() != "recommendedChatFolders") return false;
    out.clear();
    if (const Json *a = j.find("chat_folders"); a && a->isArray()) {
        for (const Json &v : a->arr) {
            Recommended r;
            const Json *f = v.find("folder");
            if (!f || !parseFolderJson(*f, r.folder)) continue;
            r.description = text(v, "description");
            out.push_back(r);
        }
    }
    return true;
}

bool parseFolderLinks(const Json &j, std::vector<FolderLink> &out) {
    if (j.tdType() != "chatFolderInviteLinks") return false;
    out.clear();
    if (const Json *a = j.find("invite_links"); a && a->isArray()) {
        for (const Json &v : a->arr) {
            FolderLink l;
            l.link = text(v, "invite_link");
            l.name = text(v, "name");
            l.chatIds = readIds(v, "chat_ids");
            out.push_back(l);
        }
    }
    return true;
}

bool moveFolder(std::vector<int32_t> &order, size_t index, int delta) {
    if (index >= order.size()) return false;
    long target = (long)index + delta;
    if (target < 0 || target >= (long)order.size()) return false;
    std::swap(order[index], order[(size_t)target]);
    return true;
}

bool parseFolderOrder(const Json &u, std::vector<int32_t> &order,
                      int32_t &mainPos) {
    if (u.tdType() != "updateChatFolders") return false;
    order.clear();
    if (const Json *a = u.find("chat_folders"); a && a->isArray())
        for (const Json &v : a->arr) order.push_back((int32_t)num(v, "id"));
    mainPos = (int32_t)num(u, "main_chat_list_position");
    return true;
}

// ---------------------------------------------------------------- appearance
namespace {
void readFill(const Json &fill, std::vector<uint32_t> &colors) {
    std::string t = fill.tdType();
    if (t == "backgroundFillSolid") {
        colors.push_back((uint32_t)num(fill, "color") & 0xFFFFFF);
    } else if (t == "backgroundFillGradient") {
        colors.push_back((uint32_t)num(fill, "top_color") & 0xFFFFFF);
        colors.push_back((uint32_t)num(fill, "bottom_color") & 0xFFFFFF);
    } else if (t == "backgroundFillFreeformGradient") {
        if (const Json *a = fill.find("colors"); a && a->isArray())
            for (const Json &c : a->arr)
                colors.push_back((uint32_t)c.asInt() & 0xFFFFFF);
    }
}
}  // namespace

bool parseBackgrounds(const Json &j, std::vector<Background> &out) {
    if (j.tdType() != "backgrounds") return false;
    out.clear();
    if (const Json *a = j.find("backgrounds"); a && a->isArray()) {
        for (const Json &v : a->arr) {
            Background b;
            b.id = num(v, "id");
            b.name = text(v, "name");
            b.isDark = flag(v, "is_dark");
            b.isDefault = flag(v, "is_default");
            if (const Json *type = v.find("type")) {
                b.type = *type;
                std::string t = type->tdType();
                if (t == "backgroundTypeFill") b.kind = "fill";
                else if (t == "backgroundTypePattern") b.kind = "pattern";
                else if (t == "backgroundTypeWallpaper") b.kind = "wallpaper";
                else b.kind = "theme";
                if (const Json *fill = type->find("fill")) readFill(*fill, b.colors);
            }
            out.push_back(b);
        }
    }
    return true;
}

Json installedBackgroundsRequest(bool forDark) {
    Json r = obj("getInstalledBackgrounds");
    r.set("for_dark_theme", Json::makeBool(forDark));
    return r;
}

Json setDefaultBackgroundRequest(const Background &b, bool forDark) {
    Json r = obj("setDefaultBackground");
    Json in = obj("inputBackgroundRemote");
    in.set("background_id", Json::makeInt(b.id));
    r.set("background", in);
    r.set("type", b.type);
    r.set("for_dark_theme", Json::makeBool(forDark));
    return r;
}

Json setFillBackgroundRequest(uint32_t top, uint32_t bottom, bool forDark) {
    Json r = obj("setDefaultBackground");
    r.set("background", Json());
    Json type = obj("backgroundTypeFill");
    Json fill;
    if (top == bottom) {
        fill = obj("backgroundFillSolid");
        fill.set("color", Json::makeInt(top & 0xFFFFFF));
    } else {
        fill = obj("backgroundFillGradient");
        fill.set("top_color", Json::makeInt(top & 0xFFFFFF));
        fill.set("bottom_color", Json::makeInt(bottom & 0xFFFFFF));
        fill.set("rotation_angle", Json::makeInt(0));
    }
    type.set("fill", fill);
    r.set("type", type);
    r.set("for_dark_theme", Json::makeBool(forDark));
    return r;
}

bool parseHexColor(const std::string &hex, uint32_t &out) {
    std::string h = hex;
    if (!h.empty() && h[0] == '#') h = h.substr(1);
    if (h.size() != 6) return false;
    for (char c : h)
        if (!std::isxdigit((unsigned char)c)) return false;
    out = (uint32_t)std::strtoul(h.c_str(), nullptr, 16);
    return true;
}

std::string hexColor(uint32_t rgb) {
    char buf[8];
    std::snprintf(buf, sizeof buf, "%06X", (unsigned)(rgb & 0xFFFFFF));
    return buf;
}

ChatBg parseChatBg(const std::string &v) {
    ChatBg bg;
    uint32_t a = 0, b = 0;
    if (v.rfind("solid:", 0) == 0 && parseHexColor(v.substr(6), a)) {
        bg.kind = ChatBg::Kind::Solid;
        bg.top = bg.bottom = a;
    } else if (v.rfind("gradient:", 0) == 0 && v.size() >= 22 &&
               parseHexColor(v.substr(9, 6), a) &&
               parseHexColor(v.substr(16, 6), b)) {
        bg.kind = ChatBg::Kind::Gradient;
        bg.top = a;
        bg.bottom = b;
    } else if (v.rfind("cloud:", 0) == 0) {
        size_t c = v.find(':', 6);
        if (c != std::string::npos) return parseChatBg(v.substr(c + 1));
    }
    return bg;
}

std::string chatBgValue(const ChatBg &bg) {
    if (bg.kind == ChatBg::Kind::Solid) return "solid:" + hexColor(bg.top);
    if (bg.kind == ChatBg::Kind::Gradient)
        return "gradient:" + hexColor(bg.top) + ":" + hexColor(bg.bottom);
    return "";
}

std::string chatBgForBackground(const Background &b) {
    ChatBg bg;
    if (b.colors.size() == 1) {
        bg.kind = ChatBg::Kind::Solid;
        bg.top = bg.bottom = b.colors[0];
    } else if (b.colors.size() >= 2) {
        bg.kind = ChatBg::Kind::Gradient;
        bg.top = b.colors.front();
        bg.bottom = b.colors.back();
    }
    std::string fill = chatBgValue(bg);
    return "cloud:" + std::to_string(b.id) + ":" + fill;
}

std::vector<uint8_t> gradientPixels(uint32_t top, uint32_t bottom, int w,
                                    int h) {
    if (w <= 0 || h <= 0) return {};
    std::vector<uint8_t> px((size_t)w * h * 4);
    for (int y = 0; y < h; y++) {
        double t = h > 1 ? (double)y / (h - 1) : 0;
        uint8_t rgb[3];
        for (int c = 0; c < 3; c++) {
            int shift = 16 - 8 * c;
            double a = (top >> shift) & 0xFF, b = (bottom >> shift) & 0xFF;
            rgb[c] = (uint8_t)(a + (b - a) * t + 0.5);
        }
        for (int x = 0; x < w; x++) {
            uint8_t *p = &px[((size_t)y * w + x) * 4];
            p[0] = rgb[0];
            p[1] = rgb[1];
            p[2] = rgb[2];
            p[3] = 255;
        }
    }
    return px;
}

bool systemPrefersDark(int portalValue, const char *gtkTheme) {
    if (portalValue == 1) return true;
    if (portalValue == 2) return false;
    if (gtkTheme && *gtkTheme) {
        std::string g = gtkTheme;
        for (char &c : g) c = (char)std::tolower((unsigned char)c);
        if (g.find(":dark") != std::string::npos) return true;
        if (g.size() >= 5 && g.compare(g.size() - 5, 5, "-dark") == 0)
            return true;
    }
    return false;
}

// ---------------------------------------------------------------- exceptions
bool parseChatIds(const Json &j, std::vector<int64_t> &out) {
    if (j.tdType() != "chats") return false;
    out = readIds(j, "chat_ids");
    return true;
}

// ---------------------------------------------------------------- routing
int64_t track(State &st, ApiWrap &api, const Json &req, int op, int64_t arg) {
    int64_t extra = api.client().send(req);
    if (extra) {
        st.ops[extra] = op;
        st.opArg[extra] = arg;
    }
    return extra;
}

bool applyFrame(State &st, data::Session &session, const Json &frame) {
    const std::string t = frame.tdType();
    if (t == "updateChatFolders") {
        parseFolderOrder(frame, st.order, st.mainPos);
        return false;  // ApiWrap fetches each folder from it too
    }
    const Json *exj = frame.find("@extra");
    if (!exj) return false;
    int64_t ex = exj->asInt();
    auto it = st.ops.find(ex);
    if (it == st.ops.end()) return false;
    int op = it->second;
    int64_t arg = st.opArg[ex];
    st.ops.erase(it);
    st.opArg.erase(ex);
    const bool error = t == "error";
    const std::string err = error ? text(frame, "message") : "";
    switch (op) {
        case kOpStorageFast:
            if (!error) parseStorageFast(frame, st.fast);
            else st.storageStatus = "Storage usage unavailable: " + err;
            break;
        case kOpStorageStats:
            if (!error) parseStorageStats(frame, st.stats);
            else st.storageStatus = "Storage usage unavailable: " + err;
            break;
        case kOpOptimize: {
            st.clearing = false;
            if (error) {
                st.storageStatus = "Could not clear the cache: " + err;
            } else {
                StorageStats freed;
                parseStorageStats(frame, freed);
                st.storageStatus = "Cleared " + formatBytes(freed.size) + " (" +
                                   std::to_string(freed.count) + " files).";
                st.storageRequested = false;  // refresh the numbers
            }
            break;
        }
        case kOpPresets:
            if (!error) st.presetsLoaded = parseAutoDlPresets(frame, st.presets);
            else st.autoDlStatus = "Presets unavailable: " + err;
            if (st.presetsLoaded && !st.currentInit) {
                // Telegram's defaults: medium on Wi-Fi/other, low on
                // mobile, nothing while roaming.
                st.current[0] = st.presets[1];
                st.current[1] = st.presets[0];
                st.current[2] = st.presets[0];
                st.current[2].enabled = false;
                st.current[3] = st.presets[1];
                st.currentInit = true;
            }
            break;
        case kOpSetAutoDl:
            st.autoDlStatus = error ? "Not saved: " + err : "Saved.";
            break;
        case kOpProxies:
            if (!error) parseProxies(frame, st.proxies);
            else st.proxyStatus = "Proxies unavailable: " + err;
            break;
        case kOpAddProxy: {
            Proxy p;
            if (!error && parseProxy(frame, p)) {
                bool replaced = false;
                for (Proxy &q : st.proxies)
                    if (q.id == p.id) { q = p; replaced = true; }
                if (!replaced) st.proxies.push_back(p);
                if (p.enabled)
                    for (Proxy &q : st.proxies) q.enabled = q.id == p.id;
                st.proxyStatus = "Proxy saved.";
            } else {
                st.proxyStatus = "Proxy not added: " + err;
            }
            break;
        }
        case kOpEnableProxy:
            if (error) {
                st.proxyStatus = "Proxy change failed: " + err;
            } else {
                for (Proxy &q : st.proxies) q.enabled = q.id == (int32_t)arg;
            }
            break;
        case kOpRemoveProxy:
            if (!error)
                st.proxies.erase(std::remove_if(st.proxies.begin(), st.proxies.end(),
                                                [&](const Proxy &q) { return q.id == (int32_t)arg; }),
                                 st.proxies.end());
            else
                st.proxyStatus = "Proxy not removed: " + err;
            break;
        case kOpPingProxy:
            if (error) {
                st.pings[(int32_t)arg] = "Unavailable";
            } else {
                const Json *s = frame.find("seconds");
                char buf[32];
                std::snprintf(buf, sizeof buf, "%.0f ms",
                              s ? s->asDouble() * 1000.0 : 0.0);
                st.pings[(int32_t)arg] = buf;
            }
            break;
        case kOpCreateFolder:
        case kOpEditFolder:
            st.folderStatus = error ? "Folder not saved: " + err : "Folder saved.";
            break;
        case kOpDeleteFolder:
            st.folderStatus = error ? "Folder not deleted: " + err : "Folder deleted.";
            break;
        case kOpReorder:
            if (error) st.folderStatus = "Order not saved: " + err;
            break;
        case kOpRecommended:
            if (!error) parseRecommended(frame, st.recommended);
            break;
        case kOpFolderLinks:
            if (!error) {
                parseFolderLinks(frame, st.links);
                st.linksFor = (int32_t)arg;
            }
            break;
        case kOpCreateLink:
            if (!error) {
                FolderLink l;
                l.link = text(frame, "invite_link");
                l.name = text(frame, "name");
                l.chatIds = readIds(frame, "chat_ids");
                st.links.push_back(l);
                st.folderStatus = "Invite link created.";
            } else {
                st.folderStatus = "Link not created: " + err;
            }
            break;
        case kOpDeleteLink:
            if (error) st.folderStatus = "Link not deleted: " + err;
            break;
        case kOpBackgrounds:
            if (!error) parseBackgrounds(frame, st.backgrounds);
            else st.bgStatus = "Backgrounds unavailable: " + err;
            break;
        case kOpSetBackground:
            st.bgStatus = error ? "Background not saved on the server: " + err
                                : "Background saved.";
            break;
        case kOpExceptions:
            if (!error) {
                int scope = (int)arg;
                if (scope >= 0 && scope < 3) {
                    parseChatIds(frame, st.exceptions[scope]);
                    st.exceptionsLoaded[scope] = true;
                }
            } else {
                st.notifyStatus = "Exceptions unavailable: " + err;
            }
            break;
        case kOpChatNotify:
        case kOpScopeNotify:
            if (error) st.notifyStatus = "Not saved: " + err;
            break;
        default:
            break;
    }
    (void)session;
    return true;
}

void beginFolderEdit(State &st, const data::Session &session, int32_t id) {
    st.draft = FolderDraft{};
    if (id != 0) {
        if (const data::ChatFolder *f = session.folder(id))
            st.draft = draftFromFolder(*f);
    }
    std::snprintf(st.draftName, sizeof st.draftName, "%s", st.draft.name.c_str());
    st.addChatBuf[0] = '\0';
    st.links.clear();
    st.linksFor = 0;
    st.folderStatus.clear();
}

void seedMock(State &st, const data::Session &session) {
    // Storage: plausible numbers for the demo account.
    st.fast.loaded = true;
    st.fast.filesSize = 1288490188;  // 1.2 GB
    st.fast.fileCount = 2841;
    st.fast.databaseSize = 48234496;
    st.fast.languagePackSize = 1572864;
    st.fast.logSize = 262144;
    st.stats = StorageStats{};
    st.stats.loaded = true;
    st.stats.size = st.fast.filesSize;
    st.stats.count = st.fast.fileCount;
    const std::pair<const char *, int64_t> kTypes[] = {
        {"fileTypeVideo", 612368384}, {"fileTypePhoto", 402653184},
        {"fileTypeDocument", 157286400}, {"fileTypeVoiceNote", 52428800},
        {"fileTypeSticker", 41943040}, {"fileTypeAnimation", 21810380}};
    for (const auto &kv : kTypes)
        st.stats.totals.push_back({kv.first, kv.second, (int)(kv.second / 450000)});
    int64_t share[] = {520093696, 318767104, 201326592, 96468992};
    size_t i = 0;
    for (const data::Chat &c : session.chats()) {
        if (i >= 4) break;
        StorageByChat bc;
        bc.chatId = c.id;
        bc.size = share[i];
        bc.count = (int)(share[i] / 500000);
        st.stats.chats.push_back(bc);
        i++;
    }
    st.storageRequested = true;
    // Auto-download presets (TDLib's server defaults shape).
    AutoDl low, med, high;
    low.maxPhoto = 1048576; low.maxVideo = 0; low.maxOther = 0;
    low.preloadNextAudio = false;
    med.maxPhoto = 1048576; med.maxVideo = 10485760; med.maxOther = 1048576;
    med.preloadNextAudio = true; med.preloadStories = true;
    high.maxPhoto = 1048576; high.maxVideo = 15728640; high.maxOther = 3145728;
    high.preloadLargeVideos = true; high.preloadNextAudio = true; high.preloadStories = true;
    st.presets[0] = low;
    st.presets[1] = med;
    st.presets[2] = high;
    st.presetsLoaded = st.presetsRequested = true;
    st.current[0] = med;
    st.current[1] = low;
    st.current[2] = low;
    st.current[2].enabled = false;
    st.current[3] = med;
    st.currentInit = true;
    // Proxies.
    st.proxies.clear();
    Proxy a;
    a.id = 1;
    a.server = "proxy.example.net";
    a.port = 443;
    a.kind = Proxy::Kind::Mtproto;
    a.secret = "ee0123456789abcdef0123456789abcdef6578616d706c652e636f6d";
    a.enabled = true;
    Proxy b;
    b.id = 2;
    b.server = "10.0.0.2";
    b.port = 1080;
    b.kind = Proxy::Kind::Socks5;
    b.username = "demo";
    st.proxies = {a, b};
    st.pings[1] = "84 ms";
    st.pings[2] = "Unavailable";
    st.proxiesRequested = true;
    // Folder order + recommendations.
    st.order.clear();
    for (const auto &kv : session.folders()) st.order.push_back(kv.first);
    st.recommended.clear();
    Recommended unread;
    unread.folder.name = "Unread";
    unread.folder.includeContacts = unread.folder.includeNonContacts = true;
    unread.folder.includeGroups = unread.folder.includeChannels = true;
    unread.folder.includeBots = true;
    unread.folder.excludeRead = true;
    unread.description = "New messages from all chats";
    Recommended personal;
    personal.folder.name = "Personal";
    personal.folder.includeContacts = personal.folder.includeNonContacts = true;
    personal.description = "Only messages from personal chats";
    st.recommended = {unread, personal};
    st.recommendedRequested = true;
    // Backgrounds.
    st.backgrounds.clear();
    Background sky;
    sky.id = 101;
    sky.name = "Sky";
    sky.kind = "fill";
    sky.colors = {0xA8C8F0, 0xE8F0FA};
    sky.type = parseJsonOrNull("{\"@type\":\"backgroundTypeFill\",\"fill\":{\"@type\":\"backgroundFillGradient\",\"top_color\":11061488,\"bottom_color\":15265018,\"rotation_angle\":0}}");
    Background mint;
    mint.id = 102;
    mint.name = "Mint";
    mint.kind = "fill";
    mint.colors = {0xD5EFE3};
    mint.type = parseJsonOrNull("{\"@type\":\"backgroundTypeFill\",\"fill\":{\"@type\":\"backgroundFillSolid\",\"color\":14020579}}");
    Background dusk;
    dusk.id = 103;
    dusk.name = "Dusk";
    dusk.kind = "pattern";
    dusk.colors = {0xF0D6E8, 0xC9B8F0};
    dusk.type = parseJsonOrNull("{\"@type\":\"backgroundTypePattern\",\"fill\":{\"@type\":\"backgroundFillGradient\",\"top_color\":15783656,\"bottom_color\":13220080,\"rotation_angle\":0},\"intensity\":50,\"is_inverted\":false,\"is_moving\":false}");
    st.backgrounds = {sky, mint, dusk};
    st.backgroundsRequested = true;
    // Notification exceptions: the first muted / first group chats.
    for (int s = 0; s < 3; s++) {
        st.exceptions[s].clear();
        st.exceptionsLoaded[s] = st.exceptionsRequested[s] = true;
    }
    for (const data::Chat &c : session.chats()) {
        if (c.kind == "Saved") continue;
        int scope = c.kind == "Group" ? 1 : c.kind == "Channel" ? 2 : 0;
        if (c.mute == data::Chat::Mute::Muted || st.exceptions[scope].empty())
            if (st.exceptions[scope].size() < 3)
                st.exceptions[scope].push_back(c.id);
    }
}

}  // namespace telim::settingsx
