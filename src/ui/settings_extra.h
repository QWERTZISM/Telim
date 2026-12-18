// Telim — settings fill-in (batch 9): data & storage, auto-download,
// proxies, chat-folder editing, appearance (system theme, text scale,
// chat background), notification exceptions and do not disturb.
//
// Behaviour reference: tdesktop settings/ (GPLv3, behaviour only, no
// code copied). TDLib functions as in td_api.tl (verified by grep):
//   getStorageStatistics / getStorageStatisticsFast / optimizeStorage,
//   getAutoDownloadSettingsPresets / setAutoDownloadSettings,
//   getProxies / addProxy / editProxy / enableProxy / disableProxy /
//   removeProxy / pingProxy,
//   createChatFolder / editChatFolder / deleteChatFolder /
//   reorderChatFolders / getRecommendedChatFolders /
//   getChatFolderInviteLinks / createChatFolderInviteLink /
//   deleteChatFolderInviteLink,
//   getInstalledBackgrounds / setDefaultBackground (td_api.tl has no
//   getBackgrounds: getInstalledBackgrounds is the list call),
//   getChatNotificationSettingsExceptions.
//
// Pure helpers (parsers, request builders, validation, colour maths)
// are separate from the CUI drawing so the tests run headless.

#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include <cui/cui.h>

#include "data/model.h"
#include "json.h"

namespace telim {
class ApiWrap;
namespace settings {
class Store;
}
namespace notify {
class Center;
}
}  // namespace telim

