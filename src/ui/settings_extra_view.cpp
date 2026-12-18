// Telim — settings fill-in (batch 9): the CUI screens.
// Fresh code (see settings_extra.h).

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "apiwrap/api_wrap.h"
#include "data/settings_store.h"
#include "platform/notify_center.h"
#include "ui/settings_extra.h"

namespace telim::settingsx {

namespace {

void section(cui_ctx *ui, const char *t) { cui_heading(ui, t, 3); }
void note(cui_ctx *ui, const std::string &t) {
    if (!t.empty()) cui_muted(ui, t.c_str());
}
bool button(cui_ctx *ui, const char *label, bool primary = false,
            bool fullWidth = true, bool disabled = false) {
    cui_button_opts o{};
    o.full_width = fullWidth;
    o.disabled = disabled;
    o.variant = primary ? CUI_BUTTON_PRIMARY : CUI_BUTTON_DEFAULT;
    return cui_button_ex(ui, label, &o);
}
bool smallButton(cui_ctx *ui, const char *label, bool disabled = false) {
    cui_button_opts o{};
    o.variant = CUI_BUTTON_GHOST;
    o.size = CUI_SIZE_SM;
    o.disabled = disabled;
    return cui_button_ex(ui, label, &o);
}
bool toggle(cui_ctx *ui, const char *label, bool *v,
            const char *desc = nullptr) {
    cui_check_opts o{};
    o.description = desc;
    return cui_switch_ex(ui, label, v, &o);
}
bool row(cui_ctx *ui, const char *title, const std::string &subtitle,
         const std::string &trailing, const char *icon = nullptr) {
    cui_list_item_opts o{};
    o.subtitle = subtitle.empty() ? nullptr : subtitle.c_str();
    o.trailing = trailing.empty() ? nullptr : trailing.c_str();
    o.icon = icon;
    return cui_list_item_ex(ui, title, &o);
}
void rowBegin(cui_ctx *ui) {
    cui_box b{};
    b.dir = CUI_ROW;
    b.gap = 6;
    b.align = CUI_ALIGN_CENTER;
    b.width = CUI_FILL;
    cui_row_begin(ui, &b);
}
std::string chatName(const data::Session &s, int64_t id) {
    if (const data::Chat *c = s.chat(id)) return c->title;
    return "Chat " + std::to_string(id);
}
std::string sizeLabel(int64_t bytes) {
    if (bytes <= 0) return "Off";
    return "up to " + formatBytes(bytes);
}

}  // namespace

// ---------------------------------------------------------------- storage
void drawStorage(cui_ctx *ui, State &st, data::Session &session,
                 ApiWrap &api, settings::Store &store, bool mock) {
    if (!st.storageRequested) {
        st.storageRequested = true;
        if (!mock) {
            track(st, api, storageFastRequest(), kOpStorageFast);
            track(st, api, storageStatsRequest(20), kOpStorageStats);
        }
    }
    section(ui, "Storage usage");
    if (!st.fast.loaded && !st.stats.loaded) {
        note(ui, st.storageStatus.empty() ? "Calculating…" : st.storageStatus);
    } else {
        int64_t total = st.fast.filesSize + st.fast.databaseSize +
                        st.fast.languagePackSize + st.fast.logSize;
        if (total <= 0) total = st.stats.size;
        cui_metric_opts mo{};
        cui_metric_ex(ui, "Telim uses", formatBytes(total).c_str(), &mo);
        cui_meter(ui, "Media cache", (float)(st.fast.filesSize / 1048576.0),
                  (float)(store.maxCacheSize() / 1048576.0), "MB");
        if (st.stats.loaded && !st.stats.totals.empty()) {
            std::vector<float> values;
            std::vector<std::string> labels;
            for (const StorageByType &t : st.stats.totals) {
                if (values.size() == 6) break;
                values.push_back((float)(t.size / 1048576.0));
                labels.push_back(fileTypeLabel(t.type));
            }
            std::vector<const char *> lp;
            for (const std::string &l : labels) lp.push_back(l.c_str());
            cui_chart_opts co{};
            cui_donut_chart_ex(ui, "storage-by-type", values.data(), lp.data(),
                               (int)values.size(), &co);
            for (const StorageByType &t : st.stats.totals)
                row(ui, fileTypeLabel(t.type).c_str(),
                    std::to_string(t.count) + " files", formatBytes(t.size));
        }
        if (st.fast.loaded) {
            row(ui, "Database", "Chats and messages", formatBytes(st.fast.databaseSize));
            row(ui, "Logs and language pack", "",
                formatBytes(st.fast.logSize + st.fast.languagePackSize));
        }
        if (st.stats.loaded && !st.stats.chats.empty()) {
            cui_separator(ui);
            section(ui, "By chat");
            for (const StorageByChat &c : st.stats.chats) {
                std::string name = c.chatId ? chatName(session, c.chatId)
                                            : std::string("Other files");
                row(ui, name.c_str(), std::to_string(c.count) + " files",
                    formatBytes(c.size));
            }
        }
    }

    cui_separator(ui);
    section(ui, "Clear cache");
    note(ui, "Media is removed from this computer only; it stays in the "
             "cloud and downloads again when you open it.");
    if (!st.clearConfirm) {
        if (button(ui, st.clearing ? "Clearing…" : "Clear cache…", false, true,
                   st.clearing))
            st.clearConfirm = true;
    } else {
        cui_alert_opts ao{};
        ao.description = "Delete all cached photos, videos, files and voice "
                         "messages from this device?";
        ao.tone = CUI_TONE_WARNING;
        cui_alert_ex(ui, "Clear the whole cache?", &ao);
        rowBegin(ui);
        if (button(ui, "Cancel", false, false)) st.clearConfirm = false;
        cui_button_opts d{};
        d.variant = CUI_BUTTON_DANGER;
        if (cui_button_ex(ui, "Clear cache", &d)) {
            st.clearConfirm = false;
            if (mock) {
                int64_t freed = st.fast.filesSize;
                st.storageStatus = "Cleared " + formatBytes(freed) + ".";
                st.fast.filesSize = 0;
                st.fast.fileCount = 0;
                st.stats.totals.clear();
                st.stats.chats.clear();
                st.stats.size = 0;
            } else {
                st.clearing = true;
                track(st, api, clearCacheRequest({}, {}), kOpOptimize);
            }
        }
        cui_box_end(ui);
    }
    note(ui, st.storageStatus);

    cui_separator(ui);
    section(ui, "Keep media");
    const char *const keepItems[] = {"1 week", "1 month", "3 months", "Forever"};
    const int keepDays[] = {7, 30, 90, 0};
    int kd = store.keepMediaDays();
    int keepIdx = kd == 7 ? 0 : kd == 30 ? 1 : kd == 90 ? 2 : 3;
    cui_segmented_opts so{};
    so.full_width = true;
    if (cui_segmented_ex(ui, "keep-media", keepItems, 4, &keepIdx, &so)) {
        store.setKeepMediaDays(keepDays[keepIdx]);
        if (!mock)
            track(st, api, keepMediaRequest(keepDays[keepIdx], store.maxCacheSize()),
                  kOpOptimize);
    }
    float maxGb = (float)(store.maxCacheSize() / (1024.0 * 1024 * 1024));
    cui_slider_opts sl{};
    sl.show_value = true;
    sl.format = "%.0f GB";
    if (cui_slider_ex(ui, "Maximum cache size", &maxGb, 1, 32, &sl))
        store.setMaxCacheSize((int64_t)(maxGb + 0.5f) * 1024LL * 1024 * 1024);
}

// ---------------------------------------------------------- auto-download
void drawAutoDownload(cui_ctx *ui, State &st, ApiWrap &api,
                      settings::Store &store, bool mock) {
    if (!st.presetsRequested) {
        st.presetsRequested = true;
        if (!mock) track(st, api, autoDlPresetsRequest(), kOpPresets);
    }
    if (!st.presetsLoaded) {
        note(ui, st.autoDlStatus.empty() ? "Loading presets…" : st.autoDlStatus);
        return;
    }
    const char *const nets[] = {"Wi-Fi", "Mobile", "Roaming", "Other"};
    cui_segmented_opts so{};
    so.full_width = true;
    cui_segmented_ex(ui, "autodl-network", nets, 4, &st.network, &so);
    AutoDl &cur = st.current[st.network];
    bool changed = false;
    std::string title = std::string("Auto-download on ") + networkLabel(st.network);
    changed |= toggle(ui, title.c_str(), &cur.enabled);
    section(ui, "Data usage");
    const char *const presetNames[] = {"Low", "Medium", "High", "Custom"};
    int preset = matchPreset(cur, st.presets);
    int presetIdx = preset < 0 ? 3 : preset;
    if (cui_segmented_ex(ui, "autodl-preset", presetNames, 4, &presetIdx, &so) &&
        presetIdx < 3) {
        bool enabled = cur.enabled;
        cur = st.presets[presetIdx];
        cur.enabled = enabled;
        changed = true;
    }
    section(ui, "Types of media");
    float photoMb = (float)(cur.maxPhoto / 1048576.0);
    float videoMb = (float)(cur.maxVideo / 1048576.0);
    float fileMb = (float)(cur.maxOther / 1048576.0);
    cui_slider_opts sl{};
    sl.show_value = true;
    sl.format = "%.0f MB";
    sl.step = 1;
    if (cui_slider_ex(ui, "Photos", &photoMb, 0, 10, &sl)) {
        cur.maxPhoto = (int64_t)(photoMb + 0.5f) * 1048576;
        changed = true;
    }
    if (cui_slider_ex(ui, "Videos", &videoMb, 0, 100, &sl)) {
        cur.maxVideo = (int64_t)(videoMb + 0.5f) * 1048576;
        changed = true;
    }
    if (cui_slider_ex(ui, "Files", &fileMb, 0, 100, &sl)) {
        cur.maxOther = (int64_t)(fileMb + 0.5f) * 1048576;
        changed = true;
    }
    note(ui, "Photos " + sizeLabel(cur.maxPhoto) + " · videos " +
                 sizeLabel(cur.maxVideo) + " · files " + sizeLabel(cur.maxOther));
    changed |= toggle(ui, "Preload larger videos", &cur.preloadLargeVideos);
    changed |= toggle(ui, "Preload next audio track", &cur.preloadNextAudio);
    changed |= toggle(ui, "Preload stories", &cur.preloadStories);
    changed |= toggle(ui, "Use less data for calls", &cur.lessDataForCalls);
    if (changed) {
        // Mirror the coarse local switches the chat list already reads.
        if (st.network == 0) {
            store.setAutoDownloadPrivate(cur.enabled && cur.maxPhoto > 0);
            store.setAutoDownloadGroups(cur.enabled && cur.maxPhoto > 0);
            store.setAutoDownloadChannels(cur.enabled && cur.maxVideo > 0);
        }
        if (mock) st.autoDlStatus = "Saved.";
        else track(st, api, setAutoDlRequest(cur, st.network), kOpSetAutoDl);
    }
    note(ui, st.autoDlStatus);
    if (button(ui, "Reset to defaults")) {
        st.current[0] = st.presets[1];
        st.current[1] = st.presets[0];
        st.current[2] = st.presets[0];
        st.current[2].enabled = false;
        st.current[3] = st.presets[1];
        if (!mock)
            for (int n = 0; n < 4; n++)
                track(st, api, setAutoDlRequest(st.current[n], n), kOpSetAutoDl);
        else
            st.autoDlStatus = "Defaults restored.";
    }
}

// ---------------------------------------------------------------- proxy
void drawProxy(cui_ctx *ui, State &st, ApiWrap &api, bool mock) {
    if (!st.proxiesRequested) {
        st.proxiesRequested = true;
        if (!mock) track(st, api, getProxiesRequest(), kOpProxies);
    }
    bool anyEnabled = false;
    for (const Proxy &p : st.proxies) anyEnabled |= p.enabled;
    bool use = anyEnabled;
    if (toggle(ui, "Use proxy", &use,
               "Connect to Telegram through the selected proxy")) {
        if (!use) {
            if (mock) for (Proxy &p : st.proxies) p.enabled = false;
            else track(st, api, disableProxyRequest(), kOpEnableProxy, 0);
        } else if (!st.proxies.empty()) {
            const Proxy &p = st.proxies.front();
            if (mock) for (Proxy &q : st.proxies) q.enabled = q.id == p.id;
            else track(st, api, enableProxyRequest(p.id), kOpEnableProxy, p.id);
        }
    }
    section(ui, "Saved proxies");
    if (st.proxies.empty()) note(ui, "No proxies yet. Add one below.");
    int32_t removeId = 0;
    for (const Proxy &p : st.proxies) {
        std::string status = p.enabled ? "Connected" : "";
        auto pit = st.pings.find(p.id);
        if (pit != st.pings.end())
            status += (status.empty() ? "" : " · ") + pit->second;
        row(ui, proxyTitle(p).c_str(), status, p.enabled ? "Active" : "",
            p.enabled ? CUI_ICON_CHECK : nullptr);
        rowBegin(ui);
        if (!p.enabled && smallButton(ui, "Use")) {
            if (mock) for (Proxy &q : st.proxies) q.enabled = q.id == p.id;
            else track(st, api, enableProxyRequest(p.id), kOpEnableProxy, p.id);
        }
        if (smallButton(ui, "Check")) {
            if (mock) st.pings[p.id] = p.kind == Proxy::Kind::Mtproto ? "84 ms" : "Unavailable";
            else {
                st.pings[p.id] = "Checking…";
                track(st, api, pingProxyRequest(p), kOpPingProxy, p.id);
            }
        }
        if (smallButton(ui, "Remove")) removeId = p.id;
        cui_box_end(ui);
    }
    if (removeId) {
        if (mock)
            st.proxies.erase(std::remove_if(st.proxies.begin(), st.proxies.end(),
                                            [&](const Proxy &q) { return q.id == removeId; }),
                             st.proxies.end());
        else
            track(st, api, removeProxyRequest(removeId), kOpRemoveProxy, removeId);
    }

    cui_separator(ui);
    section(ui, "Add proxy");
    const char *const kinds[] = {"MTProto", "SOCKS5"};
    cui_segmented_opts so{};
    so.full_width = true;
    cui_segmented_ex(ui, "proxy-kind", kinds, 2, &st.formKind, &so);
    cui_input_opts io{};
    io.label = "Server";
    io.placeholder = "proxy.example.com";
    cui_input_ex(ui, "proxy-server", st.proxyServer, sizeof st.proxyServer, &io);
    io.label = "Port";
    io.placeholder = st.formKind == 0 ? "443" : "1080";
    cui_input_ex(ui, "proxy-port", st.proxyPort, sizeof st.proxyPort, &io);
    if (st.formKind == 0) {
        io.label = "Secret";
        io.placeholder = "Hex or base64 secret";
        cui_input_ex(ui, "proxy-secret", st.proxySecret, sizeof st.proxySecret, &io);
    } else {
        io.label = "Username (optional)";
        io.placeholder = "";
        cui_input_ex(ui, "proxy-user", st.proxyUser, sizeof st.proxyUser, &io);
        io.label = "Password (optional)";
        io.password = true;
        cui_input_ex(ui, "proxy-pass", st.proxyPass, sizeof st.proxyPass, &io);
        io.password = false;
    }
    if (button(ui, "Add proxy", true)) {
        Proxy p;
        p.kind = st.formKind == 0 ? Proxy::Kind::Mtproto : Proxy::Kind::Socks5;
        p.server = st.proxyServer;
        p.port = std::atoi(st.proxyPort);
        p.secret = st.proxySecret;
        p.username = st.proxyUser;
        p.password = st.proxyPass;
        std::string why = validateProxy(p);
        if (!why.empty()) {
            st.proxyStatus = why;
        } else if (mock) {
            int32_t maxId = 0;
            for (const Proxy &q : st.proxies) maxId = std::max(maxId, q.id);
            p.id = maxId + 1;
            st.proxies.push_back(p);
            st.proxyStatus = "Proxy saved.";
        } else {
            track(st, api, addProxyRequest(p, false), kOpAddProxy);
        }
    }
    io.label = "Or paste a proxy link";
    io.placeholder = "tg://proxy?server=…&port=…&secret=…";
    cui_input_ex(ui, "proxy-link", st.proxyLink, sizeof st.proxyLink, &io);
    if (st.proxyLink[0] && button(ui, "Add from link")) {
        Proxy p;
        if (!parseProxyLink(st.proxyLink, p)) {
            st.proxyStatus = "That is not a proxy link.";
        } else if (!validateProxy(p).empty()) {
            st.proxyStatus = validateProxy(p);
        } else if (mock) {
            p.id = (int32_t)st.proxies.size() + 10;
            st.proxies.push_back(p);
            st.proxyStatus = "Proxy saved.";
            st.proxyLink[0] = '\0';
        } else {
            track(st, api, addProxyRequest(p, false), kOpAddProxy);
            st.proxyLink[0] = '\0';
        }
    }
    note(ui, st.proxyStatus);
}

// ---------------------------------------------------------------- folders
int32_t drawFolderList(cui_ctx *ui, State &st, data::Session &session,
                       ApiWrap &api, bool mock) {
    int32_t edit = -1;
    // Order: the server's (updateChatFolders), else id order.
    std::vector<int32_t> order;
    for (int32_t id : st.order)
        if (session.folder(id)) order.push_back(id);
    for (const auto &kv : session.folders())
        if (std::find(order.begin(), order.end(), kv.first) == order.end())
            order.push_back(kv.first);
    section(ui, "My folders");
    if (order.empty()) note(ui, "No folders yet. Create one or add a recommended folder.");
    for (size_t i = 0; i < order.size(); i++) {
        const data::ChatFolder *f = session.folder(order[i]);
        if (!f) continue;
        size_t nChats = f->includedChatIds.size();
        bool types = f->includeContacts || f->includeGroups ||
                     f->includeChannels || f->includeBots ||
                     f->includeNonContacts;
        std::string sub = nChats == 1 ? std::string("1 chat")
                                      : std::to_string(nChats) + " chats";
        if (types) sub = nChats == 0 ? std::string("Chat types")
                                     : sub + " + chat types";
        row(ui, f->name.c_str(), sub, "", CUI_ICON_FOLDER);
        rowBegin(ui);
        if (smallButton(ui, "Edit")) edit = f->id;
        bool moved = false;
        if (smallButton(ui, "Move up", i == 0)) moved = moveFolder(order, i, -1);
        if (smallButton(ui, "Move down", i + 1 >= order.size()))
            moved = moveFolder(order, i, +1);
        if (smallButton(ui, "Delete")) {
            if (mock) st.folderStatus = "Folder deleted (demo).";
            else track(st, api, deleteFolderRequest(f->id), kOpDeleteFolder, f->id);
        }
        cui_box_end(ui);
        if (moved) {
            st.order = order;
            if (!mock)
                track(st, api, reorderFoldersRequest(order, st.mainPos), kOpReorder);
            break;  // the list changed under the loop
        }
    }
    if (button(ui, "Create new folder", true)) edit = 0;
    note(ui, st.folderStatus);

    if (!st.recommendedRequested) {
        st.recommendedRequested = true;
        if (!mock) track(st, api, recommendedFoldersRequest(), kOpRecommended);
    }
    if (!st.recommended.empty()) {
        cui_separator(ui);
        section(ui, "Recommended folders");
        size_t addIdx = SIZE_MAX;
        for (size_t i = 0; i < st.recommended.size(); i++) {
            const Recommended &r = st.recommended[i];
            row(ui, r.folder.name.c_str(), r.description, "");
            std::string label = "Add " + r.folder.name;
            if (smallButton(ui, label.c_str())) addIdx = i;
        }
        if (addIdx != SIZE_MAX) {
            const Recommended r = st.recommended[addIdx];
            if (mock) {
                data::ChatFolder f;
                int32_t maxId = 1;
                for (const auto &kv : session.folders()) maxId = std::max(maxId, kv.first);
                f.id = maxId + 1;
                f.name = r.folder.name;
                f.includeContacts = r.folder.includeContacts;
                f.includeNonContacts = r.folder.includeNonContacts;
                f.includeGroups = r.folder.includeGroups;
                f.includeChannels = r.folder.includeChannels;
                f.includeBots = r.folder.includeBots;
                f.excludeRead = r.folder.excludeRead;
                session.setFolder(f);
                st.order.push_back(f.id);
            } else {
                track(st, api, createFolderRequest(r.folder), kOpCreateFolder);
            }
            st.recommended.erase(st.recommended.begin() + (long)addIdx);
        }
    }
    return edit;
}

bool drawFolderEdit(cui_ctx *ui, State &st, data::Session &session,
                    ApiWrap &api, bool mock) {
    FolderDraft &d = st.draft;
    cui_input_opts io{};
    io.label = "Folder name";
    io.placeholder = "Up to 12 characters";
    cui_input_ex(ui, "folder-name", st.draftName, sizeof st.draftName, &io);
    d.name = st.draftName;

    section(ui, "Included chats");
    toggle(ui, "Contacts", &d.includeContacts);
    toggle(ui, "Non-contacts", &d.includeNonContacts);
    toggle(ui, "Groups", &d.includeGroups);
    toggle(ui, "Channels", &d.includeChannels);
    toggle(ui, "Bots", &d.includeBots);
    int64_t removeIncluded = 0;
    for (int64_t id : d.included) {
        rowBegin(ui);
        cui_text_ex(ui, chatName(session, id).c_str(), nullptr);
        cui_spacer(ui);
        if (smallButton(ui, "Remove")) removeIncluded = id;
        cui_box_end(ui);
    }
    if (removeIncluded)
        d.included.erase(std::remove(d.included.begin(), d.included.end(), removeIncluded),
                         d.included.end());
    io.label = "Add a chat";
    io.placeholder = "Type part of a chat name";
    cui_input_ex(ui, "folder-add-chat", st.addChatBuf, sizeof st.addChatBuf, &io);
    if (st.addChatBuf[0]) {
        std::string q = st.addChatBuf;
        for (char &c : q) c = (char)std::tolower((unsigned char)c);
        int shown = 0;
        for (const data::Chat &c : session.chats()) {
            if (shown >= 5) break;
            std::string t = c.title;
            for (char &ch : t) ch = (char)std::tolower((unsigned char)ch);
            if (t.find(q) == std::string::npos) continue;
            if (std::find(d.included.begin(), d.included.end(), c.id) != d.included.end())
                continue;
            shown++;
            if (row(ui, c.title.c_str(), c.kind, "Add")) {
                d.included.push_back(c.id);
                d.excluded.erase(std::remove(d.excluded.begin(), d.excluded.end(), c.id),
                                 d.excluded.end());
                st.addChatBuf[0] = '\0';
                break;
            }
        }
    }
    section(ui, "Excluded chats");
    toggle(ui, "Muted", &d.excludeMuted);
    toggle(ui, "Read", &d.excludeRead);
    toggle(ui, "Archived", &d.excludeArchived);

    // Invite links (shareable folders, existing folders only).
    if (d.id != 0) {
        cui_separator(ui);
        section(ui, "Invite links");
        note(ui, "Share the folder's chats with a link (groups and "
                 "channels you can invite to).");
        if (st.linksFor != d.id && !mock) {
            st.linksFor = d.id;
            track(st, api, folderLinksRequest(d.id), kOpFolderLinks, d.id);
        }
        std::string removeLink;
        for (const FolderLink &l : st.links) {
            row(ui, l.link.c_str(), (l.name.empty() ? std::string("Link") : l.name) +
                                        " · " + std::to_string(l.chatIds.size()) + " chats", "");
            if (smallButton(ui, "Delete link")) removeLink = l.link;
        }
        if (!removeLink.empty()) {
            if (!mock) track(st, api, deleteFolderLinkRequest(d.id, removeLink), kOpDeleteLink);
            st.links.erase(std::remove_if(st.links.begin(), st.links.end(),
                                          [&](const FolderLink &l) { return l.link == removeLink; }),
                           st.links.end());
        }
        if (button(ui, "Create invite link")) {
            std::vector<int64_t> shareable;
            for (int64_t id : d.included) {
                const data::Chat *c = session.chat(id);
                if (c && (c->kind == "Group" || c->kind == "Channel"))
                    shareable.push_back(id);
            }
            if (shareable.empty()) {
                st.folderStatus = "Add a group or channel to share this folder.";
            } else if (mock) {
                FolderLink l;
                l.link = "https://t.me/addlist/demo" + std::to_string(d.id);
                l.name = d.name;
                l.chatIds = shareable;
                st.links.push_back(l);
                st.folderStatus = "Invite link created.";
            } else {
                track(st, api, createFolderLinkRequest(d.id, d.name, shareable),
                      kOpCreateLink, d.id);
            }
        }
    }

    cui_separator(ui);
    std::string why = validateFolder(d);
    note(ui, why.empty() ? st.folderStatus : why);
    rowBegin(ui);
    bool done = false;
    if (button(ui, "Cancel", false, false)) done = true;
    if (button(ui, d.id ? "Save" : "Create", true, false, !why.empty())) {
        if (mock) {
            data::ChatFolder f;
            if (d.id) {
                if (const data::ChatFolder *old = session.folder(d.id)) f = *old;
            } else {
                int32_t maxId = 1;
                for (const auto &kv : session.folders()) maxId = std::max(maxId, kv.first);
                f.id = maxId + 1;
                st.order.push_back(f.id);
            }
            f.name = d.name;
            f.includedChatIds = d.included;
            f.excludedChatIds = d.excluded;
            f.includeContacts = d.includeContacts;
            f.includeNonContacts = d.includeNonContacts;
            f.includeGroups = d.includeGroups;
            f.includeChannels = d.includeChannels;
            f.includeBots = d.includeBots;
            f.excludeMuted = d.excludeMuted;
            f.excludeRead = d.excludeRead;
            f.excludeArchived = d.excludeArchived;
            session.setFolder(f);
            st.folderStatus = "Folder saved.";
        } else if (d.id) {
            track(st, api, editFolderRequest(d), kOpEditFolder, d.id);
        } else {
            track(st, api, createFolderRequest(d), kOpCreateFolder);
        }
        done = true;
    }
    cui_box_end(ui);
    return done;
}

// ---------------------------------------------------------------- appearance
void drawAppearance(cui_ctx *ui, State &st, ApiWrap &api,
                    settings::Store &store, bool mock) {
    section(ui, "Theme");
    const char *const modes[] = {"System", "Light", "Dark"};
    int mode = store.themeMode();
    cui_segmented_opts so{};
    so.full_width = true;
    if (cui_segmented_ex(ui, "appearance-theme", modes, 3, &mode, &so)) {
        store.setThemeMode(mode);
        if (mode == 1) store.setDark(false);
        if (mode == 2) store.setDark(true);
    }
    if (mode == 0) {
        std::string line = st.systemThemeKnown
                               ? std::string("Following the system: ") +
                                     (st.systemThemeDark ? "dark" : "light")
                               : std::string("Following the system (no preference "
                                             "reported, using light)");
        note(ui, line);
    }
    const char *const density[] = {"Comfortable", "Compact"};
    int dens = store.compactDensity() ? 1 : 0;
    if (cui_segmented_ex(ui, "appearance-density", density, 2, &dens, &so))
        store.setCompactDensity(dens == 1);

    section(ui, "Text size");
    float scale = (float)store.fontScalePercent();
    cui_slider_opts sl{};
    sl.show_value = true;
    sl.format = "%.0f%%";
    sl.step = 10;
    if (cui_slider_ex(ui, "Message and interface text", &scale, 80, 150, &sl))
        store.setFontScalePercent((int)(scale + 0.5f));
    {
        cui_text_opts to{};
        to.size = 14.0f * store.fontScalePercent() / 100.0f;
        cui_text_ex(ui, "The quick brown fox jumps over the lazy dog.", &to);
    }
    bool reduced = store.experimental("reduced-motion");
    if (toggle(ui, "Reduce motion", &reduced, "Fewer animations"))
        store.setExperimental("reduced-motion", reduced);

    cui_separator(ui);
    section(ui, "Chat background");
    ChatBg cur = parseChatBg(store.chatBackground());
    std::string curLabel = cur.kind == ChatBg::Kind::None ? "Default"
                           : cur.kind == ChatBg::Kind::Solid ? "Colour #" + hexColor(cur.top)
                           : "Gradient #" + hexColor(cur.top) + " → #" + hexColor(cur.bottom);
    if (store.get("wallpaper", "") != "" && cur.kind == ChatBg::Kind::None)
        curLabel = "Fluid wallpaper: " + store.get("wallpaper", "");
    note(ui, "Current: " + curLabel);
    if (!st.backgroundsRequested) {
        st.backgroundsRequested = true;
        if (!mock) track(st, api, installedBackgroundsRequest(store.dark()), kOpBackgrounds);
    }
    const bool dark = store.dark();
    for (const Background &b : st.backgrounds) {
        std::string title = b.name.empty() ? "Background " + std::to_string(b.id) : b.name;
        std::string sub = b.kind == "fill" ? "Colour fill"
                          : b.kind == "pattern" ? "Pattern (drawn as its colours)"
                          : b.kind == "wallpaper" ? "Photo (server only; colour fallback here)"
                                                  : "Theme background";
        std::string trailing;
        for (uint32_t c : b.colors) trailing += (trailing.empty() ? "#" : " #") + hexColor(c);
        if (row(ui, title.c_str(), sub, trailing)) {
            store.setChatBackground(chatBgForBackground(b));
            store.set("wallpaper", "");
            if (mock) st.bgStatus = "Background set.";
            else track(st, api, setDefaultBackgroundRequest(b, dark), kOpSetBackground);
        }
    }
    cui_input_opts io{};
    io.label = "Solid colour (hex)";
    io.placeholder = "D6E4F0";
    cui_input_ex(ui, "bg-solid", st.solidHex, sizeof st.solidHex, &io);
    uint32_t a = 0, b2 = 0;
    if (button(ui, "Use solid colour")) {
        if (!parseHexColor(st.solidHex, a)) {
            st.bgStatus = "Enter a colour like D6E4F0.";
        } else {
            ChatBg bg;
            bg.kind = ChatBg::Kind::Solid;
            bg.top = bg.bottom = a;
            store.setChatBackground(chatBgValue(bg));
            store.set("wallpaper", "");
            if (mock) st.bgStatus = "Background set.";
            else track(st, api, setFillBackgroundRequest(a, a, dark), kOpSetBackground);
        }
    }
    rowBegin(ui);
    io.label = "Gradient top";
    io.placeholder = "A8C8F0";
    cui_input_ex(ui, "bg-grad-top", st.gradTopHex, sizeof st.gradTopHex, &io);
    io.label = "Gradient bottom";
    io.placeholder = "F0D6E8";
    cui_input_ex(ui, "bg-grad-bottom", st.gradBottomHex, sizeof st.gradBottomHex, &io);
    cui_box_end(ui);
    if (button(ui, "Use gradient")) {
        if (!parseHexColor(st.gradTopHex, a) || !parseHexColor(st.gradBottomHex, b2)) {
            st.bgStatus = "Enter two colours like A8C8F0.";
        } else {
            ChatBg bg;
            bg.kind = ChatBg::Kind::Gradient;
            bg.top = a;
            bg.bottom = b2;
            store.setChatBackground(chatBgValue(bg));
            store.set("wallpaper", "");
            if (mock) st.bgStatus = "Background set.";
            else track(st, api, setFillBackgroundRequest(a, b2, dark), kOpSetBackground);
        }
    }
    if (button(ui, "Reset to default")) {
        store.setChatBackground("");
        store.set("wallpaper", "");
        st.bgStatus = "Default background.";
    }
    note(ui, st.bgStatus);
}

// ---------------------------------------------------------------- notifications
void drawDnd(cui_ctx *ui, State &st, settings::Store &store, int64_t now,
             int64_t utcOffset) {
    section(ui, "Do not disturb");
    int64_t until = store.dndUntil();
    std::string label = notify::dndLabel(until, now, utcOffset);
    if (!label.empty()) {
        cui_alert_opts ao{};
        ao.tone = CUI_TONE_INFO;
        cui_alert_ex(ui, label.c_str(), &ao);
        if (button(ui, "Resume notifications", true)) store.setDndUntil(0);
        return;
    }
    note(ui, "Pause every notification and sound for a while.");
    rowBegin(ui);
    using notify::DndPreset;
    if (button(ui, "1 hour", false, false))
        store.setDndUntil(notify::dndUntilFor(DndPreset::OneHour, now, utcOffset));
    if (button(ui, "8 hours", false, false))
        store.setDndUntil(notify::dndUntilFor(DndPreset::EightHours, now, utcOffset));
    if (button(ui, "Until tomorrow", false, false))
        store.setDndUntil(notify::dndUntilFor(DndPreset::UntilTomorrow, now, utcOffset));
    cui_box_end(ui);
    rowBegin(ui);
    double minutes = st.dndCustomMinutes;
    cui_number_opts no{};
    no.step = 15;
    if (cui_number_ex(ui, "dnd-custom", &minutes, 5, 24 * 60, &no))
        st.dndCustomMinutes = (int)minutes;
    std::string custom = "Pause for " + std::to_string(st.dndCustomMinutes) + " min";
    if (button(ui, custom.c_str(), false, false))
        store.setDndUntil(notify::dndUntilFor(DndPreset::Custom, now, utcOffset,
                                              st.dndCustomMinutes));
    cui_box_end(ui);
}

void drawScopes(cui_ctx *ui, State &st, notify::Center *center,
                ApiWrap &api, bool mock) {
    section(ui, "Notifications for chats");
    const char *const names[] = {"Private chats", "Groups", "Channels"};
    for (int i = 0; i < 3; i++) {
        notify::ScopeNotify sc = center ? center->scopes[i] : notify::ScopeNotify{};
        bool on = sc.muteUntil == 0;
        bool preview = sc.showPreview;
        size_t nExc = st.exceptions[i].size();
        std::string exc = nExc == 0 ? std::string("No exceptions")
                          : std::to_string(nExc) +
                                (nExc == 1 ? " exception" : " exceptions");
        std::string title = names[i];
        bool changed = toggle(ui, title.c_str(), &on,
                              st.exceptionsLoaded[i] ? exc.c_str() : nullptr);
        std::string pv = std::string("Message preview — ") + names[i];
        changed |= toggle(ui, pv.c_str(), &preview);
        if (changed) {
            int64_t mute = on ? 0 : -1;
            if (center) {
                center->scopes[i].known = true;
                center->scopes[i].muteUntil = on ? 0 : INT64_MAX;
                center->scopes[i].showPreview = preview;
            }
            if (!mock)
                track(st, api,
                      notify::setScopeRequest((notify::Scope)i, mute, preview,
                                              sc.soundId, sc.disableMentions),
                      kOpScopeNotify, i);
        }
    }
}

void drawExceptions(cui_ctx *ui, State &st, data::Session &session,
                    notify::Center *center, ApiWrap &api, bool mock) {
    const char *const names[] = {"Private", "Groups", "Channels"};
    cui_segmented_opts so{};
    so.full_width = true;
    cui_segmented_ex(ui, "exceptions-scope", names, 3, &st.exceptionsScope, &so);
    int s = st.exceptionsScope;
    if (!st.exceptionsRequested[s]) {
        st.exceptionsRequested[s] = true;
        if (!mock)
            track(st, api, notify::exceptionsRequest((notify::Scope)s), kOpExceptions, s);
    }
    if (!st.exceptionsLoaded[s]) {
        note(ui, "Loading…");
        return;
    }
    if (st.exceptions[s].empty())
        note(ui, "No exceptions. Chats with their own notification settings "
                 "appear here.");
    int64_t now = (int64_t)std::time(nullptr);
    int64_t reset = 0;
    for (int64_t id : st.exceptions[s]) {
        const data::Chat *c = session.chat(id);
        std::string state = "Custom";
        if (c && c->mute == data::Chat::Mute::Muted) {
            int64_t left = c->muteUntil - now;
            if (c->muteUntil == 0 || left > 365LL * 86400)
                state = "Muted";
            else if (left <= 0)
                state = "Unmuted";
            else if (left < 3600)
                state = "Muted for " + std::to_string((left + 59) / 60) + " min";
            else if (left < 2 * 86400)
                state = "Muted for " + std::to_string((left + 1799) / 3600) + " h";
            else
                state = "Muted for " + std::to_string((left + 43199) / 86400) + " days";
        }
        else if (c && c->mute == data::Chat::Mute::Unmuted)
            state = "Always notify";
        row(ui, chatName(session, id).c_str(), state, "");
        rowBegin(ui);
        for (const notify::MutePreset &p : notify::mutePresets()) {
            if (p.seconds == 0) continue;
            if (p.seconds != 3600 && p.seconds != 8 * 3600 && p.seconds != -1) continue;
            const char *short_ = p.seconds == 3600 ? "1h" : p.seconds == -1 ? "Mute" : "8h";
            if (smallButton(ui, short_)) {
                if (data::Chat *mc = session.chat(id)) {
                    mc->mute = data::Chat::Mute::Muted;
                    mc->muteUntil = p.seconds < 0 ? 0 : now + p.seconds;
                }
                if (center) {
                    notify::ChatNotify &cn = center->chats[id];
                    cn.known = true;
                    cn.useDefaultMute = false;
                    cn.muteUntil = p.seconds < 0 ? INT64_MAX : now + p.seconds;
                }
                if (!mock) track(st, api, notify::chatMuteRequest(id, p.seconds), kOpChatNotify, id);
            }
        }
        if (smallButton(ui, "Unmute")) {
            if (data::Chat *mc = session.chat(id)) {
                mc->mute = data::Chat::Mute::Unmuted;
                mc->muteUntil = 0;
            }
            if (center) {
                notify::ChatNotify &cn = center->chats[id];
                cn.known = true;
                cn.useDefaultMute = false;
                cn.muteUntil = 0;
            }
            if (!mock) track(st, api, notify::chatMuteRequest(id, 0), kOpChatNotify, id);
        }
        if (smallButton(ui, "Remove exception")) reset = id;
        cui_box_end(ui);
    }
    if (reset) {
        if (data::Chat *mc = session.chat(reset)) {
            mc->mute = data::Chat::Mute::Unknown;
            mc->muteUntil = 0;
        }
        if (center) center->chats.erase(reset);
        if (!mock) track(st, api, notify::chatResetRequest(reset), kOpChatNotify, reset);
        auto &v = st.exceptions[s];
        v.erase(std::remove(v.begin(), v.end(), reset), v.end());
    }
    note(ui, st.notifyStatus);
}

}  // namespace telim::settingsx
