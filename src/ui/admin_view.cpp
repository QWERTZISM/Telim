// Telim — groups and channels administration, screens (batch 6).
// See admin_view.h.
#include "admin_view.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <ctime>

#include <cui/cui_icons.h>

namespace telim::admin {

namespace {

constexpr float kSheetWidth = 400;

int64_t now() { return (int64_t)std::time(nullptr); }

void txt(cui_ctx *ui, const std::string &s, float size, cui_color color,
         cui_font font = CUI_FONT_BODY, bool nowrap = true) {
    cui_text_opts o{};
    o.font = font;
    o.size = size;
    o.color = color;
    o.nowrap = nowrap;
    o.width = CUI_FILL;
    cui_text_ex(ui, s.c_str(), &o);
}

std::string lower(std::string s) {
    for (char &c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

bool matches(const std::string &name, const char *query) {
    return !*query || lower(name).find(lower(query)) != std::string::npos;
}

// A settings section: a caption above a bordered group of rows.
void sectionBegin(cui_ctx *ui, const char *caption) {
    if (caption && *caption) {
        cui_box cap{};
        cap.pad_left = 12;
        cap.pad_top = 6;
        cui_box_begin(ui, &cap);
        txt(ui, caption, 12, CUI_COLOR_TEXT_SECONDARY, CUI_FONT_MEDIUM);
        cui_box_end(ui);
    }
    cui_box b{};
    b.width = CUI_FILL;
    b.border = 1;
    b.radius = 12;
    b.pad = 4;
    b.gap = 0;
    b.bg = CUI_COLOR_SURFACE;
    cui_box_begin(ui, &b);
}
void sectionEnd(cui_ctx *ui) { cui_box_end(ui); }

void note(cui_ctx *ui, const std::string &s) {
    cui_box b{};
    b.pad_x = 12;
    b.pad_y = 2;
    b.width = CUI_FILL;
    cui_box_begin(ui, &b);
    txt(ui, s, 12, CUI_COLOR_TEXT_SECONDARY, CUI_FONT_BODY, false);
    cui_box_end(ui);
}

bool navRow(cui_ctx *ui, const char *icon, const std::string &label,
            const std::string &value = {}, const std::string &subtitle = {}) {
    cui_list_item_opts o{};
    o.icon = icon;
    o.trailing = value.empty() ? nullptr : value.c_str();
    o.subtitle = subtitle.empty() ? nullptr : subtitle.c_str();
    return cui_list_item_ex(ui, label.c_str(), &o);
}

bool personRow(cui_ctx *ui, const std::string &name, const std::string &subtitle,
               const std::string &trailing = {}) {
    cui_list_item_opts o{};
    o.avatar = name.c_str();
    o.subtitle = subtitle.empty() ? nullptr : subtitle.c_str();
    o.trailing = trailing.empty() ? nullptr : trailing.c_str();
    return cui_list_item_ex(ui, name.c_str(), &o);
}

bool switchRow(cui_ctx *ui, const char *label, bool *value, const char *desc = nullptr,
               bool disabled = false) {
    cui_box b{};
    b.width = CUI_FILL;
    b.pad_x = 12;
    b.pad_y = 8;
    cui_box_begin(ui, &b);
    cui_check_opts o{};
    o.description = desc;
    o.disabled = disabled;
    bool changed = cui_switch_ex(ui, label, value, &o);
    cui_box_end(ui);
    return changed;
}

bool button(cui_ctx *ui, const char *label, cui_button_variant variant,
            bool disabled = false, bool full = false, const char *icon = nullptr,
            bool loading = false) {
    cui_button_opts o{};
    o.variant = variant;
    o.disabled = disabled;
    o.full_width = full;
    o.icon = icon;
    o.loading = loading;
    return cui_button_ex(ui, label, &o);
}

bool linkButton(cui_ctx *ui, const char *icon, const char *label, bool danger = false) {
    cui_button_opts o{};
    o.variant = CUI_BUTTON_GHOST;
    o.icon = icon;
    o.full_width = true;
    if (danger) o.color = CUI_COLOR_DANGER;
    else o.color = CUI_COLOR_ACCENT;
    return cui_button_ex(ui, label, &o);
}

std::string nameOf(const data::Session &s, int64_t id, const std::string &fb = {}) {
    if (const data::Peer *p = s.peer(id); p && !p->name.empty()) return p->name;
    // A private chat's id is the user's id (TDLib; the mock follows it).
    if (const data::Chat *c = s.chat(id); c && c->kind == "Chat" && !c->title.empty()) return c->title;
    if (!fb.empty()) return fb;
    return "User " + std::to_string(id);
}

std::string ago(int64_t t) {
    int64_t d = now() - t;
    if (d < 60) return "just now";
    if (d < 3600) return std::to_string(d / 60) + " min ago";
    if (d < 86400) return std::to_string(d / 3600) + " h ago";
    if (d < 2 * 86400) return "yesterday";
    return std::to_string(d / 86400) + " days ago";
}

std::string clock(int64_t t) {
    time_t tt = (time_t)t;
    struct tm l {};
    localtime_r(&tt, &l);
    static const char *kMon[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                 "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    char b[40];
    std::snprintf(b, sizeof b, "%d %s, %02d:%02d", l.tm_mday, kMon[l.tm_mon], l.tm_hour, l.tm_min);
    return b;
}

MockWorld &world(View &v) { return v.data[v.chatId]; }

void send(View &v, ApiWrap &api, const Json &req, Purpose p, const std::string &label = {},
          const std::string &link = {}) {
    InFlight f;
    f.purpose = p;
    f.chatId = v.chatId;
    f.label = label;
    f.link = link;
    v.inflight[api.client().send(req)] = f;
}

void load(View &v, Screen s, data::Session &session, ApiWrap &api, bool mock) {
    if (mock) return;
    MockWorld &w = world(v);
    const int64_t id = v.chatId;
    switch (s) {
        case Screen::Admins:
            send(v, api, membersRequest(id, "chatMembersFilterAdministrators", ""), Purpose::Admins);
            break;
        case Screen::Removed:
            send(v, api, membersRequest(id, "chatMembersFilterBanned", ""), Purpose::Removed);
            break;
        case Screen::Restricted:
            send(v, api, membersRequest(id, "chatMembersFilterRestricted", ""), Purpose::Restricted);
            break;
        case Screen::Links: {
            int64_t me = session.myUserId();
            send(v, api, linksRequest(id, me, false), Purpose::Links);
            send(v, api, linksRequest(id, me, true), Purpose::RevokedLinks);
            break;
        }
        case Screen::LinkMembers:
            send(v, api, linkMembersRequest(id, v.linkMembersOf), Purpose::LinkMembers, {},
                 v.linkMembersOf);
            break;
        case Screen::Requests:
            send(v, api, joinRequestsRequest(id, "", v.requestSearch), Purpose::Requests);
            break;
        case Screen::Log:
            send(v, api, eventLogRequest(id, v.logSearch, 0, v.logFilter), Purpose::Log);
            break;
        case Screen::Linked:
            send(v, api, suitableDiscussionChatsRequest(), Purpose::Discussion);
            break;
        default:
            break;
    }
    (void)w;
}

void push(View &v, Screen s, data::Session &session, ApiWrap &api, bool mock) {
    v.stack.push_back(s);
    load(v, s, session, api, mock);
}

void pop(View &v) {
    if (!v.stack.empty()) v.stack.pop_back();
    if (v.stack.empty()) v.open = false;
}

void syncEditBuffers(View &v) {
    std::snprintf(v.titleBuf, sizeof v.titleBuf, "%s", v.edit.title.c_str());
    std::snprintf(v.descBuf, sizeof v.descBuf, "%s", v.edit.description.c_str());
    std::snprintf(v.userBuf, sizeof v.userBuf, "%s", v.edit.username.c_str());
    v.photoBuf[0] = 0;
    v.usernameStatus.clear();
    v.lastCheckedUsername = v.edit.username;
    v.wantPublic = !v.edit.username.empty();
}

// Apply a change to the mock world and keep the Session's chat in step.
void mockSaveSettings(View &v, data::Session &session) {
    MockWorld &w = world(v);
    if (!v.edit.photoPath.empty()) v.edit.hasPhoto = true;
    v.edit.photoPath.clear();
    w.settings = v.edit;
    if (data::Chat *c = session.chat(v.chatId)) {
        c->title = w.settings.title;
        c->slowModeDelay = isChannel(w.settings) ? 0 : w.settings.slowModeDelay;
        c->isForum = w.settings.forum;
    }
}

void confirmAsk(View &v, Confirm c, const std::string &subject, int count = 0,
                int64_t userId = 0, const std::string &link = {}) {
    v.confirm = c;
    v.confirmSubject = subject;
    v.confirmCount = count;
    v.confirmUserId = userId;
    v.confirmLink = link;
}

void removeRequest(MockWorld &w, int64_t userId) {
    w.requests.erase(std::remove_if(w.requests.begin(), w.requests.end(),
                                    [&](const data::JoinRequest &r) { return r.userId == userId; }),
                     w.requests.end());
}

void addMemberToSession(data::Session &session, int64_t chatId, int64_t userId,
                        const std::string &name) {
    std::vector<data::Member> ms = session.members(chatId);
    for (const auto &m : ms)
        if (m.userId == userId) return;
    data::Member m;
    m.userId = userId;
    m.name = name;
    m.status = "online";
    ms.push_back(m);
    session.setMembers(chatId, ms, (int64_t)ms.size());
}

}  // namespace

const char *screenTitle(Screen s, bool channel) {
    switch (s) {
        case Screen::Edit: return channel ? "Edit channel" : "Edit group";
        case Screen::ChatType: return channel ? "Channel type" : "Group type";
        case Screen::Permissions: return "Permissions";
        case Screen::Reactions: return "Reactions";
        case Screen::Linked: return channel ? "Discussion" : "Linked channel";
        case Screen::Admins: return "Administrators";
        case Screen::AdminEdit: return "Admin rights";
        case Screen::Removed: return "Removed users";
        case Screen::Restricted: return "Exceptions";
        case Screen::RestrictEdit: return "User permissions";
        case Screen::Links: return "Invite links";
        case Screen::LinkEdit: return "Invite link";
        case Screen::LinkMembers: return "Joined via link";
        case Screen::Requests: return channel ? "Subscriber requests" : "Member requests";
        case Screen::Log: return "Recent actions";
    }
    return "";
}

bool canManage(const data::Chat &chat) {
    return (chat.kind == "Group" || chat.kind == "Channel") &&
           (chat.memberStatus == 2 || chat.memberStatus == 3);
}

void openManage(View &v, const data::Chat &chat, data::Session &session, ApiWrap &api,
                bool mock, Screen start) {
    v.open = true;
    v.chatId = chat.id;
    v.stack.clear();
    v.error.clear();
    v.confirm = Confirm::None;
    v.memberSearch[0] = 0;
    MockWorld &w = v.data[chat.id];
    if (mock) {
        if (!w.settings.loaded) w = mockWorld(chat, session, now());
        w.settings.title = chat.title;
        w.settings.forum = chat.isForum;
    } else {
        w.settings.chatId = chat.id;
        w.settings.title = chat.title;
        w.settings.kind = chat.kind == "Channel"
                              ? ChatKind::Channel
                              : (chat.supergroupId ? ChatKind::Supergroup : ChatKind::BasicGroup);
        w.settings.supergroupId = chat.supergroupId;
        w.settings.basicGroupId = chat.basicGroupId;
        w.settings.isOwner = chat.memberStatus == 3;
        v.loading = !w.settings.loaded;
        send(v, api, getChatRequest(chat.id), Purpose::Chat);
        if (chat.supergroupId) {
            send(v, api, getSupergroupRequest(chat.supergroupId), Purpose::Supergroup);
            send(v, api, supergroupFullInfoRequest(chat.supergroupId), Purpose::FullInfo);
        } else if (chat.basicGroupId) {
            send(v, api, basicGroupFullInfoRequest(chat.basicGroupId), Purpose::FullInfo);
        }
    }
    v.edit = w.settings;
    syncEditBuffers(v);
    v.stack.push_back(Screen::Edit);
    if (start != Screen::Edit) push(v, start, session, api, mock);
}

void openCreate(View &v, ChatKind kind) {
    v.createOpen = true;
    v.create = CreateDraft{};
    v.create.kind = kind;
    v.createStep = kind == ChatKind::Channel ? 1 : 0;
    v.createTitle[0] = v.createDesc[0] = v.createUser[0] = v.createPhoto[0] = 0;
    v.createSearch[0] = 0;
    v.createError.clear();
    v.creating = false;
}

void openJoin(View &v, const std::string &link, data::Session &session, ApiWrap &api, bool mock) {
    v.joinOpen = true;
    v.joinError.clear();
    v.previewLoaded = false;
    v.joining = false;
    std::snprintf(v.joinBuf, sizeof v.joinBuf, "%s", link.c_str());
    v.joinLink = normalizeInviteLink(link);
    if (v.joinLink.empty()) {
        if (!link.empty()) v.joinError = "This isn't an invite link.";
        return;
    }
    if (mock) {
        v.preview = LinkPreview{};
        v.preview.title = "Mountain Trails";
        v.preview.type = "Group";
        v.preview.description = "Trail reports, carpools and gear swaps for weekend hikers.";
        v.preview.memberCount = 214;
        v.preview.memberIds = {101, 102, 103};
        v.preview.createsJoinRequest = v.joinLink.find("Req") != std::string::npos;
        v.previewLoaded = true;
        (void)session;
        return;
    }
    InFlight f;
    f.purpose = Purpose::CheckLink;
    f.link = v.joinLink;
    v.inflight[api.client().send(checkLinkRequest(v.joinLink))] = f;
}

void seedMockPending(View &v, const data::Session &session, int64_t chatId) {
    const data::Chat *c = session.chat(chatId);
    if (!c) return;
    MockWorld &w = v.data[chatId];
    if (!w.settings.loaded) w = mockWorld(*c, session, now());
    Pending p;
    p.count = (int)w.requests.size();
    for (const auto &r : w.requests) p.userIds.push_back(r.userId);
    v.pending[chatId] = p;
}

int pendingCount(const View &v, int64_t chatId) {
    auto it = v.pending.find(chatId);
    return it == v.pending.end() ? 0 : it->second.count;
}

// ------------------------------------------------------------ routing
bool applyFrame(View &v, data::Session &session, const Json &frame) {
    const std::string type = frame.tdType();
    if (type == "updateChatPendingJoinRequests") {
        const Json *id = frame.find("chat_id");
        const Json *p = frame.find("pending_join_requests");
        if (id) v.pending[id->asInt()] = p ? parsePending(*p) : Pending{};
        return false;
    }
    if (type == "updateNewChat") {
        if (const Json *c = frame.find("chat"))
            if (const Json *p = c->find("pending_join_requests"); p && !p->isNull())
                if (const Json *id = c->find("id")) v.pending[id->asInt()] = parsePending(*p);
        return false;
    }
    const Json *ex = frame.find("@extra");
    if (!ex) return false;
    auto it = v.inflight.find(ex->asInt());
    if (it == v.inflight.end()) return false;
    InFlight f = it->second;
    v.inflight.erase(it);
    const bool err = type == "error";
    std::string errText;
    if (err) {
        const Json *m = frame.find("message");
        errText = m ? m->asString() : std::string("unknown error");
    }
    MockWorld &w = v.data[f.chatId];
    const bool editing = v.open && v.chatId == f.chatId;
    switch (f.purpose) {
        case Purpose::Chat:
        case Purpose::Supergroup:
        case Purpose::FullInfo:
            if (err) {
                v.error = errText;
                v.loading = false;
                break;
            }
            if (f.purpose == Purpose::Chat) applyChat(w.settings, frame);
            else if (f.purpose == Purpose::Supergroup) applySupergroup(w.settings, frame);
            else {
                applyFullInfo(w.settings, frame);
                v.loading = false;
                if (w.settings.linkedChatId)
                    if (const data::Chat *lc = session.chat(w.settings.linkedChatId))
                        w.settings.linkedChatTitle = lc->title;
            }
            if (editing) {
                v.edit = w.settings;
                syncEditBuffers(v);
            }
            break;
        case Purpose::Admins:
            if (!err) w.admins = parseAdmins(frame, session);
            else v.toast = "Couldn't load admins: " + errText;
            break;
        case Purpose::Removed:
            if (!err) w.removed = parseRestricted(frame, session);
            else v.toast = "Couldn't load removed users: " + errText;
            break;
        case Purpose::Restricted:
            if (!err) w.restricted = parseRestricted(frame, session);
            else v.toast = "Couldn't load exceptions: " + errText;
            break;
        case Purpose::Links:
        case Purpose::RevokedLinks:
            if (err) {
                v.toast = "Couldn't load invite links: " + errText;
                break;
            }
            {
                const bool revoked = f.purpose == Purpose::RevokedLinks;
                w.links.erase(std::remove_if(w.links.begin(), w.links.end(),
                                             [&](const InviteLink &l) { return l.isRevoked == revoked; }),
                              w.links.end());
                for (const InviteLink &l : parseLinks(frame)) w.links.push_back(l);
                sortLinks(w.links);
            }
            break;
        case Purpose::LinkMembers:
            if (!err) w.linkMembers[f.link] = parseLinkMembers(frame, session);
            else v.toast = "Couldn't load members: " + errText;
            break;
        case Purpose::Requests:
            if (!err) w.requests = parseJoinRequests(frame, session);
            else v.toast = "Couldn't load requests: " + errText;
            break;
        case Purpose::Log:
            if (!err) w.events = parseEvents(frame, session);
            else v.toast = "Couldn't load recent actions: " + errText;
            break;
        case Purpose::Discussion:
            v.discussionCandidates.clear();
            if (!err)
                if (const Json *ids = frame.find("chat_ids"); ids && ids->isArray())
                    for (const Json &x : ids->arr) v.discussionCandidates.push_back(x.asInt());
            break;
        case Purpose::Check:
            if (!err) {
                v.usernameStatus = usernameCheckMessage(type);
                if (v.usernameStatus.empty()) v.usernameStatus = "\x01";  // available
            }
            break;
        case Purpose::LinkSaved:
            if (err) {
                v.toast = "Couldn't save the link: " + errText;
            } else {
                InviteLink nl = parseLink(frame);
                bool found = false;
                for (InviteLink &l : w.links)
                    if (l.link == nl.link) l = nl, found = true;
                if (!found) w.links.push_back(nl);
                sortLinks(w.links);
                v.toast = found ? "Link saved" : "Link created";
            }
            break;
        case Purpose::Revoked:
            if (err) v.toast = "Couldn't revoke the link: " + errText;
            else {
                applyRevoke(w.links, frame);
                v.toast = "Link revoked";
            }
            break;
        case Purpose::Create:
            v.creating = false;
            if (err) {
                v.createError = errText;
                break;
            }
            {
                int64_t id = createdChatId(frame);
                int64_t sg = createdSupergroupId(frame);
                // Photo, members, username: sent by draw() (it owns the
                // client) once the chat id is known.
                v.followUps = afterCreateRequests(v.createdDraft, id, sg);
                v.followChatId = id;
                v.createOpen = false;
                v.openChatId = id;
                v.toast = v.createdDraft.kind == ChatKind::Channel ? "Channel created" : "Group created";
            }
            break;
        case Purpose::CheckLink:
            if (err) {
                v.joinError = errText == "INVITE_HASH_EXPIRED" ? "This invite link has expired."
                                                                : "This invite link isn't valid.";
            } else {
                v.preview = parseLinkPreview(frame);
                v.previewLoaded = true;
                if (v.preview.chatId != 0 && session.chat(v.preview.chatId)) {
                    // Already a member: open the chat instead.
                    v.openChatId = v.preview.chatId;
                    v.joinOpen = false;
                }
            }
            break;
        case Purpose::Join:
            v.joining = false;
            if (err) {
                v.joinError = errText == "INVITE_REQUEST_SENT"
                                  ? std::string()
                                  : "Couldn't join: " + errText;
                if (errText == "INVITE_REQUEST_SENT") {
                    v.toast = "Request sent. You'll join once an admin approves it.";
                    v.joinOpen = false;
                }
            } else if (type == "chatJoinResultDeclined") {
                v.joinError = "Your request to join was declined.";
            } else if (type == "chatJoinResultGuardBotApprovalRequired") {
                v.joinError = "This chat asks a bot to approve new members; open the chat's bot to continue.";
            } else {
                v.joinOpen = false;
                if (type == "chatJoinResultRequestSent") {
                    v.toast = "Request sent. You'll join once an admin approves it.";
                } else {
                    if (const Json *c = frame.find("chat_id")) v.openChatId = c->asInt();
                    v.toast = "Joined";
                }
            }
            break;
        case Purpose::Op:
            if (err) v.toast = "Couldn't " + f.label + ": " + errText;
            break;
    }
    return true;
}

// ------------------------------------------------------------ screens
namespace {

struct Ctx {
    cui_ctx *ui;
    View &v;
    data::Session &session;
    ApiWrap &api;
    bool mock;
    MockWorld &w;
    bool channel;
};

void op(Ctx &c, const Json &req, const std::string &label) {
    send(c.v, c.api, req, Purpose::Op, label);
}

// --------------------------------------------------------- Edit screen
void drawEdit(Ctx &c) {
    View &v = c.v;
    ChatSettings &e = v.edit;
    cui_ctx *ui = c.ui;
    if (v.loading && !e.loaded) {
        cui_spinner_opts so{};
        cui_spinner_ex(ui, 20, &so);
        return;
    }
    if (!v.error.empty() && !e.loaded) {
        note(ui, "Couldn't load the chat settings: " + v.error);
        if (button(ui, "Retry", CUI_BUTTON_SECONDARY)) {
            if (const data::Chat *ch = c.session.chat(v.chatId))
                openManage(v, *ch, c.session, c.api, c.mock);
        }
        return;
    }
    const bool canInfo = e.isOwner || e.myRights.changeInfo;
    // Header: avatar + photo button.
    {
        cui_box r{};
        r.dir = CUI_ROW;
        r.width = CUI_FILL;
        r.gap = 12;
        r.align = CUI_ALIGN_CENTER;
        r.pad = 4;
        cui_box_begin(ui, &r);
        cui_avatar_opts ao{};
        ao.size = 64;
        cui_avatar_ex(ui, e.title.empty() ? "?" : e.title.c_str(), &ao);
        cui_box col{};
        col.width = CUI_FILL;
        col.gap = 4;
        cui_column_begin(ui, &col);
        txt(ui, e.title, 16, CUI_COLOR_FOREGROUND, CUI_FONT_MEDIUM);
        std::string sub = isChannel(e) ? std::to_string(e.memberCount) + " subscribers"
                                       : std::to_string(e.memberCount) + " members";
        txt(ui, sub, 12, CUI_COLOR_TEXT_SECONDARY);
        cui_box_end(ui);
        cui_box_end(ui);
    }
    cui_input_opts io{};
    io.label = isChannel(e) ? "Channel name" : "Group name";
    io.width = CUI_FILL;
    io.disabled = !canInfo;
    if (cui_input_ex(ui, "admin-title", v.titleBuf, sizeof v.titleBuf, &io)) e.title = v.titleBuf;
    cui_input_opts dio{};
    dio.label = "Description (optional)";
    dio.width = CUI_FILL;
    dio.height = 64;
    dio.disabled = !canInfo;
    if (cui_textarea_ex(ui, "admin-desc", v.descBuf, sizeof v.descBuf, &dio)) e.description = v.descBuf;
    cui_input_opts pio{};
    pio.label = "New photo (image file)";
    pio.placeholder = e.hasPhoto ? "Keep the current photo" : "No photo";
    pio.icon = CUI_ICON_CAMERA;
    pio.width = CUI_FILL;
    pio.disabled = !canInfo;
    if (cui_input_ex(ui, "admin-photo", v.photoBuf, sizeof v.photoBuf, &pio)) e.photoPath = v.photoBuf;

    const bool basic = e.kind == ChatKind::BasicGroup;
    sectionBegin(ui, "");
    if (!basic || e.isOwner) {
        std::string type = e.username.empty() ? "Private" : "Public";
        if (navRow(ui, CUI_ICON_LOCK, isChannel(e) ? "Channel type" : "Group type", type))
            push(v, Screen::ChatType, c.session, c.api, c.mock);
    }
    if (!basic) {
        std::string linked = e.linkedChatId
                                 ? (e.linkedChatTitle.empty() ? std::string("Linked") : e.linkedChatTitle)
                                 : std::string("Add");
        if (navRow(ui, CUI_ICON_MESSAGE_SQUARE, isChannel(e) ? "Discussion" : "Linked channel", linked))
            push(v, Screen::Linked, c.session, c.api, c.mock);
    }
    if (navRow(ui, CUI_ICON_SMILE, "Reactions", reactionsLabel(e)))
        push(v, Screen::Reactions, c.session, c.api, c.mock);
    sectionEnd(ui);

    if (isChannel(e)) {
        sectionBegin(ui, "Posts");
        switchRow(ui, "Sign messages", &e.signMessages, "Add the admin's name to each post.");
        if (e.signMessages)
            switchRow(ui, "Show authors' profiles", &e.showAuthorProfiles,
                      "Signatures link to the author's profile.");
        sectionEnd(ui);
    }
    sectionBegin(ui, "Content");
    switchRow(ui, "Restrict saving content", &e.protectedContent,
              "Members can't forward, copy or save messages.");
    if (!basic && !isChannel(e))
        switchRow(ui, "Chat history for new members", &e.allHistoryAvailable,
                  e.allHistoryAvailable ? "Visible: new members see earlier messages."
                                        : "Hidden: new members see messages from when they join.");
    sectionEnd(ui);

    // Batch 7: topics (forum). Supergroups only, owner or an admin who
    // may change the info; turning it on replaces the chat history with
    // the topic list.
    if (!isChannel(e) && (e.isOwner || e.myRights.changeInfo)) {
        sectionBegin(ui, "Topics");
        if (basic) {
            note(ui, "Topics are available in supergroups. A group becomes a supergroup "
                     "when you make it public.");
        } else {
            switchRow(ui, "Topics", &e.forum,
                      e.forum ? "The group is divided into topics created by admins or members."
                              : "Divide the group into topics created by admins or members.");
        }
        sectionEnd(ui);
    }

    sectionBegin(ui, "Manage");
    if (!isChannel(e)) {
        std::string perm = std::to_string(enabledCount(e.permissions, e.forum)) + "/" +
                           std::to_string(totalCount(e.forum));
        if (navRow(ui, CUI_ICON_KEY_ROUND, "Permissions", perm))
            push(v, Screen::Permissions, c.session, c.api, c.mock);
    }
    if (navRow(ui, CUI_ICON_SHIELD, "Administrators",
               std::to_string(c.w.admins.empty() ? e.adminCount : (int)c.w.admins.size())))
        push(v, Screen::Admins, c.session, c.api, c.mock);
    if (navRow(ui, CUI_ICON_LINK, "Invite links",
               std::to_string(std::count_if(c.w.links.begin(), c.w.links.end(),
                                            [](const InviteLink &l) { return !l.isRevoked; }))))
        push(v, Screen::Links, c.session, c.api, c.mock);
    int pend = pendingCount(v, v.chatId);
    if (pend > 0 || !c.w.requests.empty())
        if (navRow(ui, CUI_ICON_USER_PLUS, isChannel(e) ? "Subscriber requests" : "Member requests",
                   std::to_string(std::max(pend, (int)c.w.requests.size()))))
            push(v, Screen::Requests, c.session, c.api, c.mock);
    if (!basic) {
        if (navRow(ui, CUI_ICON_X, "Removed users",
                   std::to_string(c.w.removed.empty() ? e.bannedCount : (int)c.w.removed.size())))
            push(v, Screen::Removed, c.session, c.api, c.mock);
        if (!isChannel(e) &&
            navRow(ui, CUI_ICON_SLIDERS_HORIZONTAL, "Exceptions",
                   std::to_string(c.w.restricted.empty() ? e.restrictedCount
                                                         : (int)c.w.restricted.size())))
            push(v, Screen::Restricted, c.session, c.api, c.mock);
        if (navRow(ui, CUI_ICON_HISTORY, "Recent actions"))
            push(v, Screen::Log, c.session, c.api, c.mock);
    }
    sectionEnd(ui);
}

// Footer of the Edit screen: Cancel / Save (when anything changed).
bool editDirty(const View &v, const MockWorld &w) {
    return !diffRequests(w.settings, v.edit).empty();
}

void saveEdit(Ctx &c) {
    View &v = c.v;
    std::string t = v.edit.title;
    while (!t.empty() && std::isspace((unsigned char)t.back())) t.pop_back();
    if (t.empty()) {
        v.toast = "Enter a name.";
        return;
    }
    if (!v.edit.username.empty()) {
        std::string ue = usernameError(v.edit.username);
        if (!ue.empty()) {
            v.toast = ue;
            return;
        }
    }
    if (c.mock) {
        mockSaveSettings(v, c.session);
    } else {
        for (const Json &r : diffRequests(c.w.settings, v.edit)) op(c, r, "save the changes");
        c.w.settings = v.edit;
        c.w.settings.photoPath.clear();
        if (data::Chat *ch = c.session.chat(v.chatId)) {
            ch->title = v.edit.title;
            if (!isChannel(v.edit) && v.edit.kind != ChatKind::BasicGroup)
                ch->isForum = v.edit.forum;
        }
    }
    v.edit.photoPath.clear();
    v.photoBuf[0] = 0;
    v.toast = "Changes saved";
}

// ----------------------------------------------------- Chat type screen
void drawChatType(Ctx &c) {
    View &v = c.v;
    ChatSettings &e = v.edit;
    cui_ctx *ui = c.ui;
    const char *items[] = {isChannel(e) ? "Public channel" : "Public group",
                           isChannel(e) ? "Private channel" : "Private group"};
    sectionBegin(ui, isChannel(e) ? "Channel type" : "Group type");
    cui_box b{};
    b.pad = 8;
    b.width = CUI_FILL;
    cui_box_begin(ui, &b);
    int choice = v.wantPublic ? 0 : 1;
    if (cui_radio_group(ui, "chat-type", items, 2, &choice)) {
        if (choice == 1) {
            if (!e.username.empty()) confirmAsk(v, Confirm::MakePrivate, e.username);
            else v.wantPublic = false;
        } else {
            v.wantPublic = true;
        }
    }
    choice = v.wantPublic ? 0 : 1;
    cui_box_end(ui);
    sectionEnd(ui);
    note(ui, isChannel(e) ? "Public channels can be found in search; anyone can join."
                          : "Public groups can be found in search; anyone can join and see the history.");
    if (choice == 0) {
        cui_input_opts io{};
        io.label = "Public link";
        io.prefix = "t.me/";
        io.width = CUI_FILL;
        std::string err = v.userBuf[0] ? usernameError(v.userBuf) : std::string();
        if (err.empty() && !v.usernameStatus.empty() && v.usernameStatus != "\x01")
            err = v.usernameStatus;
        io.error = err.empty() ? nullptr : err.c_str();
        io.hint = err.empty() && v.usernameStatus == "\x01" ? "This link is available." : nullptr;
        if (cui_input_ex(ui, "admin-username", v.userBuf, sizeof v.userBuf, &io)) {
            e.username = v.userBuf;
            v.usernameStatus.clear();
            v.usernameEditedAt = (double)now();
        }
        // Check with the server once the name is valid and settled.
        if (!c.mock && v.userBuf[0] && usernameError(v.userBuf).empty() &&
            v.lastCheckedUsername != v.userBuf && (double)now() - v.usernameEditedAt >= 1) {
            v.lastCheckedUsername = v.userBuf;
            send(v, c.api, checkUsernameRequest(v.chatId, v.userBuf), Purpose::Check);
        }
        if (c.mock && v.userBuf[0] && usernameError(v.userBuf).empty())
            v.usernameStatus = std::string(v.userBuf) == "telegram" ? "This link is already taken."
                                                                    : "\x01";
    } else {
        sectionBegin(ui, "Invite link");
        const std::string &pl = c.w.settings.primaryLink;
        InviteLink shown;
        shown.link = pl;
        if (navRow(ui, CUI_ICON_LINK, pl.empty() ? std::string("No link yet") : linkTitle(shown)) && !pl.empty())
            cui_set_clipboard_text(ui, pl.c_str()), v.toast = "Link copied";
        sectionEnd(ui);
        if (linkButton(ui, CUI_ICON_LINK, "Manage invite links"))
            push(v, Screen::Links, c.session, c.api, c.mock);
    }
}

// --------------------------------------------------- Permissions screen
void permissionToggles(cui_ctx *ui, Permissions &p, bool forum, const Permissions *cap) {
    bool mediaOpen = false;
    for (const PermissionRow &r : permissionRows(forum)) {
        if (r.media && !mediaOpen) {
            mediaOpen = true;
            sectionEnd(ui);
            sectionBegin(ui, "Send media");
        }
        if (!r.media && mediaOpen) {
            mediaOpen = false;
            sectionEnd(ui);
            sectionBegin(ui, "");
        }
        const bool locked = cap && !(cap->*(r.field));
        bool val = p.*(r.field) && !locked;
        cui_push_id(ui, r.label);
        if (switchRow(ui, r.label, &val, locked ? "Off for everyone in this chat" : nullptr, locked))
            p.*(r.field) = val;
        cui_pop_id(ui);
    }
}

void drawPermissions(Ctx &c) {
    View &v = c.v;
    cui_ctx *ui = c.ui;
    ChatSettings &e = v.edit;
    sectionBegin(ui, "What members can do");
    permissionToggles(ui, e.permissions, e.forum, nullptr);
    sectionEnd(ui);
    if (e.kind != ChatKind::BasicGroup) {
        sectionBegin(ui, "Slow mode");
        cui_box b{};
        b.pad = 10;
        b.width = CUI_FILL;
        b.gap = 6;
        cui_box_begin(ui, &b);
        const auto &steps = slowModeSteps();
        int idx = 0;
        for (size_t i = 0; i < steps.size(); i++)
            if (steps[i] == e.slowModeDelay) idx = (int)i;
        std::vector<std::string> labels;
        for (int s : steps) labels.push_back(slowModeLabel(s));
        std::vector<const char *> ptrs;
        for (auto &l : labels) ptrs.push_back(l.c_str());
        cui_segmented_opts so{};
        so.full_width = true;
        so.size = CUI_SIZE_SM;
        if (cui_segmented_ex(ui, "slow-mode", ptrs.data(), (int)ptrs.size(), &idx, &so))
            e.slowModeDelay = steps[(size_t)idx];
        cui_box_end(ui);
        sectionEnd(ui);
        note(ui, e.slowModeDelay ? "Members can send one message every " +
                                       slowModeLabel(e.slowModeDelay) + "."
                                 : "Members can send messages as often as they like.");
        sectionBegin(ui, "");
        if (navRow(ui, CUI_ICON_SLIDERS_HORIZONTAL, "Exceptions",
                   std::to_string(c.w.restricted.size())))
            push(v, Screen::Restricted, c.session, c.api, c.mock);
        if (navRow(ui, CUI_ICON_X, "Removed users", std::to_string(c.w.removed.size())))
            push(v, Screen::Removed, c.session, c.api, c.mock);
        sectionEnd(ui);
    }
}

// ----------------------------------------------------- Reactions screen
void drawReactions(Ctx &c) {
    View &v = c.v;
    cui_ctx *ui = c.ui;
    ChatSettings &e = v.edit;
    const char *items[] = {"All reactions", "Some reactions", "No reactions"};
    int mode = (int)e.reactions;
    sectionBegin(ui, "Available reactions");
    cui_box b{};
    b.pad = 8;
    b.width = CUI_FILL;
    cui_box_begin(ui, &b);
    if (cui_radio_group(ui, "reactions-mode", items, 3, &mode)) {
        e.reactions = (Reactions)mode;
        if (e.reactions == Reactions::Some && e.reactionEmoji.empty())
            e.reactionEmoji = {defaultReactions()[0], defaultReactions()[2]};
    }
    cui_box_end(ui);
    sectionEnd(ui);
    note(ui, e.reactions == Reactions::All ? "Members can use any emoji reaction."
             : e.reactions == Reactions::None ? "Members can't react to messages."
                                              : "Members can react with the emoji you pick.");
    if (e.reactions == Reactions::Some) {
        sectionBegin(ui, "Allowed");
        cui_box g{};
        g.dir = CUI_ROW;
        g.wrap = true;
        g.gap = 6;
        g.pad = 8;
        g.width = CUI_FILL;
        cui_box_begin(ui, &g);
        for (const std::string &em : defaultReactions()) {
            bool on = std::find(e.reactionEmoji.begin(), e.reactionEmoji.end(), em) !=
                      e.reactionEmoji.end();
            cui_push_id(ui, em.c_str());
            cui_chip_opts co{};
            if (cui_chip_ex(ui, em.c_str(), &on, &co)) {
                if (on) e.reactionEmoji.push_back(em);
                else e.reactionEmoji.erase(std::remove(e.reactionEmoji.begin(), e.reactionEmoji.end(), em),
                                           e.reactionEmoji.end());
            }
            cui_pop_id(ui);
        }
        cui_box_end(ui);
        sectionEnd(ui);
    }
}

// --------------------------------------------------- Linked chat screen
void drawLinked(Ctx &c) {
    View &v = c.v;
    cui_ctx *ui = c.ui;
    ChatSettings &e = v.edit;
    if (e.linkedChatId) {
        sectionBegin(ui, isChannel(e) ? "Discussion group" : "Linked channel");
        std::string t = e.linkedChatTitle.empty() ? std::string("Linked chat") : e.linkedChatTitle;
        personRow(ui, t, isChannel(e) ? "Comments on posts go here" : "Posts appear in this group");
        sectionEnd(ui);
        if (linkButton(ui, CUI_ICON_X, isChannel(e) ? "Unlink group" : "Unlink channel", true)) {
            e.linkedChatId = 0;
            e.linkedChatTitle.clear();
        }
        return;
    }
    note(ui, isChannel(e) ? "Pick a group for comments on your posts. Everything you post is "
                            "forwarded there."
                          : "Only a channel's admins can link it to this group; open the channel "
                            "to link it.");
    if (!isChannel(e)) return;
    sectionBegin(ui, "Your groups");
    std::vector<std::pair<int64_t, std::string>> cands;
    if (c.mock) {
        for (const data::Chat &ch : c.session.chats())
            if (ch.kind == "Group" && ch.id != v.chatId && (ch.memberStatus == 3 || ch.memberStatus == 2))
                cands.push_back({ch.id, ch.title});
    } else {
        for (int64_t id : v.discussionCandidates)
            if (const data::Chat *ch = c.session.chat(id)) cands.push_back({id, ch->title});
    }
    if (cands.empty()) note(ui, "No groups you own can be linked.");
    for (auto &cd : cands) {
        cui_push_id_int(ui, (int)(cd.first & 0x7fffffff));
        if (personRow(ui, cd.second, "Group")) {
            e.linkedChatId = cd.first;
            e.linkedChatTitle = cd.second;
        }
        cui_pop_id(ui);
    }
    sectionEnd(ui);
}

// ------------------------------------------------------- Admins screen
void drawAdmins(Ctx &c) {
    View &v = c.v;
    cui_ctx *ui = c.ui;
    const ChatSettings &s = c.w.settings;
    const bool canAdd = s.isOwner || s.myRights.promoteMembers;
    if (v.pickingAdmin) {
        cui_input_opts io{};
        io.placeholder = "Search members";
        io.icon = CUI_ICON_SEARCH;
        io.width = CUI_FILL;
        io.autofocus = true;
        cui_input_ex(ui, "admin-pick-search", v.memberSearch, sizeof v.memberSearch, &io);
        sectionBegin(ui, "Members");
        for (const data::Member &m : c.session.members(v.chatId)) {
            if (m.role != data::Member::Role::Member || m.isBot || !matches(m.name, v.memberSearch)) continue;
            cui_push_id_int(ui, (int)(m.userId & 0x7fffffff));
            if (personRow(ui, m.name, m.status)) {
                v.adminDraft = AdminEntry{};
                v.adminDraft.userId = m.userId;
                v.adminDraft.name = m.name;
                v.adminDraft.canBeEdited = true;
                v.adminDraft.rights = defaultRights(c.channel);
                v.adminDraftNew = true;
                v.adminTitle[0] = 0;
                v.pickingAdmin = false;
                push(v, Screen::AdminEdit, c.session, c.api, c.mock);
            }
            cui_pop_id(ui);
        }
        sectionEnd(ui);
        if (button(ui, "Cancel", CUI_BUTTON_GHOST)) v.pickingAdmin = false;
        return;
    }
    if (canAdd && linkButton(ui, CUI_ICON_USER_PLUS, "Add admin")) {
        v.pickingAdmin = true;
        v.memberSearch[0] = 0;
    }
    sectionBegin(ui, (std::to_string(c.w.admins.size()) + " administrators").c_str());
    if (c.w.admins.empty()) note(ui, "Loading…");
    for (const AdminEntry &a : c.w.admins) {
        cui_push_id_int(ui, (int)(a.userId & 0x7fffffff));
        std::string badge = a.isOwner ? "Owner" : (a.customTitle.empty() ? "Admin" : a.customTitle);
        if (personRow(ui, a.name, rightsSummary(a.rights, c.channel, a.isOwner), badge) &&
            !a.isOwner) {
            v.adminDraft = a;
            v.adminDraftNew = false;
            std::snprintf(v.adminTitle, sizeof v.adminTitle, "%s", a.customTitle.c_str());
            push(v, Screen::AdminEdit, c.session, c.api, c.mock);
        }
        cui_pop_id(ui);
    }
    sectionEnd(ui);
    note(ui, c.channel ? "Admins can post and manage the channel with the rights you give them."
                       : "Admins help you manage the group. Tap an admin to edit their rights.");
}

void drawAdminEdit(Ctx &c) {
    View &v = c.v;
    cui_ctx *ui = c.ui;
    const ChatSettings &s = c.w.settings;
    AdminEntry &a = v.adminDraft;
    const bool editable = a.canBeEdited && (s.isOwner || s.myRights.promoteMembers);
    {
        cui_box r{};
        r.dir = CUI_ROW;
        r.gap = 12;
        r.align = CUI_ALIGN_CENTER;
        r.pad = 4;
        r.width = CUI_FILL;
        cui_box_begin(ui, &r);
        cui_avatar_opts ao{};
        ao.size = 48;
        cui_avatar_ex(ui, a.name.c_str(), &ao);
        cui_box col{};
        col.width = CUI_FILL;
        cui_column_begin(ui, &col);
        txt(ui, a.name, 15, CUI_COLOR_FOREGROUND, CUI_FONT_MEDIUM);
        txt(ui, v.adminDraftNew ? "New admin" : "Admin", 12, CUI_COLOR_TEXT_SECONDARY);
        cui_box_end(ui);
        cui_box_end(ui);
    }
    sectionBegin(ui, "What can this admin do?");
    for (const RightRow &r : rightRows(c.channel, s.forum)) {
        bool val = a.rights.*(r.field);
        bool can = editable && canGrant(s.myRights, s.isOwner, r.field);
        cui_push_id(ui, r.label);
        if (switchRow(ui, r.label, &val, nullptr, !can)) a.rights.*(r.field) = val;
        cui_pop_id(ui);
    }
    sectionEnd(ui);
    if (!c.channel) {
        cui_input_opts io{};
        io.label = "Custom title";
        io.placeholder = "Admin";
        io.hint = "Shown instead of \"Admin\" next to their messages (16 characters).";
        io.width = CUI_FILL;
        io.disabled = !editable;
        cui_input_ex(ui, "admin-custom-title", v.adminTitle, sizeof v.adminTitle, &io);
    }
    if (!editable) {
        note(ui, "You can't edit this admin's rights.");
        return;
    }
    cui_box f{};
    f.dir = CUI_ROW;
    f.gap = 8;
    f.width = CUI_FILL;
    f.justify = CUI_JUSTIFY_END;
    f.pad_top = 8;
    cui_box_begin(ui, &f);
    if (!v.adminDraftNew) {
        cui_button_opts db{};
        db.variant = CUI_BUTTON_GHOST;
        db.color = CUI_COLOR_DANGER;
        if (cui_button_ex(ui, "Dismiss admin", &db)) confirmAsk(v, Confirm::DismissAdmin, a.name, 0, a.userId);
    }
    cui_spacer(ui);
    bool titleTooLong = (int)std::strlen(v.adminTitle) > kAdminTitleMax;
    if (button(ui, v.adminDraftNew ? "Make admin" : "Save", CUI_BUTTON_PRIMARY, titleTooLong)) {
        a.customTitle = v.adminTitle;
        if (c.mock) {
            bool found = false;
            for (AdminEntry &x : c.w.admins)
                if (x.userId == a.userId) x = a, found = true;
            if (!found) c.w.admins.push_back(a);
            std::vector<data::Member> ms = c.session.members(v.chatId);
            for (auto &m : ms)
                if (m.userId == a.userId) m.role = data::Member::Role::Admin, m.customRank = a.customTitle;
            c.session.setMembers(v.chatId, ms, (int64_t)ms.size());
        } else {
            op(c, promoteRequest(v.chatId, a.userId, a.rights), "save admin rights");
            if (!c.channel) op(c, setAdminTitleRequest(v.chatId, a.userId, a.customTitle), "set the title");
            send(v, c.api, membersRequest(v.chatId, "chatMembersFilterAdministrators", ""), Purpose::Admins);
        }
        v.toast = v.adminDraftNew ? a.name + " is now an admin" : "Admin rights saved";
        pop(v);
    }
    cui_box_end(ui);
}

// ------------------------------------------- Removed / Exceptions screens
void drawRestrictedList(Ctx &c, bool removed) {
    View &v = c.v;
    cui_ctx *ui = c.ui;
    std::vector<RestrictedEntry> &list = removed ? c.w.removed : c.w.restricted;
    if (v.pickingRestrict) {
        cui_input_opts io{};
        io.placeholder = "Search members";
        io.icon = CUI_ICON_SEARCH;
        io.width = CUI_FILL;
        cui_input_ex(ui, "restrict-pick-search", v.memberSearch, sizeof v.memberSearch, &io);
        sectionBegin(ui, "Members");
        for (const data::Member &m : c.session.members(v.chatId)) {
            if (m.role != data::Member::Role::Member || !matches(m.name, v.memberSearch)) continue;
            cui_push_id_int(ui, (int)(m.userId & 0x7fffffff));
            if (personRow(ui, m.name, m.status)) {
                v.pickingRestrict = false;
                if (removed) {
                    confirmAsk(v, Confirm::RemoveUser, m.name, 0, m.userId);
                } else {
                    v.restrictDraft = RestrictedEntry{};
                    v.restrictDraft.userId = m.userId;
                    v.restrictDraft.name = m.name;
                    v.restrictDraft.permissions = c.w.settings.permissions;
                    v.restrictDuration = (int)restrictDurations().size() - 1;
                    push(v, Screen::RestrictEdit, c.session, c.api, c.mock);
                }
            }
            cui_pop_id(ui);
        }
        sectionEnd(ui);
        if (button(ui, "Cancel", CUI_BUTTON_GHOST)) v.pickingRestrict = false;
        return;
    }
    if (linkButton(ui, removed ? CUI_ICON_X : CUI_ICON_PLUS,
                   removed ? "Remove a member" : "Add exception")) {
        v.pickingRestrict = true;
        v.memberSearch[0] = 0;
    }
    if (list.empty()) {
        cui_empty_opts eo{};
        eo.icon = removed ? CUI_ICON_USERS : CUI_ICON_SLIDERS_HORIZONTAL;
        eo.description = removed ? "People removed by admins can't rejoin by invite link."
                                 : "Restrict what specific members can do.";
        cui_empty_state_ex(ui, removed ? "No removed users" : "No exceptions", &eo);
        return;
    }
    sectionBegin(ui, "");
    const int64_t t = now();
    for (const RestrictedEntry &r : list) {
        cui_push_id_int(ui, (int)(r.userId & 0x7fffffff));
        cui_box row{};
        row.dir = CUI_ROW;
        row.width = CUI_FILL;
        row.align = CUI_ALIGN_CENTER;
        cui_box_begin(ui, &row);
        cui_box grow{};
        grow.width = CUI_FILL;
        cui_box_begin(ui, &grow);
        std::string sub = removed ? (r.untilDate ? "Removed · " + untilLabel(r.untilDate, t)
                                                 : std::string("Removed"))
                                  : untilLabel(r.untilDate, t) + " · " +
                                        std::to_string(enabledCount(r.permissions, false)) + "/" +
                                        std::to_string(totalCount(false)) + " allowed";
        bool clicked = personRow(ui, r.name, sub);
        cui_box_end(ui);
        cui_button_opts bo{};
        bo.variant = CUI_BUTTON_GHOST;
        bo.size = CUI_SIZE_SM;
        bo.color = removed ? CUI_COLOR_ACCENT : CUI_COLOR_DANGER;
        if (cui_button_ex(ui, removed ? "Unban" : "Lift", &bo))
            confirmAsk(v, removed ? Confirm::Unban : Confirm::LiftRestrictions, r.name, 0, r.userId);
        cui_box_end(ui);
        if (clicked && !removed) {
            v.restrictDraft = r;
            v.restrictDuration = (int)restrictDurations().size() - 1;
            push(v, Screen::RestrictEdit, c.session, c.api, c.mock);
        }
        cui_pop_id(ui);
    }
    sectionEnd(ui);
}

void drawRestrictEdit(Ctx &c) {
    View &v = c.v;
    cui_ctx *ui = c.ui;
    RestrictedEntry &r = v.restrictDraft;
    txt(ui, r.name, 15, CUI_COLOR_FOREGROUND, CUI_FONT_MEDIUM);
    sectionBegin(ui, "What can this member do?");
    permissionToggles(ui, r.permissions, c.w.settings.forum, &c.w.settings.permissions);
    sectionEnd(ui);
    sectionBegin(ui, "Duration");
    cui_box b{};
    b.pad = 10;
    b.width = CUI_FILL;
    cui_box_begin(ui, &b);
    std::vector<std::string> labels;
    for (int d : restrictDurations()) labels.push_back(durationLabel(d));
    std::vector<const char *> ptrs;
    for (auto &l : labels) ptrs.push_back(l.c_str());
    cui_segmented_opts so{};
    so.full_width = true;
    so.size = CUI_SIZE_SM;
    cui_segmented_ex(ui, "restrict-duration", ptrs.data(), (int)ptrs.size(), &v.restrictDuration, &so);
    cui_box_end(ui);
    sectionEnd(ui);
    cui_box f{};
    f.dir = CUI_ROW;
    f.gap = 8;
    f.width = CUI_FILL;
    f.pad_top = 8;
    cui_box_begin(ui, &f);
    {
        cui_button_opts db{};
        db.variant = CUI_BUTTON_GHOST;
        db.color = CUI_COLOR_DANGER;
        if (cui_button_ex(ui, "Remove from chat", &db)) confirmAsk(v, Confirm::RemoveUser, r.name, 0, r.userId);
    }
    cui_spacer(ui);
    if (button(ui, "Save", CUI_BUTTON_PRIMARY)) {
        int dur = restrictDurations()[(size_t)v.restrictDuration];
        r.untilDate = dur ? now() + dur : 0;
        r.permissions = clampToDefaults(r.permissions, c.w.settings.permissions);
        if (c.mock) {
            bool found = false;
            for (auto &x : c.w.restricted)
                if (x.userId == r.userId) x = r, found = true;
            if (!found) c.w.restricted.push_back(r);
        } else {
            op(c, restrictRequest(v.chatId, r.userId, r.permissions, r.untilDate), "restrict the member");
            send(v, c.api, membersRequest(v.chatId, "chatMembersFilterRestricted", ""), Purpose::Restricted);
        }
        v.toast = "Restrictions saved for " + r.name;
        pop(v);
    }
    cui_box_end(ui);
}

// ------------------------------------------------- Invite links screens
void drawLinks(Ctx &c) {
    View &v = c.v;
    cui_ctx *ui = c.ui;
    const int64_t t = now();
    const InviteLink *primary = nullptr;
    for (const InviteLink &l : c.w.links)
        if (l.isPrimary && !l.isRevoked) primary = &l;
    sectionBegin(ui, "Primary link");
    if (primary) {
        cui_box b{};
        b.pad = 10;
        b.gap = 8;
        b.width = CUI_FILL;
        cui_box_begin(ui, &b);
        cui_box lb{};
        lb.bg = CUI_COLOR_SURFACE_MUTED;
        lb.radius = 10;
        lb.pad = 10;
        lb.width = CUI_FILL;
        cui_box_begin(ui, &lb);
        txt(ui, linkTitle(*primary), 14, CUI_COLOR_FOREGROUND);
        cui_box_end(ui);
        cui_box br{};
        br.dir = CUI_ROW;
        br.gap = 8;
        br.width = CUI_FILL;
        cui_box_begin(ui, &br);
        if (button(ui, "Copy", CUI_BUTTON_PRIMARY, false, false, CUI_ICON_COPY)) {
            cui_set_clipboard_text(ui, primary->link.c_str());
            v.toast = "Link copied";
        }
        if (button(ui, "Revoke", CUI_BUTTON_SECONDARY, false, false, CUI_ICON_REFRESH_CW))
            confirmAsk(v, Confirm::RevokeLink, linkTitle(*primary), 0, 0, primary->link);
        cui_box_end(ui);
        std::string joined = linkSubtitle(*primary, t);
        if (primary->memberCount > 0) {
            cui_button_opts jo{};
            jo.variant = CUI_BUTTON_LINK;
            if (cui_button_ex(ui, joined.c_str(), &jo)) {
                v.linkMembersOf = primary->link;
                push(v, Screen::LinkMembers, c.session, c.api, c.mock);
            }
        } else {
            txt(ui, joined, 12, CUI_COLOR_TEXT_SECONDARY);
        }
        cui_box_end(ui);
    } else {
        note(ui, "No primary link yet.");
    }
    sectionEnd(ui);

    if (linkButton(ui, CUI_ICON_PLUS, "Create a new link")) {
        v.linkDraft = InviteLink{};
        v.linkDraftNew = true;
        v.linkName[0] = 0;
        v.expiryIndex = 3;
        v.limitIndex = 3;
        push(v, Screen::LinkEdit, c.session, c.api, c.mock);
    }
    auto rows = [&](bool revoked) {
        int n = 0;
        for (const InviteLink &l : c.w.links) {
            if (l.isRevoked != revoked || (l.isPrimary && !l.isRevoked)) continue;
            n++;
            cui_push_id(ui, l.link.c_str());
            cui_list_item_opts o{};
            o.icon = revoked ? CUI_ICON_TRASH_2 : (l.createsJoinRequest ? CUI_ICON_USER_PLUS : CUI_ICON_LINK);
            std::string sub = linkSubtitle(l, t);
            o.subtitle = sub.c_str();
            if (cui_list_item_ex(ui, linkTitle(l).c_str(), &o)) {
                if (revoked) {
                    confirmAsk(v, Confirm::DeleteLink, linkTitle(l), 0, 0, l.link);
                } else {
                    v.linkDraft = l;
                    v.linkDraftNew = false;
                    std::snprintf(v.linkName, sizeof v.linkName, "%s", l.name.c_str());
                    // -1: keep the link's own expiry / limit (not a preset).
                    v.expiryIndex = l.expirationDate ? -1 : 3;
                    v.limitIndex = l.memberLimit ? -1 : 3;
                    for (size_t i = 0; i < usageLimitPresets().size(); i++)
                        if (usageLimitPresets()[i] == l.memberLimit) v.limitIndex = (int)i;
                    push(v, Screen::LinkEdit, c.session, c.api, c.mock);
                }
            }
            cui_pop_id(ui);
        }
        return n;
    };
    sectionBegin(ui, "Additional links");
    if (rows(false) == 0) note(ui, "Create links with a name, an expiry date, a usage limit or admin approval.");
    sectionEnd(ui);
    int revokedCount = 0;
    for (const InviteLink &l : c.w.links) revokedCount += l.isRevoked ? 1 : 0;
    if (revokedCount) {
        sectionBegin(ui, "Revoked links");
        rows(true);
        sectionEnd(ui);
        if (linkButton(ui, CUI_ICON_TRASH_2, "Delete all revoked links", true))
            confirmAsk(v, Confirm::DeleteAllRevoked, "", revokedCount);
    }
}

void drawLinkEdit(Ctx &c) {
    View &v = c.v;
    cui_ctx *ui = c.ui;
    InviteLink &l = v.linkDraft;
    if (!v.linkDraftNew) {
        cui_box lb{};
        lb.bg = CUI_COLOR_SURFACE_MUTED;
        lb.radius = 10;
        lb.pad = 10;
        lb.width = CUI_FILL;
        cui_box_begin(ui, &lb);
        txt(ui, l.link, 14, CUI_COLOR_FOREGROUND);
        cui_box_end(ui);
    }
    sectionBegin(ui, "");
    switchRow(ui, "Request admin approval", &l.createsJoinRequest,
              "New members join only after an admin approves them.");
    sectionEnd(ui);
    cui_input_opts io{};
    io.label = "Link name (optional)";
    io.placeholder = "Only admins see it";
    io.width = CUI_FILL;
    cui_input_ex(ui, "link-name", v.linkName, sizeof v.linkName, &io);
    // Presets as a segmented row. A link whose own expiry / limit isn't
    // a preset (index -1) gets it as a leading "current" segment.
    auto segs = [&](const char *caption, const char *id, const std::vector<int> &vals, bool expiry,
                    int *index, const std::string &current) {
        sectionBegin(ui, caption);
        cui_box b{};
        b.pad = 10;
        b.width = CUI_FILL;
        cui_box_begin(ui, &b);
        std::vector<std::string> labels;
        const bool custom = *index < 0;
        if (custom) labels.push_back(current);
        for (int x : vals)
            labels.push_back(expiry ? (x ? durationLabel(x) : std::string("Never"))
                                    : (x ? std::to_string(x) : std::string("No limit")));
        std::vector<const char *> ptrs;
        for (auto &s : labels) ptrs.push_back(s.c_str());
        cui_segmented_opts so{};
        so.full_width = true;
        so.size = CUI_SIZE_SM;
        int shown = custom ? 0 : *index;
        if (cui_segmented_ex(ui, id, ptrs.data(), (int)ptrs.size(), &shown, &so)) {
            if (!custom) *index = shown;
            else if (shown > 0) *index = shown - 1;
        }
        cui_box_end(ui);
        sectionEnd(ui);
    };
    segs("Limit by time", "link-expiry", expiryPresets(), true, &v.expiryIndex,
         l.expirationDate ? clock(l.expirationDate) : std::string());
    if (!l.createsJoinRequest) {
        segs("Limit number of uses", "link-limit", usageLimitPresets(), false, &v.limitIndex,
             std::to_string(l.memberLimit));
    }
    int limit = l.createsJoinRequest ? 0
                : v.limitIndex < 0   ? l.memberLimit
                                     : usageLimitPresets()[(size_t)v.limitIndex];
    std::string err = linkDraftError(v.linkName, limit, l.createsJoinRequest);
    if (!err.empty()) note(ui, err);
    cui_box f{};
    f.dir = CUI_ROW;
    f.gap = 8;
    f.width = CUI_FILL;
    f.pad_top = 8;
    cui_box_begin(ui, &f);
    if (!v.linkDraftNew) {
        cui_button_opts db{};
        db.variant = CUI_BUTTON_GHOST;
        db.color = CUI_COLOR_DANGER;
        if (cui_button_ex(ui, "Revoke link", &db)) confirmAsk(v, Confirm::RevokeLink, linkTitle(l), 0, 0, l.link);
    }
    cui_spacer(ui);
    if (button(ui, v.linkDraftNew ? "Create link" : "Save", CUI_BUTTON_PRIMARY, !err.empty())) {
        int64_t expDate = l.expirationDate;
        if (v.expiryIndex >= 0) {
            int exp = expiryPresets()[(size_t)v.expiryIndex];
            expDate = exp ? now() + exp : 0;
        }
        if (c.mock) {
            l.name = v.linkName;
            l.expirationDate = expDate;
            l.memberLimit = limit;
            if (v.linkDraftNew) {
                char hash[16];
                std::snprintf(hash, sizeof hash, "N3w%07lld", (long long)(now() % 10000000));
                l.link = std::string("https://t.me/+") + hash + "Lk";
                l.date = now();
                l.creatorUserId = 100;
                c.w.links.push_back(l);
            } else {
                for (InviteLink &x : c.w.links)
                    if (x.link == l.link) x = l;
            }
            sortLinks(c.w.links);
            v.toast = v.linkDraftNew ? "Link created" : "Link saved";
        } else if (v.linkDraftNew) {
            send(v, c.api, createLinkRequest(v.chatId, v.linkName, expDate, limit, l.createsJoinRequest),
                 Purpose::LinkSaved);
        } else {
            send(v, c.api,
                 editLinkRequest(v.chatId, l.link, v.linkName, expDate, limit, l.createsJoinRequest),
                 Purpose::LinkSaved);
        }
        pop(v);
    }
    cui_box_end(ui);
    if (!v.linkDraftNew && (l.memberCount > 0 || l.pendingRequests > 0)) {
        sectionBegin(ui, "");
        if (l.memberCount > 0 && navRow(ui, CUI_ICON_USERS, "People who joined", std::to_string(l.memberCount))) {
            v.linkMembersOf = l.link;
            push(v, Screen::LinkMembers, c.session, c.api, c.mock);
        }
        if (l.pendingRequests > 0 &&
            navRow(ui, CUI_ICON_USER_PLUS, "Requests", std::to_string(l.pendingRequests)))
            push(v, Screen::Requests, c.session, c.api, c.mock);
        sectionEnd(ui);
    }
}

void drawLinkMembers(Ctx &c) {
    cui_ctx *ui = c.ui;
    const auto it = c.w.linkMembers.find(c.v.linkMembersOf);
    txt(ui, c.v.linkMembersOf, 12, CUI_COLOR_TEXT_SECONDARY);
    if (it == c.w.linkMembers.end() || it->second.empty()) {
        cui_empty_opts eo{};
        eo.icon = CUI_ICON_USERS;
        eo.description = "People who join with this link show up here.";
        cui_empty_state_ex(ui, c.mock || it != c.w.linkMembers.end() ? "No one joined yet" : "Loading…",
                           &eo);
        return;
    }
    sectionBegin(ui, (std::to_string(it->second.size()) + " joined").c_str());
    for (const LinkMember &m : it->second) {
        cui_push_id_int(ui, (int)(m.userId & 0x7fffffff));
        std::string sub = "Joined " + ago(m.joinedDate);
        if (m.approverUserId) sub += " · approved by " + nameOf(c.session, m.approverUserId);
        personRow(ui, m.name, sub);
        cui_pop_id(ui);
    }
    sectionEnd(ui);
}

// ------------------------------------------------- Join requests screen
void drawRequests(Ctx &c) {
    View &v = c.v;
    cui_ctx *ui = c.ui;
    cui_input_opts io{};
    io.placeholder = "Search requests";
    io.icon = CUI_ICON_SEARCH;
    io.width = CUI_FILL;
    if (cui_input_ex(ui, "requests-search", v.requestSearch, sizeof v.requestSearch, &io) & CUI_SUBMITTED)
        load(v, Screen::Requests, c.session, c.api, c.mock);
    auto &reqs = c.w.requests;
    if (reqs.empty()) {
        cui_empty_opts eo{};
        eo.icon = CUI_ICON_USER_PLUS;
        eo.description = "People who ask to join with a link that needs approval show up here.";
        cui_empty_state_ex(ui, "No requests", &eo);
        return;
    }
    cui_box top{};
    top.dir = CUI_ROW;
    top.gap = 8;
    top.width = CUI_FILL;
    cui_box_begin(ui, &top);
    const std::string title = c.w.settings.title;
    if (button(ui, "Accept all", CUI_BUTTON_SECONDARY, false, false, CUI_ICON_CHECK))
        confirmAsk(v, Confirm::ApproveAll, title, (int)reqs.size());
    if (button(ui, "Dismiss all", CUI_BUTTON_GHOST))
        confirmAsk(v, Confirm::DeclineAll, title, (int)reqs.size());
    cui_box_end(ui);
    sectionBegin(ui, (std::to_string(reqs.size()) + (reqs.size() == 1 ? " request" : " requests")).c_str());
    int64_t decided = 0;
    bool approve = false;
    for (const data::JoinRequest &r : reqs) {
        if (!matches(r.name, v.requestSearch)) continue;
        cui_push_id_int(ui, (int)(r.userId & 0x7fffffff));
        cui_box b{};
        b.width = CUI_FILL;
        b.pad = 8;
        b.gap = 6;
        cui_box_begin(ui, &b);
        cui_box row{};
        row.dir = CUI_ROW;
        row.gap = 10;
        row.align = CUI_ALIGN_CENTER;
        row.width = CUI_FILL;
        cui_box_begin(ui, &row);
        cui_avatar_opts ao{};
        ao.size = 40;
        cui_avatar_ex(ui, r.name.c_str(), &ao);
        cui_box col{};
        col.width = CUI_FILL;
        col.gap = 2;
        cui_column_begin(ui, &col);
        txt(ui, r.name, 14, CUI_COLOR_FOREGROUND, CUI_FONT_MEDIUM);
        txt(ui, "Requested " + ago(r.date), 12, CUI_COLOR_TEXT_SECONDARY);
        cui_box_end(ui);
        cui_box_end(ui);
        if (!r.bio.empty()) txt(ui, r.bio, 13, CUI_COLOR_FOREGROUND, CUI_FONT_BODY, false);
        cui_box br{};
        br.dir = CUI_ROW;
        br.gap = 8;
        cui_box_begin(ui, &br);
        cui_button_opts ab{};
        ab.variant = CUI_BUTTON_PRIMARY;
        ab.size = CUI_SIZE_SM;
        if (cui_button_ex(ui, c.channel ? "Add to channel" : "Add to group", &ab)) decided = r.userId, approve = true;
        cui_button_opts db{};
        db.variant = CUI_BUTTON_SECONDARY;
        db.size = CUI_SIZE_SM;
        if (cui_button_ex(ui, "Dismiss", &db)) decided = r.userId, approve = false;
        cui_box_end(ui);
        cui_box_end(ui);
        cui_pop_id(ui);
    }
    sectionEnd(ui);
    if (decided) {
        std::string name;
        for (const auto &r : reqs)
            if (r.userId == decided) name = r.name;
        if (c.mock) {
            if (approve) addMemberToSession(c.session, v.chatId, decided, name);
        } else {
            op(c, processRequest(v.chatId, decided, approve), approve ? "accept the request" : "dismiss the request");
        }
        removeRequest(c.w, decided);
        Pending &p = v.pending[v.chatId];
        p.count = std::max(0, p.count - 1);
        p.userIds.erase(std::remove(p.userIds.begin(), p.userIds.end(), decided), p.userIds.end());
        v.toast = approve ? name + " joined" : "Request dismissed";
    }
}

// ------------------------------------------------------ Admin log screen
void drawLog(Ctx &c) {
    View &v = c.v;
    cui_ctx *ui = c.ui;
    cui_box top{};
    top.dir = CUI_ROW;
    top.gap = 8;
    top.width = CUI_FILL;
    top.align = CUI_ALIGN_CENTER;
    cui_box_begin(ui, &top);
    cui_box grow{};
    grow.width = CUI_FILL;
    cui_box_begin(ui, &grow);
    cui_input_opts io{};
    io.placeholder = "Search actions";
    io.icon = CUI_ICON_SEARCH;
    io.width = CUI_FILL;
    if (cui_input_ex(ui, "log-search", v.logSearch, sizeof v.logSearch, &io) & CUI_SUBMITTED)
        load(v, Screen::Log, c.session, c.api, c.mock);
    cui_box_end(ui);
    cui_button_opts fo{};
    fo.variant = v.logFilter.all() ? CUI_BUTTON_SECONDARY : CUI_BUTTON_PRIMARY;
    fo.icon = CUI_ICON_FILTER;
    if (cui_button_ex(ui, "Filter", &fo)) v.logFiltersOpen = !v.logFiltersOpen;
    cui_box_end(ui);
    if (v.logFiltersOpen) {
        sectionBegin(ui, "Actions");
        cui_box g{};
        g.dir = CUI_ROW;
        g.wrap = true;
        g.gap = 6;
        g.pad = 8;
        g.width = CUI_FILL;
        cui_box_begin(ui, &g);
        bool changed = false;
        for (int k = 0; k < kEventKinds; k++) {
            cui_push_id_int(ui, k);
            cui_chip_opts co{};
            changed |= cui_chip_ex(ui, eventKindLabel((EventKind)k), &v.logFilter.kinds[k], &co);
            cui_pop_id(ui);
        }
        cui_box_end(ui);
        sectionEnd(ui);
        sectionBegin(ui, "By admin");
        cui_box g2{};
        g2.dir = CUI_ROW;
        g2.wrap = true;
        g2.gap = 6;
        g2.pad = 8;
        g2.width = CUI_FILL;
        cui_box_begin(ui, &g2);
        bool allAdmins = v.logFilter.admins.empty();
        if (cui_chip_ex(ui, "All admins", &allAdmins, nullptr) && allAdmins) {
            v.logFilter.admins.clear();
            changed = true;
        }
        for (const AdminEntry &a : c.w.admins) {
            cui_push_id_int(ui, (int)(a.userId & 0x7fffffff));
            bool on = std::find(v.logFilter.admins.begin(), v.logFilter.admins.end(), a.userId) !=
                      v.logFilter.admins.end();
            if (cui_chip_ex(ui, a.name.c_str(), &on, nullptr)) {
                if (on) v.logFilter.admins.push_back(a.userId);
                else v.logFilter.admins.erase(std::remove(v.logFilter.admins.begin(), v.logFilter.admins.end(), a.userId),
                                              v.logFilter.admins.end());
                changed = true;
            }
            cui_pop_id(ui);
        }
        cui_box_end(ui);
        sectionEnd(ui);
        if (changed && !c.mock) load(v, Screen::Log, c.session, c.api, c.mock);
    }
    std::vector<Event> shown = filterEvents(c.w.events, v.logFilter);
    if (v.logSearch[0] && c.mock) {
        std::vector<Event> f;
        for (const Event &e : shown)
            if (matches(e.text, v.logSearch) || matches(e.detail, v.logSearch)) f.push_back(e);
        shown = f;
    }
    if (shown.empty()) {
        cui_empty_opts eo{};
        eo.icon = CUI_ICON_HISTORY;
        eo.description = "Admin actions from the last 48 hours show up here.";
        cui_empty_state_ex(ui, "No recent actions", &eo);
        return;
    }
    sectionBegin(ui, "");
    for (const Event &e : shown) {
        cui_push_id_int(ui, (int)(e.id & 0x7fffffff));
        cui_box row{};
        row.dir = CUI_ROW;
        row.gap = 10;
        row.pad = 8;
        row.width = CUI_FILL;
        cui_box_begin(ui, &row);
        cui_avatar_opts ao{};
        ao.size = 32;
        cui_avatar_ex(ui, e.actorName.c_str(), &ao);
        cui_box col{};
        col.width = CUI_FILL;
        col.gap = 2;
        cui_column_begin(ui, &col);
        txt(ui, e.text, 13, CUI_COLOR_FOREGROUND, CUI_FONT_BODY, false);
        if (!e.detail.empty()) {
            cui_box q{};
            q.width = CUI_FILL;
            q.pad_left = 8;
            q.border = 0;
            q.bg = CUI_COLOR_SURFACE_MUTED;
            q.radius = 6;
            q.pad = 6;
            cui_box_begin(ui, &q);
            txt(ui, e.detail, 12, CUI_COLOR_TEXT_SECONDARY, CUI_FONT_BODY, false);
            cui_box_end(ui);
        }
        txt(ui, clock(e.date) + " · " + eventKindLabel(e.kind), 11, CUI_COLOR_TEXT_MUTED);
        cui_box_end(ui);
        cui_box_end(ui);
        cui_pop_id(ui);
    }
    sectionEnd(ui);
}

// --------------------------------------------------------- confirmation
void drawConfirm(Ctx &c) {
    View &v = c.v;
    if (v.confirm == Confirm::None) return;
    cui_ctx *ui = c.ui;
    ConfirmText t = confirmText(v.confirm, v.confirmSubject, v.confirmCount);
    bool open = true;
    cui_dialog_opts d{};
    d.width = 380;
    if (cui_dialog_begin(ui, (t.title + "###admin-confirm").c_str(), &open, &d)) {
        txt(ui, t.body, 14, CUI_COLOR_TEXT_SECONDARY, CUI_FONT_BODY, false);
        cui_dialog_footer_begin(ui);
        if (button(ui, "Cancel", CUI_BUTTON_GHOST)) open = false;
        if (button(ui, t.action.c_str(), t.danger ? CUI_BUTTON_DANGER : CUI_BUTTON_PRIMARY)) {
            const int64_t id = v.chatId;
            const int64_t uid = v.confirmUserId;
            MockWorld &w = c.w;
            auto eraseUser = [&](std::vector<RestrictedEntry> &l) {
                l.erase(std::remove_if(l.begin(), l.end(), [&](const RestrictedEntry &r) { return r.userId == uid; }),
                        l.end());
            };
            switch (v.confirm) {
                case Confirm::DismissAdmin:
                    w.admins.erase(std::remove_if(w.admins.begin(), w.admins.end(),
                                                  [&](const AdminEntry &a) { return a.userId == uid; }),
                                   w.admins.end());
                    if (c.mock) {
                        std::vector<data::Member> ms = c.session.members(id);
                        for (auto &m : ms)
                            if (m.userId == uid) m.role = data::Member::Role::Member, m.customRank.clear();
                        c.session.setMembers(id, ms, (int64_t)ms.size());
                    } else {
                        op(c, dismissAdminRequest(id, uid), "dismiss the admin");
                    }
                    v.toast = v.confirmSubject + " is no longer an admin";
                    if (!v.stack.empty() && v.stack.back() == Screen::AdminEdit) pop(v);
                    break;
                case Confirm::RemoveUser: {
                    RestrictedEntry r;
                    r.userId = uid;
                    r.name = v.confirmSubject;
                    r.banned = true;
                    r.isMember = false;
                    eraseUser(w.restricted);
                    eraseUser(w.removed);
                    w.removed.push_back(r);
                    if (c.mock) {
                        std::vector<data::Member> ms = c.session.members(id);
                        ms.erase(std::remove_if(ms.begin(), ms.end(),
                                                [&](const data::Member &m) { return m.userId == uid; }),
                                 ms.end());
                        c.session.setMembers(id, ms, (int64_t)ms.size());
                    } else {
                        op(c, banRequest(id, uid, 0), "remove the member");
                    }
                    v.toast = v.confirmSubject + " was removed";
                    if (!v.stack.empty() && v.stack.back() == Screen::RestrictEdit) pop(v);
                    break;
                }
                case Confirm::Unban:
                    eraseUser(w.removed);
                    if (!c.mock) op(c, unbanRequest(id, uid), "unban the user");
                    v.toast = v.confirmSubject + " was unbanned";
                    break;
                case Confirm::LiftRestrictions:
                    eraseUser(w.restricted);
                    if (!c.mock) op(c, liftRestrictionsRequest(id, uid), "lift the restrictions");
                    v.toast = "Restrictions lifted";
                    break;
                case Confirm::RevokeLink:
                    if (c.mock) {
                        bool wasPrimary = false;
                        for (InviteLink &l : w.links)
                            if (l.link == v.confirmLink) {
                                wasPrimary = l.isPrimary;
                                l.isRevoked = true;
                            }
                        if (wasPrimary) {
                            InviteLink n;
                            n.link = "https://t.me/+R3pl4c3d" + std::to_string(now() % 100000);
                            n.isPrimary = true;
                            n.date = now();
                            n.creatorUserId = 100;
                            w.links.push_back(n);
                            w.settings.primaryLink = n.link;
                            v.edit.primaryLink = n.link;
                        }
                        sortLinks(w.links);
                        v.toast = "Link revoked";
                    } else {
                        send(v, c.api, revokeLinkRequest(id, v.confirmLink), Purpose::Revoked);
                    }
                    if (!v.stack.empty() && v.stack.back() == Screen::LinkEdit) pop(v);
                    break;
                case Confirm::DeleteLink:
                    w.links.erase(std::remove_if(w.links.begin(), w.links.end(),
                                                 [&](const InviteLink &l) { return l.link == v.confirmLink; }),
                                  w.links.end());
                    if (!c.mock) op(c, deleteRevokedLinkRequest(id, v.confirmLink), "delete the link");
                    v.toast = "Link deleted";
                    break;
                case Confirm::DeleteAllRevoked:
                    w.links.erase(std::remove_if(w.links.begin(), w.links.end(),
                                                 [](const InviteLink &l) { return l.isRevoked; }),
                                  w.links.end());
                    if (!c.mock)
                        op(c, deleteAllRevokedRequest(id, c.session.myUserId()), "delete revoked links");
                    v.toast = "Revoked links deleted";
                    break;
                case Confirm::ApproveAll:
                case Confirm::DeclineAll: {
                    bool approve = v.confirm == Confirm::ApproveAll;
                    if (c.mock) {
                        if (approve)
                            for (const auto &r : w.requests) addMemberToSession(c.session, id, r.userId, r.name);
                    } else {
                        op(c, processAllRequest(id, "", approve), approve ? "accept the requests" : "dismiss the requests");
                    }
                    int n = (int)w.requests.size();
                    w.requests.clear();
                    v.pending[id] = Pending{};
                    v.toast = approve ? std::to_string(n) + (n == 1 ? " person joined" : " people joined")
                                      : "Requests dismissed";
                    break;
                }
                case Confirm::MakePrivate:
                    v.wantPublic = false;
                    v.edit.username.clear();
                    v.userBuf[0] = 0;
                    v.lastCheckedUsername.clear();
                    break;
                case Confirm::DiscardChanges:
                    v.edit = w.settings;
                    syncEditBuffers(v);
                    v.open = false;
                    v.stack.clear();
                    break;
                case Confirm::None:
                    break;
            }
            open = false;
        }
        cui_dialog_footer_end(ui);
        cui_dialog_end(ui);
    }
    if (!open) v.confirm = Confirm::None;
}

// -------------------------------------------------------- create box
void drawCreate(cui_ctx *ui, View &v, data::Session &session, ApiWrap &api, bool mock) {
    if (!v.createOpen) return;
    CreateDraft &d = v.create;
    const bool channel = d.kind == ChatKind::Channel;
    const char *title = channel ? "New channel" : (v.createStep == 0 ? "New group · Add members" : "New group");
    cui_dialog_opts o{};
    o.width = 440;
    if (!cui_dialog_begin(ui, (std::string(title) + "###admin-create").c_str(), &v.createOpen, &o)) return;
    if (v.createStep == 0) {
        cui_input_opts io{};
        io.placeholder = "Search contacts";
        io.icon = CUI_ICON_SEARCH;
        io.width = CUI_FILL;
        io.autofocus = true;
        cui_input_ex(ui, "create-search", v.createSearch, sizeof v.createSearch, &io);
        if (!d.members.empty()) {
            cui_box chips{};
            chips.dir = CUI_ROW;
            chips.wrap = true;
            chips.gap = 6;
            chips.width = CUI_FILL;
            cui_box_begin(ui, &chips);
            int64_t drop = 0;
            for (int64_t id : d.members) {
                bool on = true;
                cui_push_id_int(ui, (int)(id & 0x7fffffff));
                if (cui_chip_ex(ui, nameOf(session, id).c_str(), &on, nullptr) && !on) drop = id;
                cui_pop_id(ui);
            }
            if (drop) d.members.erase(std::remove(d.members.begin(), d.members.end(), drop), d.members.end());
            cui_box_end(ui);
        }
        cui_scroll_opts sc{};
        sc.id = "create-members";
        sc.width = CUI_FILL;
        sc.height = CUI_PX(300);
        cui_scroll_begin(ui, &sc);
        for (const data::Chat &ch : session.chats()) {
            if (ch.kind != "Chat" || ch.isSecret() || !matches(ch.title, v.createSearch)) continue;
            bool on = std::find(d.members.begin(), d.members.end(), ch.id) != d.members.end();
            cui_push_id_int(ui, (int)(ch.id & 0x7fffffff));
            cui_list_item_opts lo{};
            lo.avatar = ch.title.c_str();
            lo.subtitle = ch.status.c_str();
            lo.selected = on;
            lo.trailing = on ? "\xE2\x9C\x93" : nullptr;
            if (cui_list_item_ex(ui, ch.title.c_str(), &lo)) {
                if (on) d.members.erase(std::remove(d.members.begin(), d.members.end(), ch.id), d.members.end());
                else d.members.push_back(ch.id);
            }
            cui_pop_id(ui);
        }
        cui_scroll_end(ui);
        cui_dialog_footer_begin(ui);
        txt(ui, std::to_string(d.members.size()) + " selected", 12, CUI_COLOR_TEXT_SECONDARY);
        if (button(ui, "Cancel", CUI_BUTTON_GHOST)) v.createOpen = false;
        if (button(ui, "Next", CUI_BUTTON_PRIMARY, d.members.empty())) v.createStep = 1;
        cui_dialog_footer_end(ui);
        cui_dialog_end(ui);
        return;
    }
    cui_box r{};
    r.dir = CUI_ROW;
    r.gap = 12;
    r.align = CUI_ALIGN_CENTER;
    r.width = CUI_FILL;
    cui_box_begin(ui, &r);
    cui_avatar_opts ao{};
    ao.size = 56;
    cui_avatar_ex(ui, v.createTitle[0] ? v.createTitle : (channel ? "C" : "G"), &ao);
    cui_box col{};
    col.width = CUI_FILL;
    cui_column_begin(ui, &col);
    cui_input_opts io{};
    io.label = channel ? "Channel name" : "Group name";
    io.width = CUI_FILL;
    io.autofocus = true;
    cui_input_ex(ui, "create-title", v.createTitle, sizeof v.createTitle, &io);
    cui_box_end(ui);
    cui_box_end(ui);
    cui_input_opts pio{};
    pio.label = "Photo (optional)";
    pio.placeholder = "Path to an image file";
    pio.icon = CUI_ICON_CAMERA;
    pio.width = CUI_FILL;
    cui_input_ex(ui, "create-photo", v.createPhoto, sizeof v.createPhoto, &pio);
    {
        cui_input_opts dio{};
        dio.label = "Description (optional)";
        dio.width = CUI_FILL;
        dio.height = 56;
        cui_textarea_ex(ui, "create-desc", v.createDesc, sizeof v.createDesc, &dio);
    }
    // Public / private (supergroups and channels; a group with a public
    // link is created as a supergroup).
    const char *items[] = {"Private", "Public"};
    int pub = d.isPublic ? 1 : 0;
    cui_segmented_opts so{};
    so.full_width = true;
    if (cui_segmented_ex(ui, "create-type", items, 2, &pub, &so)) d.isPublic = pub == 1;
    if (d.isPublic) {
        cui_input_opts uio{};
        uio.label = "Public link";
        uio.prefix = "t.me/";
        uio.width = CUI_FILL;
        std::string ue = v.createUser[0] ? usernameError(v.createUser) : std::string();
        uio.error = ue.empty() ? nullptr : ue.c_str();
        cui_input_ex(ui, "create-username", v.createUser, sizeof v.createUser, &uio);
        note(ui, "Anyone can find the " + std::string(channel ? "channel" : "group") +
                     " in search and join.");
    } else {
        note(ui, "People join with an invite link; you can make one after creating it.");
    }
    if (!v.createError.empty()) txt(ui, v.createError, 12, CUI_COLOR_DANGER, CUI_FONT_BODY, false);
    cui_dialog_footer_begin(ui);
    if (!channel && button(ui, "Back", CUI_BUTTON_GHOST)) v.createStep = 0;
    if (channel && button(ui, "Cancel", CUI_BUTTON_GHOST)) v.createOpen = false;
    if (button(ui, "Create", CUI_BUTTON_PRIMARY, false, false, nullptr, v.creating)) {
        d.title = v.createTitle;
        d.description = v.createDesc;
        d.photoPath = v.createPhoto;
        d.username = v.createUser;
        // A group with a public link or a description is a supergroup
        // (basic groups have neither a username nor a description on
        // creation).
        if (d.kind == ChatKind::BasicGroup && (d.isPublic || !d.description.empty()))
            d.kind = ChatKind::Supergroup;
        v.createError = createError(d);
        if (v.createError.empty()) {
            if (mock) {
                data::Chat ch;
                ch.id = -2000 - (int64_t)session.chats().size();
                ch.title = d.title;
                ch.kind = channel ? "Channel" : "Group";
                ch.status = channel ? "1 subscriber" : std::to_string(d.members.size() + 1) + " members";
                ch.memberStatus = 3;
                ch.historyLoaded = true;
                ch.historyAtStart = true;
                ch.lastText = channel ? "Channel created" : "Group created";
                ch.lastTime = "now";
                ch.order = 1LL << 50;
                session.addChat(ch);
                std::vector<data::Member> ms;
                data::Member me;
                me.userId = 100;
                me.name = "You";
                me.role = data::Member::Role::Owner;
                ms.push_back(me);
                for (int64_t id : d.members) {
                    data::Member m;
                    m.userId = id;
                    m.name = nameOf(session, id);
                    if (const data::Chat *pc = session.chat(id)) m.name = pc->title, m.status = pc->status;
                    ms.push_back(m);
                }
                session.setMembers(ch.id, ms, (int64_t)ms.size());
                MockWorld &w = v.data[ch.id];
                w = mockWorld(ch, session, now());
                w.settings.description = d.description;
                w.settings.username = d.isPublic ? d.username : std::string();
                w.removed.clear();
                w.restricted.clear();
                w.requests.clear();
                w.events.clear();
                w.links.resize(1);
                w.links[0].memberCount = 0;
                w.linkMembers.clear();
                w.admins.resize(1);
                w.settings.adminCount = 1;
                w.settings.memberCount = (int)ms.size();
                v.openChatId = ch.id;
                v.createOpen = false;
                v.toast = channel ? "Channel created" : "Group created";
            } else {
                v.creating = true;
                v.createdDraft = d;
                InFlight f;
                f.purpose = Purpose::Create;
                v.inflight[api.client().send(createRequest(d))] = f;
            }
        }
    }
    cui_dialog_footer_end(ui);
    cui_dialog_end(ui);
}

// ------------------------------------------------------- join box
void drawJoin(cui_ctx *ui, View &v, data::Session &session, ApiWrap &api, bool mock) {
    if (!v.joinOpen) return;
    cui_dialog_opts o{};
    o.width = 400;
    const char *title = v.previewLoaded ? (v.preview.type == "Channel" ? "Join channel" : "Join group")
                                        : "Join by link";
    if (!cui_dialog_begin(ui, (std::string(title) + "###admin-join").c_str(), &v.joinOpen, &o)) return;
    if (!v.previewLoaded) {
        cui_input_opts io{};
        io.label = "Invite link";
        io.placeholder = "https://t.me/+…";
        io.width = CUI_FILL;
        io.autofocus = true;
        io.error = v.joinError.empty() ? nullptr : v.joinError.c_str();
        int r = cui_input_ex(ui, "join-link", v.joinBuf, sizeof v.joinBuf, &io);
        bool pending = !v.inflight.empty() && !v.joinLink.empty() && v.joinError.empty();
        cui_dialog_footer_begin(ui);
        if (button(ui, "Cancel", CUI_BUTTON_GHOST)) v.joinOpen = false;
        if (button(ui, "Open", CUI_BUTTON_PRIMARY, !v.joinBuf[0], false, nullptr, pending) ||
            (r & CUI_SUBMITTED))
            openJoin(v, v.joinBuf, session, api, mock);
        cui_dialog_footer_end(ui);
        cui_dialog_end(ui);
        return;
    }
    const LinkPreview &p = v.preview;
    cui_box c{};
    c.width = CUI_FILL;
    c.align = CUI_ALIGN_CENTER;
    c.gap = 6;
    c.pad = 8;
    cui_box_begin(ui, &c);
    cui_avatar_opts ao{};
    ao.size = 76;
    cui_avatar_ex(ui, p.title.c_str(), &ao);
    cui_text_opts to{};
    to.font = CUI_FONT_MEDIUM;
    to.size = 18;
    to.align = CUI_TEXT_CENTER;
    cui_text_ex(ui, p.title.c_str(), &to);
    std::string sub = std::to_string(p.memberCount) + (p.type == "Channel" ? " subscribers" : " members");
    cui_text_opts so{};
    so.size = 13;
    so.color = CUI_COLOR_TEXT_SECONDARY;
    so.align = CUI_TEXT_CENTER;
    cui_text_ex(ui, sub.c_str(), &so);
    if (!p.memberIds.empty()) {
        std::vector<std::string> names;
        for (int64_t id : p.memberIds) names.push_back(nameOf(session, id));
        std::vector<const char *> ptrs;
        for (auto &n : names) ptrs.push_back(n.c_str());
        cui_avatar_group(ui, ptrs.data(), (int)ptrs.size(), 5, 28);
    }
    if (!p.description.empty()) {
        cui_text_opts dd{};
        dd.size = 14;
        dd.align = CUI_TEXT_CENTER;
        dd.width = CUI_FILL;
        cui_text_ex(ui, p.description.c_str(), &dd);
    }
    if (p.createsJoinRequest) {
        cui_text_opts ro{};
        ro.size = 12;
        ro.color = CUI_COLOR_TEXT_SECONDARY;
        ro.align = CUI_TEXT_CENTER;
        ro.width = CUI_FILL;
        cui_text_ex(ui, "An admin has to approve your request.", &ro);
    }
    if (!v.joinError.empty()) txt(ui, v.joinError, 12, CUI_COLOR_DANGER);
    cui_box_end(ui);
    cui_dialog_footer_begin(ui);
    if (button(ui, "Cancel", CUI_BUTTON_GHOST)) v.joinOpen = false;
    if (button(ui, joinButtonLabel(p).c_str(), CUI_BUTTON_PRIMARY, false, false, nullptr, v.joining)) {
        if (mock) {
            if (p.createsJoinRequest) {
                v.toast = "Request sent. You'll join once an admin approves it.";
            } else {
                data::Chat ch;
                ch.id = -3000 - (int64_t)session.chats().size();
                ch.title = p.title;
                ch.kind = p.type == "Channel" ? "Channel" : "Group";
                ch.status = sub;
                ch.memberStatus = 1;
                ch.historyLoaded = true;
                ch.historyAtStart = true;
                ch.lastText = "You joined";
                ch.lastTime = "now";
                ch.order = 1LL << 50;
                session.addChat(ch);
                v.openChatId = ch.id;
                v.toast = "Joined " + p.title;
            }
            v.joinOpen = false;
        } else {
            v.joining = true;
            InFlight f;
            f.purpose = Purpose::Join;
            f.link = v.joinLink;
            v.inflight[api.client().send(joinByLinkRequest(v.joinLink))] = f;
        }
    }
    cui_dialog_footer_end(ui);
    cui_dialog_end(ui);
}

}  // namespace

// ----------------------------------------------------------------- draw
void draw(cui_ctx *ui, View &v, data::Session &session, ApiWrap &api, bool mock) {
    // Follow-ups after a live create (photo, members, username).
    for (const Json &r : v.followUps) {
        InFlight f;
        f.purpose = Purpose::Op;
        f.chatId = v.followChatId;
        f.label = "finish setting up the chat";
        v.inflight[api.client().send(r)] = f;
    }
    v.followUps.clear();
    drawCreate(ui, v, session, api, mock);
    drawJoin(ui, v, session, api, mock);
    if (!v.open || v.stack.empty()) return;
    MockWorld &w = v.data[v.chatId];
    Ctx c{ui, v, session, api, mock, w, isChannel(v.edit)};
    const Screen screen = v.stack.back();
    std::string title = std::string(screenTitle(screen, c.channel)) + "###admin-sheet";
    cui_sheet_opts so{};
    so.side = CUI_SIDE_RIGHT;
    so.size = kSheetWidth;
    so.description = w.settings.title.c_str();
    bool open = true;
    if (cui_sheet_begin(ui, title.c_str(), &open, &so)) {
        // Back to the previous screen (the Edit screen is the root).
        if (v.stack.size() > 1) {
            cui_button_opts bo{};
            bo.variant = CUI_BUTTON_GHOST;
            bo.icon = CUI_ICON_ARROW_LEFT;
            bo.size = CUI_SIZE_SM;
            if (cui_button_ex(ui, screenTitle(v.stack[v.stack.size() - 2], c.channel), &bo)) {
                v.pickingAdmin = v.pickingRestrict = false;
                pop(v);
            }
        }
        const bool settingsScreen = screen == Screen::Edit || screen == Screen::ChatType ||
                                    screen == Screen::Permissions || screen == Screen::Reactions ||
                                    screen == Screen::Linked;
        // The sheet sizes to its content, so the list gets an explicit
        // height: the window minus the sheet header, the Back row and
        // the Save footer.
        const float vh = cui_viewport_size(ui).y;
        float listH = vh - 140 - (v.stack.size() > 1 ? 40.0f : 0.0f) - (settingsScreen ? 60.0f : 0.0f);
        cui_scroll_opts sc{};
        sc.id = "admin-sheet-scroll";
        sc.width = CUI_FILL;
        sc.height = CUI_PX(std::max(200.0f, listH));
        sc.gap = 8;
        sc.fade_edges = true;
        cui_scroll_begin(ui, &sc);
        cui_push_id_int(ui, (int)screen);
        if (!v.stack.empty() && v.stack.back() == screen) switch (screen) {
            case Screen::Edit: drawEdit(c); break;
            case Screen::ChatType: drawChatType(c); break;
            case Screen::Permissions: drawPermissions(c); break;
            case Screen::Reactions: drawReactions(c); break;
            case Screen::Linked: drawLinked(c); break;
            case Screen::Admins: drawAdmins(c); break;
            case Screen::AdminEdit: drawAdminEdit(c); break;
            case Screen::Removed: drawRestrictedList(c, true); break;
            case Screen::Restricted: drawRestrictedList(c, false); break;
            case Screen::RestrictEdit: drawRestrictEdit(c); break;
            case Screen::Links: drawLinks(c); break;
            case Screen::LinkEdit: drawLinkEdit(c); break;
            case Screen::LinkMembers: drawLinkMembers(c); break;
            case Screen::Requests: drawRequests(c); break;
            case Screen::Log: drawLog(c); break;
        }
        cui_pop_id(ui);
        cui_scroll_end(ui);
        // Settings screens share the Edit screen's Save: the edits on
        // Type / Permissions / Reactions / Linked land in the working
        // copy and are sent together.
        if (settingsScreen) {
            const bool dirty = editDirty(v, w) || !v.edit.photoPath.empty();
            cui_box f{};
            f.dir = CUI_ROW;
            f.gap = 8;
            f.width = CUI_FILL;
            f.justify = CUI_JUSTIFY_END;
            f.pad_top = 8;
            cui_box_begin(ui, &f);
            if (button(ui, dirty ? "Cancel" : "Close", CUI_BUTTON_GHOST)) {
                if (dirty) confirmAsk(v, Confirm::DiscardChanges, w.settings.title);
                else open = false;
            }
            if (button(ui, "Save", CUI_BUTTON_PRIMARY, !dirty)) saveEdit(c);
            cui_box_end(ui);
        }
        cui_sheet_end(ui);
    }
    if (!open) {
        if (editDirty(v, w)) {
            confirmAsk(v, Confirm::DiscardChanges, w.settings.title);
        } else {
            v.open = false;
            v.stack.clear();
        }
    }
    drawConfirm(c);
}

bool drawRequestsBar(cui_ctx *ui, View &v, const data::Chat &chat, const data::Session &session) {
    if (!canManage(chat)) return false;
    auto it = v.pending.find(chat.id);
    if (it == v.pending.end() || it->second.count <= 0) return false;
    const Pending &p = it->second;
    cui_box bar{};
    bar.dir = CUI_ROW;
    bar.width = CUI_FILL;
    bar.height = CUI_PX(44);
    bar.align = CUI_ALIGN_CENTER;
    bar.gap = 10;
    bar.pad_x = 16;
    bar.bg = CUI_COLOR_SURFACE;
    bar.border = 0;
    cui_box_begin(ui, &bar);
    std::vector<std::string> names;
    // Names from the loaded requests when the peer isn't cached yet.
    auto wit = v.data.find(chat.id);
    for (size_t i = 0; i < p.userIds.size() && i < 3; i++) {
        std::string fb;
        if (wit != v.data.end())
            for (const auto &r : wit->second.requests)
                if (r.userId == p.userIds[i]) fb = r.name;
        names.push_back(nameOf(session, p.userIds[i], fb));
    }
    std::vector<const char *> ptrs;
    for (auto &n : names) ptrs.push_back(n.c_str());
    if (!ptrs.empty()) cui_avatar_group(ui, ptrs.data(), (int)ptrs.size(), 3, 24);
    txt(ui, pendingBarText(p, session), 14, CUI_COLOR_ACCENT, CUI_FONT_MEDIUM);
    cui_button_opts bo{};
    bo.variant = CUI_BUTTON_SECONDARY;
    bo.size = CUI_SIZE_SM;
    bool clicked = cui_button_ex(ui, "View", &bo);
    cui_box_end(ui);
    cui_separator(ui);
    return clicked;
}

}  // namespace telim::admin
