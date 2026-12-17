// Telim — inspector completeness (batch 4), see inspector.h.
#include "inspector.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

#include <cui/cui_icons.h>

#include "ui/menu.h"

namespace telim::inspector {

namespace {

Json obj(const char *type) {
    Json j = Json::makeObj();
    j.set("@type", Json::makeStr(type));
    return j;
}

Json userSender(int64_t userId) {
    Json s = obj("messageSenderUser");
    s.set("user_id", Json::makeInt(userId));
    return s;
}

int64_t fInt(const Json &o, const char *k) {
    const Json *v = o.find(k);
    return v ? v->asInt() : 0;
}

std::string fStr(const Json &o, const char *k) {
    const Json *v = o.find(k);
    return v ? v->asString() : std::string();
}

bool fBool(const Json &o, const char *k) {
    const Json *v = o.find(k);
    return v && v->type == Json::Type::Bool && v->boolean;
}

std::string lower(std::string s) {
    for (char &c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

int roleRank(Role r) {
    switch (r) {
        case Role::Owner: return 0;
        case Role::Admin: return 1;
        default: return 2;
    }
}

}  // namespace

// ------------------------------------------------------------- members
Role viewerRole(const data::Chat &chat) {
    if (chat.memberStatus == 3) return Role::Owner;   // composer::Member::Creator
    if (chat.memberStatus == 2) return Role::Admin;   // composer::Member::Admin
    return Role::Member;
}

MemberRights memberRights(Role viewer, const data::Member &target,
                          int64_t selfUserId) {
    MemberRights r;
    if (target.userId != 0 && target.userId == selfUserId) return r;
    if (target.role == Role::Owner) return r;
    if (viewer == Role::Owner) {
        r.canKick = true;
        r.canPromote = target.role == Role::Member;
        r.canDemote = target.role == Role::Admin;
    } else if (viewer == Role::Admin) {
        r.canKick = target.role == Role::Member;
    }
    return r;
}

std::vector<data::Member> sortMembers(std::vector<data::Member> members) {
    std::stable_sort(members.begin(), members.end(),
                     [](const data::Member &a, const data::Member &b) {
                         int ra = roleRank(a.role), rb = roleRank(b.role);
                         if (ra != rb) return ra < rb;
                         return lower(a.name) < lower(b.name);
                     });
    return members;
}

std::string roleBadge(const data::Member &m) {
    if (m.role == Role::Member) return "";
    if (!m.customRank.empty()) return m.customRank;
    return m.role == Role::Owner ? "Owner" : "Admin";
}

std::vector<data::Member> filterMembers(const std::vector<data::Member> &all,
                                        const std::string &query,
                                        bool adminsOnly) {
    std::vector<data::Member> out;
    std::string q = lower(query);
    for (const data::Member &m : all) {
        if (adminsOnly && m.role == Role::Member) continue;
        if (!q.empty() && lower(m.name).find(q) == std::string::npos) continue;
        out.push_back(m);
    }
    return sortMembers(std::move(out));
}

void mergeAdministrators(std::vector<data::Member> &members, const Json &admins,
                         const data::Session &session) {
    const Json *arr = admins.find("administrators");
    if (!arr || !arr->isArray()) return;
    for (const Json &a : arr->arr) {
        int64_t uid = fInt(a, "user_id");
        if (uid == 0) continue;
        Role role = fBool(a, "is_owner") ? Role::Owner : Role::Admin;
        std::string title = fStr(a, "custom_title");
        auto it = std::find_if(members.begin(), members.end(),
                               [&](const data::Member &m) { return m.userId == uid; });
        if (it == members.end()) {
            data::Member m;
            m.userId = uid;
            if (const data::Peer *p = session.peer(uid)) {
                m.name = p->name;
                m.status = p->status;
                m.isBot = p->isBot;
            }
            if (m.name.empty()) m.name = "User " + std::to_string(uid);
            m.role = role;
            m.customRank = title;
            members.push_back(std::move(m));
        } else {
            it->role = role;
            if (!title.empty()) it->customRank = title;
        }
    }
}

Json banMemberRequest(int64_t chatId, int64_t userId) {
    Json r = obj("banChatMember");
    r.set("chat_id", Json::makeInt(chatId));
    r.set("member_id", userSender(userId));
    r.set("banned_until_date", Json::makeInt(0));
    r.set("revoke_messages", Json::makeBool(false));
    return r;
}

Json promoteRequest(int64_t chatId, int64_t userId, bool channel) {
    Json rights = obj("chatAdministratorRights");
    auto set = [&](const char *k, bool v) { rights.set(k, Json::makeBool(v)); };
    set("can_manage_chat", true);
    set("can_change_info", true);
    set("can_post_messages", channel);
    set("can_edit_messages", channel);
    set("can_delete_messages", true);
    set("can_invite_users", true);
    set("can_restrict_members", true);
    set("can_pin_messages", !channel);
    set("can_manage_topics", false);
    set("can_promote_members", false);
    set("can_manage_video_chats", true);
    set("can_post_stories", channel);
    set("can_edit_stories", channel);
    set("can_delete_stories", channel);
    set("is_anonymous", false);
    Json status = obj("chatMemberStatusAdministrator");
    status.set("can_be_edited", Json::makeBool(true));
    status.set("rights", rights);
    Json r = obj("setChatMemberStatus");
    r.set("chat_id", Json::makeInt(chatId));
    r.set("member_id", userSender(userId));
    r.set("status", status);
    return r;
}

Json demoteRequest(int64_t chatId, int64_t userId) {
    Json status = obj("chatMemberStatusMember");
    status.set("member_until_date", Json::makeInt(0));
    Json r = obj("setChatMemberStatus");
    r.set("chat_id", Json::makeInt(chatId));
    r.set("member_id", userSender(userId));
    r.set("status", status);
    return r;
}

Json addMembersRequest(int64_t chatId, const std::vector<int64_t> &userIds) {
    Json r = obj("addChatMembers");
    r.set("chat_id", Json::makeInt(chatId));
    Json ids = Json::makeArr();
    for (int64_t id : userIds) ids.push(Json::makeInt(id));
    r.set("user_ids", ids);
    return r;
}

Json administratorsRequest(int64_t chatId) {
    Json r = obj("getChatAdministrators");
    r.set("chat_id", Json::makeInt(chatId));
    return r;
}

Json createInviteLinkRequest(int64_t chatId) {
    Json r = obj("createChatInviteLink");
    r.set("chat_id", Json::makeInt(chatId));
    r.set("name", Json::makeStr(""));
    r.set("expiration_date", Json::makeInt(0));
    r.set("member_limit", Json::makeInt(0));
    r.set("creates_join_request", Json::makeBool(false));
    return r;
}

Json blockUserRequest(int64_t userId, bool blocked) {
    Json r = obj("setMessageSenderBlockList");
    r.set("sender_id", userSender(userId));
    r.set("block_list", blocked ? obj("blockListMain") : Json());
    return r;
}

std::vector<Candidate> addCandidates(const data::Session &session,
                                     int64_t chatId, const std::string &query) {
    std::vector<Candidate> out;
    std::set<int64_t> existing;
    for (const data::Member &m : session.members(chatId)) existing.insert(m.userId);
    std::string q = lower(query);
    for (const data::Chat &c : session.chats()) {
        if (c.kind != "Chat" || c.id == chatId || c.isSecret()) continue;
        if (existing.count(c.id)) continue;
        if (!q.empty() && lower(c.title).find(q) == std::string::npos) continue;
        out.push_back(Candidate{c.id, c.title, c.status});
    }
    std::sort(out.begin(), out.end(), [](const Candidate &a, const Candidate &b) {
        return lower(a.name) < lower(b.name);
    });
    return out;
}

// ------------------------------------------------------- shared media
int gridRows(int count, int columns) {
    if (count <= 0 || columns <= 0) return 0;
    return (count + columns - 1) / columns;
}

const char *mediaTabFilter(int tab) {
    switch (tab) {
        case 1: return "searchMessagesFilterDocument";
        case 2: return "searchMessagesFilterUrl";
        case 3: return "searchMessagesFilterVoiceAndVideoNote";
        default: return "searchMessagesFilterPhotoAndVideo";
    }
}

// ---------------------------------------------------- dangerous actions
std::vector<DangerItem> dangerousActions(const data::Chat &chat) {
    std::vector<DangerItem> out;
    if (chat.kind == "Saved") return out;
    menu::ChatActionRights r = menu::chatActionRights(chat);
    bool privateChat = chat.kind == "Chat" || chat.kind == "Bot";
    if (r.canLeave)
        out.push_back({Danger::Leave,
                       chat.kind == "Channel" ? "Leave channel" : "Leave group"});
    if (r.canDeleteChat || (privateChat && r.canClearHistory))
        out.push_back({Danger::Delete, "Delete chat"});
    if (privateChat && !chat.isSecret())
        out.push_back({Danger::Block,
                       chat.kind == "Bot" ? "Block bot" : "Block user"});
    if (chat.canBeReported) out.push_back({Danger::Report, "Report"});
    return out;
}

std::vector<Tile> quickTiles(const data::Chat &chat) {
    std::vector<Tile> t{Tile::Mute};
    if (chat.kind == "Group" || chat.kind == "Channel") {
        // Add needs invite rights: any member of a basic group may add;
        // supergroups/channels need admin rights (memberStatus 2/3) —
        // unknown status (0) keeps the tile; the server is the judge.
        if (chat.memberStatus == 0 || chat.memberStatus == 2 ||
            chat.memberStatus == 3 || chat.kind == "Group")
            t.push_back(Tile::Add);
    } else if (chat.kind == "Chat" && !chat.isSecret()) {
        t.push_back(Tile::Call);
    }
    t.push_back(Tile::Search);
    return t;
}

// ----------------------------------------------------------------- state
void openMembers(State &st, int64_t chatId, bool adminsOnly) {
    st.membersOpen = true;
    st.chatId = chatId;
    st.search[0] = '\0';
    st.sentQuery = "\x01";
    st.membersTab = adminsOnly ? 1 : 0;
    st.error.clear();
    st.op = State::Op::None;
}

void openAdd(State &st, int64_t chatId) {
    st.addOpen = true;
    st.chatId = chatId;
    st.addSearch[0] = '\0';
    st.addPicked.clear();
    st.inviteLink.clear();
}

void openBlock(State &st, int64_t userId, const std::string &name) {
    st.blockOpen = true;
    st.blockUserId = userId;
    st.blockName = name;
}

bool applyResponse(State &st, data::Session &session, const Json &frame) {
    const Json *ex = frame.find("@extra");
    int64_t extra = ex ? ex->asInt() : 0;
    if (extra == 0) return false;
    const bool isError = frame.tdType() == "error";
    std::string err = isError ? fStr(frame, "message") : std::string();
    if (extra == st.adminsExtra) {
        st.adminsExtra = 0;
        st.loading = false;
        if (isError) {
            st.error = err;
        } else {
            std::vector<data::Member> members = session.members(st.chatId);
            mergeAdministrators(members, frame, session);
            int64_t total = std::max<int64_t>(session.memberTotalCount(st.chatId),
                                              (int64_t)members.size());
            session.setMembers(st.chatId, std::move(members), total);
        }
        return true;
    }
    if (extra == st.opExtra) {
        st.opExtra = 0;
        if (isError) {
            st.toast = "Couldn't change " + st.opName + ": " + err;
        } else {
            std::vector<data::Member> members = session.members(st.chatId);
            int64_t total = session.memberTotalCount(st.chatId);
            for (auto it = members.begin(); it != members.end(); ++it) {
                if (it->userId != st.opUserId) continue;
                if (st.op == State::Op::Kick) {
                    members.erase(it);
                    if (total > 0) total--;
                } else if (st.op == State::Op::Promote) {
                    it->role = Role::Admin;
                } else if (st.op == State::Op::Demote) {
                    it->role = Role::Member;
                    it->customRank.clear();
                }
                break;
            }
            session.setMembers(st.chatId, std::move(members), total);
            st.toast = st.op == State::Op::Kick      ? st.opName + " was removed"
                       : st.op == State::Op::Promote ? st.opName + " is now an admin"
                                                     : st.opName + " is no longer an admin";
        }
        st.op = State::Op::None;
        return true;
    }
    if (extra == st.addExtra) {
        st.addExtra = 0;
        if (isError) {
            st.toast = "Couldn't add members: " + err;
        } else {
            const Json *failed = frame.find("failed_to_add_members");
            size_t nFailed = failed && failed->isArray() ? failed->arr.size() : 0;
            st.toast = nFailed == 0 ? "Members added"
                                    : std::to_string(nFailed) +
                                          " couldn't be added (privacy settings)";
            st.addOpen = false;
        }
        return true;
    }
    if (extra == st.inviteExtra) {
        st.inviteExtra = 0;
        if (isError) st.toast = "Couldn't create an invite link: " + err;
        else st.inviteLink = fStr(frame, "invite_link");
        return true;
    }
    if (extra == st.blockExtra) {
        st.blockExtra = 0;
        st.toast = isError ? "Couldn't block: " + err : st.blockName + " is blocked";
        return true;
    }
    if (extra == st.searchExtra) {
        st.searchExtra = 0;
        st.loading = false;
        if (isError) st.error = err;
        return false;  // ApiWrap still routes the chatMembers page
    }
    return false;
}

// ------------------------------------------------------------------- draw
namespace {

void text(cui_ctx *ui, const std::string &s, float size, cui_color color,
          cui_font font = CUI_FONT_BODY, bool nowrap = true) {
    cui_text_opts o{};
    o.font = font;
    o.size = size;
    o.color = color;
    o.nowrap = nowrap;
    o.width = CUI_FILL;
    cui_text_ex(ui, s.c_str(), &o);
}

void badge(cui_ctx *ui, const std::string &label) {
    cui_badge_opts bo{};
    bo.tone = CUI_TONE_ACCENT;
    cui_badge_ex(ui, label.c_str(), &bo);
}

}  // namespace

int64_t drawDialogs(cui_ctx *ui, State &st, data::Session &session,
                    ApiWrap &api, bool mock, int &mediaTab,
                    const std::vector<MediaCell> &media, bool mediaLoading) {
    int64_t clickedMedia = 0;
    const data::Chat *chat = session.chat(st.chatId);

    // ---------------------------------------------------- members dialog
    if (st.membersOpen && chat) {
        // Live: search on the server (debounced 300 ms) and load admins
        // for the Admins tab; local filtering keeps the list responsive.
        const double now = cui_time(ui);
        std::string q = st.search;
        if (!mock) {
            if (q != st.sentQuery && now - st.queryChangedAt > 0.3) {
                st.sentQuery = q;
                st.searchExtra = api.requestChatMembersSearch(st.chatId, q, 200);
                st.loading = true;
            }
            if (st.membersTab == 1 && st.adminsExtra == 0 && !st.loading &&
                st.error.empty() && st.sentQuery == q) {
                bool haveAdmins = false;
                for (const auto &m : session.members(st.chatId))
                    haveAdmins = haveAdmins || m.role != Role::Member;
                if (!haveAdmins) {
                    st.adminsExtra = api.client().send(administratorsRequest(st.chatId));
                    st.loading = true;
                }
            }
        }
        cui_dialog_opts d{};
        d.width = 460;
        std::string title = "Members";
        int64_t total = session.memberTotalCount(st.chatId);
        if (total > 0) title += " · " + std::to_string(total);
        if (cui_dialog_begin(ui, title.c_str(), &st.membersOpen, &d)) {
            cui_input_opts io{};
            io.placeholder = "Search members";
            io.icon = CUI_ICON_SEARCH;
            io.width = CUI_FILL;
            io.clearable = true;
            if (cui_search_ex(ui, "members-search", st.search, sizeof st.search, &io) &
                CUI_CHANGED)
                st.queryChangedAt = now;
            const char *tabs[] = {"All", "Admins"};
            cui_segmented_ex(ui, "members-tab", tabs, 2, &st.membersTab, nullptr);
            Role me = viewerRole(*chat);
            if (me != Role::Member) {
                cui_button_opts ab{};
                ab.variant = CUI_BUTTON_GHOST;
                ab.icon = CUI_ICON_USER_PLUS;
                ab.size = CUI_SIZE_SM;
                if (cui_button_ex(ui, "Add members", &ab)) openAdd(st, st.chatId);
            }
            std::vector<data::Member> shown =
                filterMembers(session.members(st.chatId), q, st.membersTab == 1);
            if (st.loading && shown.empty()) {
                cui_spinner_opts so{};
                cui_spinner_ex(ui, 20, &so);
            } else if (!st.error.empty() && shown.empty()) {
                text(ui, "Couldn't load members.", 14, CUI_COLOR_FOREGROUND);
                text(ui, st.error, 12, CUI_COLOR_TEXT_SECONDARY, CUI_FONT_BODY, false);
            } else if (shown.empty()) {
                cui_empty_opts eo{};
                eo.icon = CUI_ICON_USERS;
                eo.description = q.empty() ? "No members loaded yet."
                                           : "No members match this search.";
                cui_empty_state_ex(ui, "No members", &eo);
            }
            cui_scroll_opts sc{};
            sc.id = "members-list";
            sc.width = CUI_FILL;
            sc.height = CUI_PX(360);
            sc.gap = 2;
            cui_scroll_begin(ui, &sc);
            for (const data::Member &m : shown) {
                cui_push_id_int(ui, (int)(m.userId & 0x7fffffff));
                cui_box r{};
                r.dir = CUI_ROW;
                r.width = CUI_FILL;
                r.gap = 10;
                r.align = CUI_ALIGN_CENTER;
                r.pad_y = 4;
                r.pad_x = 2;
                cui_row_begin(ui, &r);
                cui_avatar_opts ao{};
                ao.size = 36;
                ao.status = m.status == "online" ? "online" : nullptr;
                std::string name = m.name.empty() ? "User " + std::to_string(m.userId)
                                                  : m.name;
                cui_avatar_ex(ui, name.c_str(), &ao);
                cui_box tc{};
                tc.width = CUI_FILL;
                tc.gap = 1;
                cui_column_begin(ui, &tc);
                text(ui, name + (m.isBot ? " · bot" : ""), 14, CUI_COLOR_FOREGROUND,
                     CUI_FONT_MEDIUM);
                text(ui, m.status.empty() ? std::string("last seen recently") : m.status,
                     12, m.status == "online" ? CUI_COLOR_SUCCESS : CUI_COLOR_TEXT_SECONDARY);
                cui_box_end(ui);
                std::string b = roleBadge(m);
                if (!b.empty()) badge(ui, b);
                MemberRights mr = memberRights(me, m, session.myUserId());
                if (mr.canKick || mr.canPromote || mr.canDemote) {
                    cui_menu_opts mo{};
                    mo.icon_only = true;
                    mo.variant = CUI_BUTTON_GHOST;
                    if (cui_menu_begin(ui, "Member actions", &mo)) {
                        cui_menu_item_opts io2{};
                        io2.icon = CUI_ICON_SHIELD;
                        if (mr.canPromote && cui_menu_item_ex(ui, "Make admin", &io2)) {
                            st.op = State::Op::Promote;
                            st.opUserId = m.userId;
                            st.opName = name;
                        }
                        if (mr.canDemote &&
                            cui_menu_item_ex(ui, "Remove admin rights", &io2)) {
                            st.op = State::Op::Demote;
                            st.opUserId = m.userId;
                            st.opName = name;
                        }
                        cui_menu_item_opts ko{};
                        ko.danger = true;
                        ko.icon = CUI_ICON_LOG_OUT;
                        if (mr.canKick &&
                            cui_menu_item_ex(ui, "Remove from group", &ko)) {
                            st.op = State::Op::Kick;
                            st.opUserId = m.userId;
                            st.opName = name;
                        }
                        cui_menu_end(ui);
                    }
                }
                cui_box_end(ui);
                cui_pop_id(ui);
            }
            cui_scroll_end(ui);
            if (total > (int64_t)session.members(st.chatId).size() && q.empty())
                text(ui,
                     "Showing " + std::to_string(session.members(st.chatId).size()) +
                         " of " + std::to_string(total) + ". Search to find others.",
                     12, CUI_COLOR_TEXT_SECONDARY);
            cui_dialog_end(ui);
        }
    }

    // ---------------------------------------------- member op confirmation
    if (st.op != State::Op::None && st.opExtra == 0 && chat) {
        bool open = true;
        const char *t = st.op == State::Op::Kick      ? "Remove member?"
                        : st.op == State::Op::Promote ? "Make admin?"
                                                      : "Remove admin rights?";
        cui_dialog_opts d{};
        d.width = 400;
        if (cui_dialog_begin(ui, t, &open, &d)) {
            std::string body =
                st.op == State::Op::Kick
                    ? st.opName + " will be removed from " + chat->title +
                          " and can't rejoin through invite links until unbanned."
                : st.op == State::Op::Promote
                    ? st.opName + " gets the standard admin rights in " +
                          chat->title + ": manage messages, invite and restrict members."
                    : st.opName + " goes back to being a regular member.";
            text(ui, body, 14, CUI_COLOR_TEXT_SECONDARY, CUI_FONT_BODY, false);
            cui_dialog_footer_begin(ui);
            cui_button_opts cb{};
            cb.variant = CUI_BUTTON_GHOST;
            if (cui_button_ex(ui, "Cancel", &cb)) open = false;
            cui_button_opts ok{};
            ok.variant = st.op == State::Op::Kick ? CUI_BUTTON_DANGER : CUI_BUTTON_PRIMARY;
            const char *okLabel = st.op == State::Op::Kick      ? "Remove"
                                  : st.op == State::Op::Promote ? "Make admin"
                                                                : "Remove rights";
            if (cui_button_ex(ui, okLabel, &ok)) {
                if (mock) {
                    // Mock: apply as the server echo would.
                    Json okFrame = Json::makeObj();
                    okFrame.set("@type", Json::makeStr("ok"));
                    st.opExtra = -1;
                    okFrame.set("@extra", Json::makeInt(-1));
                    applyResponse(st, session, okFrame);
                } else {
                    Json req = st.op == State::Op::Kick
                                   ? banMemberRequest(st.chatId, st.opUserId)
                               : st.op == State::Op::Promote
                                   ? promoteRequest(st.chatId, st.opUserId,
                                                    chat->kind == "Channel")
                                   : demoteRequest(st.chatId, st.opUserId);
                    st.opExtra = api.client().send(req);
                }
                open = !mock && st.opExtra == 0 ? false : open;
                if (mock) open = false;
            }
            cui_dialog_footer_end(ui);
            cui_dialog_end(ui);
        }
        if (!open && st.opExtra == 0) st.op = State::Op::None;
    }

    // ------------------------------------------------- add members dialog
    if (st.addOpen && chat) {
        cui_dialog_opts d{};
        d.width = 440;
        d.description = "Pick people from your chats, or share an invite link.";
        if (cui_dialog_begin(ui, "Add members", &st.addOpen, &d)) {
            cui_input_opts io{};
            io.placeholder = "Search contacts";
            io.icon = CUI_ICON_SEARCH;
            io.width = CUI_FILL;
            cui_search_ex(ui, "add-search", st.addSearch, sizeof st.addSearch, &io);
            std::vector<Candidate> cands = addCandidates(session, st.chatId, st.addSearch);
            cui_scroll_opts sc{};
            sc.id = "add-list";
            sc.width = CUI_FILL;
            sc.height = CUI_PX(240);
            cui_scroll_begin(ui, &sc);
            if (cands.empty()) text(ui, "Nobody else to add.", 13, CUI_COLOR_TEXT_SECONDARY);
            for (const Candidate &c : cands) {
                cui_push_id_int(ui, (int)(c.userId & 0x7fffffff));
                cui_box r{};
                r.dir = CUI_ROW;
                r.width = CUI_FILL;
                r.gap = 10;
                r.align = CUI_ALIGN_CENTER;
                r.pad_y = 3;
                cui_row_begin(ui, &r);
                bool picked = st.addPicked.count(c.userId) != 0;
                cui_check_opts ck{};
                if (cui_checkbox_ex(ui, "##pick", &picked, &ck)) {
                    if (picked) st.addPicked.insert(c.userId);
                    else st.addPicked.erase(c.userId);
                }
                cui_avatar_opts ao{};
                ao.size = 32;
                cui_avatar_ex(ui, c.name.c_str(), &ao);
                cui_box tc{};
                tc.width = CUI_FILL;
                cui_column_begin(ui, &tc);
                text(ui, c.name, 14, CUI_COLOR_FOREGROUND, CUI_FONT_MEDIUM);
                text(ui, c.status, 12, CUI_COLOR_TEXT_SECONDARY);
                cui_box_end(ui);
                cui_box_end(ui);
                cui_pop_id(ui);
            }
            cui_scroll_end(ui);
            cui_separator(ui);
            text(ui, "Invite link", 13, CUI_COLOR_FOREGROUND, CUI_FONT_MEDIUM);
            if (!st.inviteLink.empty()) {
                cui_box r{};
                r.dir = CUI_ROW;
                r.width = CUI_FILL;
                r.gap = 8;
                r.align = CUI_ALIGN_CENTER;
                cui_row_begin(ui, &r);
                text(ui, st.inviteLink, 13, CUI_COLOR_ACCENT);
                cui_copy_button(ui, "invite-copy", st.inviteLink.c_str());
                cui_box_end(ui);
            } else {
                cui_button_opts lb{};
                lb.variant = CUI_BUTTON_SECONDARY;
                lb.size = CUI_SIZE_SM;
                lb.icon = CUI_ICON_LINK;
                lb.loading = st.inviteExtra != 0;
                if (cui_button_ex(ui, "Create invite link", &lb) && st.inviteExtra == 0) {
                    if (mock) st.inviteLink = "https://t.me/+mock-invite (mock)";
                    else st.inviteExtra = api.client().send(createInviteLinkRequest(st.chatId));
                }
            }
            cui_dialog_footer_begin(ui);
            cui_button_opts cb{};
            cb.variant = CUI_BUTTON_GHOST;
            if (cui_button_ex(ui, "Cancel", &cb)) st.addOpen = false;
            cui_button_opts ab{};
            ab.variant = CUI_BUTTON_PRIMARY;
            ab.disabled = st.addPicked.empty();
            ab.loading = st.addExtra != 0;
            std::string addLabel = st.addPicked.empty()
                                       ? std::string("Add")
                                       : "Add " + std::to_string(st.addPicked.size());
            if (cui_button_ex(ui, addLabel.c_str(), &ab) && !st.addPicked.empty() &&
                st.addExtra == 0) {
                std::vector<int64_t> ids(st.addPicked.begin(), st.addPicked.end());
                if (mock) {
                    std::vector<data::Member> members = session.members(st.chatId);
                    for (int64_t id : ids) {
                        data::Member m;
                        m.userId = id;
                        if (const data::Chat *pc = session.chat(id)) {
                            m.name = pc->title;
                            m.status = pc->status;
                        }
                        members.push_back(m);
                    }
                    int64_t total = session.memberTotalCount(st.chatId) + (int64_t)ids.size();
                    session.setMembers(st.chatId, std::move(members), total);
                    st.toast = ids.size() == 1 ? "Member added" : "Members added";
                    st.addOpen = false;
                } else {
                    st.addExtra = api.client().send(addMembersRequest(st.chatId, ids));
                }
            }
            cui_dialog_footer_end(ui);
            cui_dialog_end(ui);
        }
    }

    // ------------------------------------------------ shared media View all
    if (st.mediaOpen) {
        cui_dialog_opts d{};
        d.width = 560;
        std::string title = chat ? "Shared media · " + chat->title : "Shared media";
        if (cui_dialog_begin(ui, title.c_str(), &st.mediaOpen, &d)) {
            const char *tabs[] = {"Media", "Files", "Links", "Voice"};
            cui_segmented_ex(ui, "media-all-tab", tabs, 4, &mediaTab, nullptr);
            cui_scroll_opts sc{};
            sc.id = "media-all";
            sc.width = CUI_FILL;
            sc.height = CUI_PX(420);
            sc.gap = 6;
            cui_scroll_begin(ui, &sc);
            if (mediaLoading && media.empty()) {
                cui_spinner_opts so{};
                cui_spinner_ex(ui, 20, &so);
            } else if (media.empty()) {
                cui_empty_opts eo{};
                eo.icon = CUI_ICON_IMAGE;
                eo.description = "Nothing of this kind shared in this chat yet.";
                cui_empty_state_ex(ui, "Nothing here yet", &eo);
            } else if (mediaTab == 0) {
                const int cols = 4;
                for (int r = 0; r < gridRows((int)media.size(), cols); r++) {
                    cui_box row{};
                    row.dir = CUI_ROW;
                    row.width = CUI_FILL;
                    row.gap = 6;
                    cui_row_begin(ui, &row);
                    for (int c = 0; c < cols; c++) {
                        size_t i = (size_t)(r * cols + c);
                        if (i >= media.size()) {
                            cui_box filler{};
                            filler.width = CUI_FILL;
                            cui_box_begin(ui, &filler);
                            cui_box_end(ui);
                            continue;
                        }
                        const MediaCell &m = media[i];
                        std::string id = "media-all-" + std::to_string(m.messageId);
                        cui_card_opts co{};
                        co.id = id.c_str();
                        co.hoverable = true;
                        co.muted = true;
                        co.width = CUI_FILL;
                        co.height = CUI_PX(118);
                        co.pad = 0.01f;
                        if (cui_card_begin(ui, &co)) clickedMedia = m.messageId;
                        if (m.thumb) {
                            cui_image_opts io{};
                            io.width = CUI_FILL;
                            io.height = CUI_FILL;
                            io.radius = 8;
                            cui_image_ex(ui, m.thumb, &io);
                        } else {
                            cui_icon(ui, m.kind == "video" ? CUI_ICON_VIDEO : CUI_ICON_IMAGE,
                                     20, CUI_COLOR_TEXT_SECONDARY);
                        }
                        cui_card_end(ui);
                    }
                    cui_box_end(ui);
                }
            } else {
                for (const MediaCell &m : media) {
                    std::string id = "media-row-" + std::to_string(m.messageId);
                    cui_card_opts co{};
                    co.id = id.c_str();
                    co.hoverable = true;
                    co.muted = true;
                    co.width = CUI_FILL;
                    co.dir = CUI_ROW;
                    co.gap = 10;
                    co.align = CUI_ALIGN_CENTER;
                    co.pad = 8;
                    if (cui_card_begin(ui, &co)) clickedMedia = m.messageId;
                    cui_icon(ui,
                             mediaTab == 1   ? CUI_ICON_FILE
                             : mediaTab == 2 ? CUI_ICON_LINK
                                             : CUI_ICON_MIC,
                             18, CUI_COLOR_ACCENT);
                    text(ui, m.title.empty() ? m.kind : m.title, 13, CUI_COLOR_FOREGROUND);
                    if (m.duration > 0) {
                        char b[16];
                        std::snprintf(b, sizeof b, "%d:%02d", m.duration / 60,
                                      m.duration % 60);
                        cui_muted(ui, b);
                    }
                    cui_card_end(ui);
                }
            }
            cui_scroll_end(ui);
            cui_dialog_end(ui);
        }
    }

    // ------------------------------------------------------- block confirm
    if (st.blockOpen) {
        cui_dialog_opts d{};
        d.width = 400;
        std::string t = "Block " + st.blockName + "?";
        if (cui_dialog_begin(ui, t.c_str(), &st.blockOpen, &d)) {
            text(ui,
                 st.blockName + " won't be able to message or call you, and "
                                "won't see your online status. You can unblock "
                                "them later in Settings › Privacy.",
                 14, CUI_COLOR_TEXT_SECONDARY, CUI_FONT_BODY, false);
            cui_dialog_footer_begin(ui);
            cui_button_opts cb{};
            cb.variant = CUI_BUTTON_GHOST;
            if (cui_button_ex(ui, "Cancel", &cb)) st.blockOpen = false;
            cui_button_opts db{};
            db.variant = CUI_BUTTON_DANGER;
            if (cui_button_ex(ui, "Block", &db)) {
                if (mock) st.toast = st.blockName + " is blocked (mock)";
                else st.blockExtra = api.client().send(blockUserRequest(st.blockUserId, true));
                st.blockOpen = false;
            }
            cui_dialog_footer_end(ui);
            cui_dialog_end(ui);
        }
    }
    return clickedMedia;
}

}  // namespace telim::inspector