namespace telim::settingsx {

// ---------------------------------------------------------------- storage
struct StorageByType {
    std::string type;  // fileType* @type
    int64_t size = 0;
    int count = 0;
};
struct StorageByChat {
    int64_t chatId = 0;  // 0 = files not tied to a chat
    int64_t size = 0;
    int count = 0;
    std::vector<StorageByType> types;
};
struct StorageStats {
    bool loaded = false;
    int64_t size = 0;
    int count = 0;
    std::vector<StorageByChat> chats;
    std::vector<StorageByType> totals;  // summed by type, largest first
};
struct StorageFast {
    bool loaded = false;
    int64_t filesSize = 0;
    int fileCount = 0;
    int64_t databaseSize = 0;
    int64_t languagePackSize = 0;
    int64_t logSize = 0;
};
bool parseStorageStats(const Json &j, StorageStats &out);
bool parseStorageFast(const Json &j, StorageFast &out);
std::string fileTypeLabel(const std::string &fileType);
std::string formatBytes(int64_t bytes);
Json storageStatsRequest(int chatLimit);
Json storageFastRequest();
// optimizeStorage that deletes everything deletable now (size 0, ttl 0,
// count 0, immunity 0). Empty `fileTypes` = TDLib's default set.
Json clearCacheRequest(const std::vector<std::string> &fileTypes,
                       const std::vector<int64_t> &chatIds);
// optimizeStorage enforcing the keep-media period and the size cap
// (days 0 = forever: ttl -1; maxBytes <= 0: size -1).
Json keepMediaRequest(int days, int64_t maxBytes);

// ---------------------------------------------------------- auto-download
struct AutoDl {
    bool enabled = true;
    int64_t maxPhoto = 0;
    int64_t maxVideo = 0;
    int64_t maxOther = 0;
    int32_t videoUploadBitrate = 0;
    bool preloadLargeVideos = false;
    bool preloadNextAudio = false;
    bool preloadStories = false;
    bool lessDataForCalls = false;
};
bool parseAutoDl(const Json &j, AutoDl &out);
bool parseAutoDlPresets(const Json &j, AutoDl presets[3]);
Json autoDlJson(const AutoDl &a);
Json autoDlPresetsRequest();
// network: 0 Wi-Fi, 1 mobile, 2 roaming, 3 other.
const char *networkType(int network);
const char *networkLabel(int network);
Json setAutoDlRequest(const AutoDl &a, int network);
// 0 low, 1 medium, 2 high, -1 custom.
int matchPreset(const AutoDl &a, const AutoDl presets[3]);

// ---------------------------------------------------------------- proxy
struct Proxy {
    int32_t id = 0;
    std::string server;
    int32_t port = 0;
    enum class Kind { Socks5, Http, Mtproto } kind = Kind::Mtproto;
    std::string username;
    std::string password;
    std::string secret;
    bool enabled = false;
    int32_t lastUsed = 0;
    std::string comment;
};
bool parseProxy(const Json &addedProxy, Proxy &out);
bool parseProxies(const Json &j, std::vector<Proxy> &out);
// "" when the proxy can be added, else the reason.
std::string validateProxy(const Proxy &p);
// tg://proxy?server=…&port=…&secret=… and tg://socks?server=…&port=…
// (also https://t.me/proxy|socks?…). Returns false for anything else.
bool parseProxyLink(const std::string &url, Proxy &out);
Json proxyJson(const Proxy &p);
Json getProxiesRequest();
Json addProxyRequest(const Proxy &p, bool enable);
Json editProxyRequest(const Proxy &p, bool enable);
Json enableProxyRequest(int32_t id);
Json disableProxyRequest();
Json removeProxyRequest(int32_t id);
Json pingProxyRequest(const Proxy &p);
std::string proxyTitle(const Proxy &p);

// ---------------------------------------------------------------- folders
struct FolderDraft {
    int32_t id = 0;  // 0 = new folder
    std::string name;
    std::string icon;
    int32_t colorId = -1;
    bool shareable = false;
    bool includeContacts = false;
    bool includeNonContacts = false;
    bool includeGroups = false;
    bool includeChannels = false;
    bool includeBots = false;
    bool excludeMuted = false;
    bool excludeRead = false;
    bool excludeArchived = false;
    std::vector<int64_t> pinned;
    std::vector<int64_t> included;
    std::vector<int64_t> excluded;
};
FolderDraft draftFromFolder(const data::ChatFolder &f);
bool parseFolderJson(const Json &chatFolder, FolderDraft &out);
Json folderJson(const FolderDraft &d);
// "" when valid: a name of 1..12 characters and at least one chat or
// chat type included.
std::string validateFolder(const FolderDraft &d);
Json createFolderRequest(const FolderDraft &d);
Json editFolderRequest(const FolderDraft &d);
Json deleteFolderRequest(int32_t id);
Json reorderFoldersRequest(const std::vector<int32_t> &ids, int32_t mainPos);
Json recommendedFoldersRequest();
Json folderLinksRequest(int32_t id);
Json createFolderLinkRequest(int32_t id, const std::string &name,
                             const std::vector<int64_t> &chatIds);
Json deleteFolderLinkRequest(int32_t id, const std::string &link);
struct Recommended {
    FolderDraft folder;
    std::string description;
};
bool parseRecommended(const Json &j, std::vector<Recommended> &out);
struct FolderLink {
    std::string link;
    std::string name;
    std::vector<int64_t> chatIds;
};
bool parseFolderLinks(const Json &j, std::vector<FolderLink> &out);
// Move order[index] by delta (-1 up / +1 down); false when it can't.
bool moveFolder(std::vector<int32_t> &order, size_t index, int delta);
// Folder ids from updateChatFolders (in server order).
bool parseFolderOrder(const Json &update, std::vector<int32_t> &order,
                      int32_t &mainPos);

// ---------------------------------------------------------------- appearance
struct Background {
    int64_t id = 0;
    std::string name;
    bool isDark = false;
    bool isDefault = false;
    std::string kind;  // "fill" | "pattern" | "wallpaper" | "theme"
    std::vector<uint32_t> colors;  // fill colours (0xRRGGBB), may be empty
    Json type;  // the BackgroundType object, sent back as is
};
bool parseBackgrounds(const Json &j, std::vector<Background> &out);
Json installedBackgroundsRequest(bool forDark);
Json setDefaultBackgroundRequest(const Background &b, bool forDark);
// A colour fill with no server background (solid when top == bottom).
Json setFillBackgroundRequest(uint32_t top, uint32_t bottom, bool forDark);
struct ChatBg {
    enum class Kind { None, Solid, Gradient } kind = Kind::None;
    uint32_t top = 0;
    uint32_t bottom = 0;
};
ChatBg parseChatBg(const std::string &value);
std::string chatBgValue(const ChatBg &bg);
// The store value for a server background (its fill colours; a
// photo wallpaper without colours falls back to the theme's default).
std::string chatBgForBackground(const Background &b);
bool parseHexColor(const std::string &hex, uint32_t &out);
std::string hexColor(uint32_t rgb);
// Vertical gradient as RGBA bytes (w*h*4).
std::vector<uint8_t> gradientPixels(uint32_t top, uint32_t bottom, int w,
                                    int h);
// System theme: true = dark. Portal colour-scheme 1 = dark, 2 = light,
// 0 / unknown -> GTK_THEME (":dark" or "-dark" suffix) -> light.
bool systemPrefersDark(int portalValue, const char *gtkTheme);

// ---------------------------------------------------------------- exceptions
bool parseChatIds(const Json &chats, std::vector<int64_t> &out);

// ---------------------------------------------------------------- state
struct State {
    std::map<int64_t, int> ops;        // request @extra -> Op
    std::map<int64_t, int64_t> opArg;  // e.g. proxy id, folder id, scope
    // storage
    StorageFast fast;
    StorageStats stats;
    bool storageRequested = false;
    bool clearConfirm = false;
    bool clearing = false;
    std::string storageStatus;
    // auto-download
    AutoDl presets[3];
    bool presetsLoaded = false;
    bool presetsRequested = false;
    int network = 0;
    AutoDl current[4];
    bool currentInit = false;
    std::string autoDlStatus;
    // proxy
    std::vector<Proxy> proxies;
    bool proxiesRequested = false;
    int formKind = 0;  // 0 MTProto, 1 SOCKS5
    char proxyServer[128] = "";
    char proxyPort[8] = "";
    char proxySecret[256] = "";
    char proxyUser[64] = "";
    char proxyPass[64] = "";
    char proxyLink[512] = "";
    std::map<int32_t, std::string> pings;  // id -> "42 ms" / error
    std::string proxyStatus;
    // folders
    std::vector<int32_t> order;
    int32_t mainPos = 0;
    std::vector<Recommended> recommended;
    bool recommendedRequested = false;
    FolderDraft draft;
    char draftName[64] = "";
    char addChatBuf[64] = "";
    std::vector<FolderLink> links;
    int32_t linksFor = 0;
    std::string folderStatus;
    // appearance
    std::vector<Background> backgrounds;
    bool backgroundsRequested = false;
    std::string bgStatus;
    char solidHex[8] = "D6E4F0";
    char gradTopHex[8] = "A8C8F0";
    char gradBottomHex[8] = "F0D6E8";
    // notifications
    int exceptionsScope = 0;
    bool exceptionsRequested[3] = {false, false, false};
    bool exceptionsLoaded[3] = {false, false, false};
    std::vector<int64_t> exceptions[3];
    int dndCustomMinutes = 90;
    std::string notifyStatus;
    bool testNotifyRequested = false;  // main.cpp fires a sample
    bool testSoundRequested = false;
    bool systemThemeDark = false;      // resolved by main.cpp
    bool systemThemeKnown = false;
};

enum Op {
    kOpStorageFast = 1,
    kOpStorageStats,
    kOpOptimize,
    kOpPresets,
    kOpSetAutoDl,
    kOpProxies,
    kOpAddProxy,
    kOpEnableProxy,
    kOpRemoveProxy,
    kOpPingProxy,
    kOpCreateFolder,
    kOpEditFolder,
    kOpDeleteFolder,
    kOpReorder,
    kOpRecommended,
    kOpFolderLinks,
    kOpCreateLink,
    kOpDeleteLink,
    kOpBackgrounds,
    kOpSetBackground,
    kOpExceptions,
    kOpChatNotify,
    kOpScopeNotify,
};

// Send `req` and remember the answer's purpose.
int64_t track(State &st, ApiWrap &api, const Json &req, int op,
              int64_t arg = 0);
// Answers consumed (true) / updates observed (false).
bool applyFrame(State &st, data::Session &session, const Json &frame);
// Mock data for every screen (mock mode and screenshots).
void seedMock(State &st, const data::Session &session);
// Begin editing a folder (id 0 = new).
void beginFolderEdit(State &st, const data::Session &session, int32_t id);

// ---------------------------------------------------------------- drawing
// Each returns nothing; navigation requests go through the return value
// where noted.
void drawStorage(cui_ctx *ui, State &st, data::Session &session,
                 ApiWrap &api, settings::Store &store, bool mock);
void drawAutoDownload(cui_ctx *ui, State &st, ApiWrap &api,
                      settings::Store &store, bool mock);
void drawProxy(cui_ctx *ui, State &st, ApiWrap &api, bool mock);
// Folder list rows (edit / reorder / recommended). Returns the folder
// id to edit (0 = new) or -1.
int32_t drawFolderList(cui_ctx *ui, State &st, data::Session &session,
                       ApiWrap &api, bool mock);
// Returns true when the editor is done (saved or cancelled).
bool drawFolderEdit(cui_ctx *ui, State &st, data::Session &session,
                    ApiWrap &api, bool mock);
void drawAppearance(cui_ctx *ui, State &st, ApiWrap &api,
                    settings::Store &store, bool mock);
void drawDnd(cui_ctx *ui, State &st, settings::Store &store, int64_t now,
             int64_t utcOffset);
void drawScopes(cui_ctx *ui, State &st, notify::Center *center,
                ApiWrap &api, bool mock);
void drawExceptions(cui_ctx *ui, State &st, data::Session &session,
                    notify::Center *center, ApiWrap &api, bool mock);

}  // namespace telim::settingsx
