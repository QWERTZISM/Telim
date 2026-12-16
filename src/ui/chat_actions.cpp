// Telim — chat-list actions. See chat_actions.h. Fresh code; no
// tdesktop code.

#include "ui/chat_actions.h"

#include <algorithm>

namespace telim::chat_actions {

namespace {

using menu::MenuAction;

Step step(StepKind kind, int64_t chatId) {
    Step s;
    s.kind = kind;
    s.chatId = chatId;
    return s;
}

// The dialogs sort for pinned chats: order desc, ties by id.
bool pinnedLess(const data::Chat *a, const data::Chat *b) {
    if (a->order != b->order) return a->order > b->order;
    return a->id < b->id;
}

// Local order values for a pinned block (mock mode). TDLib's own
// orders are 63-bit; anything above every unpinned order works here,
// because the dialogs sort puts pinned chats first anyway.
constexpr int64_t kLocalPinnedBase = (int64_t)1 << 40;

int64_t maxPinnedOrder(const data::Session &session, bool archive) {
    int64_t best = 0;
    for (const data::Chat &c : session.chats())
        if (c.pinned && c.archived == archive && !c.removedFromLists)
            best = std::max(best, c.order);
    return best;
}

void clearUnread(data::Chat &c) {
    c.unread = 0;
    c.unreadMentions = 0;
    c.unreadReactions = 0;
    c.unreadPollVotes = 0;
}

}  // namespace

// ---------------------------------------------------------------- plans

Plan planMenuAction(const data::Session &session, int64_t chatId,
                    MenuAction action) {
    Plan plan;
    const data::Chat *chat = session.chat(chatId);
    if (!chat) return plan;
    const menu::ChatActionRights rights = menu::chatActionRights(*chat);
    switch (action) {
        case MenuAction::kArchive:
            if (rights.canArchive)
                plan.push_back(step(StepKind::AddToArchive, chatId));
            break;
        case MenuAction::kUnarchive:
            if (rights.canUnarchive)
                plan.push_back(step(StepKind::AddToMain, chatId));
            break;
        case MenuAction::kMarkRead: {
            // Read everything up to the last message, then the separate
            // counters (mentions / reactions / poll votes are their own
            // unread state in TDLib), then drop a manual unread mark.
            int64_t last = chat->messages.empty() ? chat->lastMessageId
                                                  : chat->messages.back().id;
            if (chat->unread > 0 && last != 0) {
                Step s = step(StepKind::ViewMessages, chatId);
                s.value = last;
                plan.push_back(s);
            }
            if (chat->unreadMentions > 0)
                plan.push_back(step(StepKind::ReadAllMentions, chatId));
            if (chat->unreadReactions > 0)
                plan.push_back(step(StepKind::ReadAllReactions, chatId));
            if (chat->unreadPollVotes > 0)
                plan.push_back(step(StepKind::ReadAllPollVotes, chatId));
            if (chat->markedUnread) {
                Step s = step(StepKind::SetMarkedUnread, chatId);
                s.flag = false;
                plan.push_back(s);
            }
            break;
        }
        case MenuAction::kMarkUnread:
            if (rights.canMarkUnread) {
                Step s = step(StepKind::SetMarkedUnread, chatId);
                s.flag = true;
                plan.push_back(s);
            }
            break;
        case MenuAction::kPin:
        case MenuAction::kUnpin: {
            Step s = step(StepKind::TogglePinned, chatId);
            s.flag = action == MenuAction::kPin;
            s.flag2 = chat->archived;
            if (s.flag != chat->pinned) plan.push_back(s);
            break;
        }
        case MenuAction::kMovePinnedUp:
        case MenuAction::kMovePinnedDown: {
            std::vector<int64_t> order = pinnedOrder(session, chat->archived);
            int delta = action == MenuAction::kMovePinnedUp ? -1 : 1;
            if (movePinned(order, chatId, delta)) {
                Step s = step(StepKind::SetPinnedChats, chatId);
                s.ids = order;
                s.flag2 = chat->archived;
                plan.push_back(s);
            }
            break;
        }
        case MenuAction::kUnmute:
        case MenuAction::kUnmuteAction:
            plan = planMute(chatId, 0);
            break;
        default:
            break;  // destructive (confirmation) or not a list action
    }
    return plan;
}

Plan planMute(int64_t chatId, int64_t seconds) {
    Plan plan;
    if (seconds < -1) return plan;  // -2: nothing picked
    Step s = step(StepKind::SetMute, chatId);
    s.value = seconds;
    plan.push_back(s);
    return plan;
}

int applyPlan(data::Session &session, const Plan &plan, int64_t now) {
    int applied = 0;
    for (const Step &s : plan) {
        if (s.kind == StepKind::SetPinnedChats) {
            // Every pinned chat of that list is either in ids (and gets
            // a fresh order, top first) or no longer pinned.
            const int64_t n = (int64_t)s.ids.size();
            for (const data::Chat &cc : session.chats()) {
                if (cc.archived != s.flag2) continue;
                data::Chat *c = session.chat(cc.id);
                auto it = std::find(s.ids.begin(), s.ids.end(), c->id);
                if (it == s.ids.end()) {
                    c->pinned = false;
                } else {
                    c->pinned = true;
                    c->order = kLocalPinnedBase + (n - (it - s.ids.begin()));
                }
            }
            applied++;
            continue;
        }
        data::Chat *c = session.chat(s.chatId);
        if (!c) continue;
        switch (s.kind) {
            case StepKind::AddToArchive:
                // A chat moved between lists loses its pin (pins are
                // per list).
                c->archived = true;
                c->pinned = false;
                c->removedFromLists = false;
                break;
            case StepKind::AddToMain:
                c->archived = false;
                c->pinned = false;
                c->removedFromLists = false;
                break;
            case StepKind::SetMarkedUnread:
                c->markedUnread = s.flag;
                break;
            case StepKind::ViewMessages:
                c->unread = 0;
                c->lastReadInbox = std::max(c->lastReadInbox, s.value);
                break;
            case StepKind::ReadAllMentions: c->unreadMentions = 0; break;
            case StepKind::ReadAllReactions: c->unreadReactions = 0; break;
            case StepKind::ReadAllPollVotes: c->unreadPollVotes = 0; break;
            case StepKind::DeleteHistory:
                c->messages.clear();
                c->lastText.clear();
                c->lastTime.clear();
                c->lastMessageId = 0;
                c->cloudDraftText.clear();
                clearUnread(*c);
                c->markedUnread = false;
                if (s.flag) {
                    c->removedFromLists = true;
                    c->pinned = false;
                }
                break;
            case StepKind::DeleteChat:
            case StepKind::LeaveChat:
                clearUnread(*c);
                c->markedUnread = false;
                c->pinned = false;
                c->removedFromLists = true;
                break;
            case StepKind::TogglePinned:
                c->pinned = s.flag;
                // A newly pinned chat goes to the top of the pinned block.
                if (s.flag)
                    c->order = std::max(maxPinnedOrder(session, c->archived),
                                        kLocalPinnedBase) + 1;
                break;
            case StepKind::SetMute:
                if (s.value == 0) {
                    c->mute = data::Chat::Mute::Unmuted;
                    c->muteUntil = 0;
                } else {
                    c->mute = data::Chat::Mute::Muted;
                    c->muteUntil = s.value < 0 ? 0 : now + s.value;
                }
                break;
            case StepKind::SetPinnedChats:
                break;  // handled above
        }
        applied++;
    }
    return applied;
}

int expireMutes(data::Session &session, int64_t now) {
    int n = 0;
    for (const data::Chat &cc : session.chats()) {
        if (cc.mute != data::Chat::Mute::Muted || cc.muteUntil == 0 ||
            cc.muteUntil > now)
            continue;
        data::Chat *c = session.chat(cc.id);
        c->mute = data::Chat::Mute::Unmuted;
        c->muteUntil = 0;
        n++;
    }
    return n;
}

std::string toastFor(MenuAction action, const data::Chat &chat) {
    switch (action) {
        case MenuAction::kArchive: return "Chat archived";
        case MenuAction::kUnarchive: return "Chat moved to the chat list";
        case MenuAction::kMarkRead: return "Marked as read";
        case MenuAction::kMarkUnread: return "Marked as unread";
        case MenuAction::kPin: return "Chat pinned";
        case MenuAction::kUnpin: return "Chat unpinned";
        case MenuAction::kUnmute:
        case MenuAction::kUnmuteAction: return "Chat unmuted";
        case MenuAction::kClearHistory: return "History cleared";
        case MenuAction::kDeleteChat: return "Chat deleted";
        case MenuAction::kLeaveChat:
            return chat.kind == "Channel" ? "You left the channel"
                                          : "You left the group";
        case MenuAction::kDeleteForEveryone:
            return chat.kind == "Channel" ? "Channel deleted"
                                          : "Group deleted";
        default: return "";
    }
}

// ---------------------------------------------------------- pinned order

std::vector<int64_t> pinnedOrder(const data::Session &session, bool archive) {
    std::vector<const data::Chat *> pinned;
    for (const data::Chat &c : session.chats())
        if (c.pinned && c.archived == archive && !c.removedFromLists)
            pinned.push_back(&c);
    std::sort(pinned.begin(), pinned.end(), pinnedLess);
    std::vector<int64_t> ids;
    ids.reserve(pinned.size());
    for (const data::Chat *c : pinned) ids.push_back(c->id);
    return ids;
}

bool movePinned(std::vector<int64_t> &order, int64_t chatId, int delta) {
    auto it = std::find(order.begin(), order.end(), chatId);
    if (it == order.end() || delta == 0) return false;
    long idx = (long)(it - order.begin());
    long target = idx + (delta < 0 ? -1 : 1);
    if (target < 0 || target >= (long)order.size()) return false;
    std::swap(order[(size_t)idx], order[(size_t)target]);
    return true;
}

menu::ChatMenuContext menuContextFor(const data::Session &session,
                                     const data::Chat &chat) {
    menu::ChatMenuContext ctx;
    if (!chat.pinned) return ctx;
    std::vector<int64_t> order = pinnedOrder(session, chat.archived);
    auto it = std::find(order.begin(), order.end(), chat.id);
    if (it == order.end()) return ctx;
    ctx.canMovePinnedUp = it != order.begin();
    ctx.canMovePinnedDown = it + 1 != order.end();
    return ctx;
}

// ---------------------------------------------------------- confirmation

ConfirmKind confirmKindFor(MenuAction action) {
    switch (action) {
        case MenuAction::kClearHistory: return ConfirmKind::ClearHistory;
        case MenuAction::kDeleteChat: return ConfirmKind::DeleteChat;
        case MenuAction::kLeaveChat: return ConfirmKind::Leave;
        case MenuAction::kDeleteForEveryone:
            return ConfirmKind::DeleteForEveryone;
        default: return ConfirmKind::None;
    }
}

ConfirmState openConfirm(const data::Chat &chat, ConfirmKind kind) {
    ConfirmState st;
    const menu::ChatActionRights r = menu::chatActionRights(chat);
    bool allowed = false;
    switch (kind) {
        case ConfirmKind::ClearHistory: allowed = r.canClearHistory; break;
        case ConfirmKind::DeleteChat: allowed = r.canDeleteChat; break;
        case ConfirmKind::Leave: allowed = r.canLeave; break;
        case ConfirmKind::DeleteForEveryone:
            allowed = r.canDeleteForEveryone;
            break;
        case ConfirmKind::None: break;
    }
    if (!allowed) return st;
    st.open = true;
    st.kind = kind;
    st.chatId = chat.id;
    st.revokeOffered = (kind == ConfirmKind::ClearHistory ||
                        kind == ConfirmKind::DeleteChat) &&
                       r.canRevoke;
    st.revoke = false;  // explicit opt-in, never the default
    return st;
}

ConfirmText confirmText(const ConfirmState &state, const data::Chat &chat) {
    ConfirmText t;
    const std::string &name = chat.title;
    const bool saved = chat.kind == "Saved";
    const bool channel = chat.kind == "Channel";
    switch (state.kind) {
        case ConfirmKind::ClearHistory:
            t.title = saved ? "Clear Saved Messages?"
                            : "Clear history with " + name + "?";
            t.body = chat.kind == "Group"
                         ? "All messages in this group will be deleted for "
                           "you. Other members keep their copy."
                         : "All messages in this chat will be deleted. The "
                           "chat stays in your list.";
            t.confirmLabel = "Clear history";
            break;
        case ConfirmKind::DeleteChat:
            t.title = saved ? "Delete Saved Messages?"
                            : "Delete chat with " + name + "?";
            t.body = "The chat and all its messages will be removed from "
                     "your chat list. This cannot be undone.";
            t.confirmLabel = "Delete chat";
            break;
        case ConfirmKind::Leave:
            t.title = "Leave " + name + "?";
            t.body = channel
                         ? "You will stop receiving posts from this channel "
                           "and it will leave your chat list."
                         : "You will leave the group and it will be removed "
                           "from your chat list. You can rejoin only with an "
                           "invite or a public link.";
            t.confirmLabel = channel ? "Leave channel" : "Leave group";
            break;
        case ConfirmKind::DeleteForEveryone:
            t.title = "Delete " + name + " for everyone?";
            t.body = channel
                         ? "The channel and all its posts will be deleted for "
                           "every subscriber. This cannot be undone."
                         : "The group and all its messages will be deleted "
                           "for every member, and all members will be "
                           "removed. This cannot be undone.";
            t.confirmLabel = channel ? "Delete channel" : "Delete group";
            break;
        case ConfirmKind::None:
            break;
    }
    if (state.revokeOffered) t.checkboxLabel = "Also delete for " + name;
    return t;
}

Plan planConfirmed(const data::Chat &chat, const ConfirmState &state) {
    Plan plan;
    if (!state.open && state.kind == ConfirmKind::None) return plan;
    const menu::ChatActionRights r = menu::chatActionRights(chat);
    const bool revoke = state.revokeOffered && state.revoke && r.canRevoke;
    switch (state.kind) {
        case ConfirmKind::ClearHistory:
            if (r.canClearHistory) {
                Step s = step(StepKind::DeleteHistory, chat.id);
                s.flag = false;
                s.flag2 = revoke;
                plan.push_back(s);
            }
            break;
        case ConfirmKind::DeleteChat:
            if (r.canDeleteChat) {
                Step s = step(StepKind::DeleteHistory, chat.id);
                s.flag = true;
                s.flag2 = revoke;
                plan.push_back(s);
            }
            break;
        case ConfirmKind::Leave:
            if (r.canLeave) {
                plan.push_back(step(StepKind::LeaveChat, chat.id));
                if (chat.canBeDeletedOnlyForSelf) {
                    Step s = step(StepKind::DeleteHistory, chat.id);
                    s.flag = true;
                    s.flag2 = false;
                    plan.push_back(s);
                }
            }
            break;
        case ConfirmKind::DeleteForEveryone:
            if (r.canDeleteForEveryone)
                plan.push_back(step(StepKind::DeleteChat, chat.id));
            break;
        case ConfirmKind::None:
            break;
    }
    return plan;
}

int drawConfirm(cui_ctx *ui, ConfirmState &state, const data::Chat *chat) {
    if (!state.open) return 0;
    if (!ui || !chat) {
        state = ConfirmState{};
        return -1;
    }
    const ConfirmText t = confirmText(state, *chat);
    cui_dialog_opts dopt{};
    dopt.width = 420;  // Fluid modal: radius 16 comes from the theme
    if (!cui_dialog_begin(ui, t.title.c_str(), &state.open, &dopt)) {
        state = ConfirmState{};
        return -1;
    }
    cui_text_opts to{};
    to.font = CUI_FONT_BODY;
    to.size = 14;
    to.color = CUI_COLOR_TEXT_SECONDARY;
    to.width = CUI_FILL;
    cui_text_ex(ui, t.body.c_str(), &to);
    if (!t.checkboxLabel.empty()) {
        cui_gap(ui, 4);
        cui_check_opts co{};
        cui_checkbox_ex(ui, t.checkboxLabel.c_str(), &state.revoke, &co);
    }
    cui_gap(ui, 8);
    cui_box row{};
    row.dir = CUI_ROW;
    row.gap = 8;
    row.width = CUI_FILL;
    cui_row_begin(ui, &row);
    cui_spacer(ui);
    bool cancelled = false;
    bool confirmed = false;
    {
        cui_button_opts bo{};
        bo.variant = CUI_BUTTON_GHOST;
        if (cui_button_ex(ui, "Cancel", &bo)) cancelled = true;
    }
    {
        cui_button_opts bo{};
        bo.variant = CUI_BUTTON_DANGER;
        if (cui_button_ex(ui, t.confirmLabel.c_str(), &bo)) confirmed = true;
    }
    cui_box_end(ui);
    cui_dialog_end(ui);
    if (confirmed) {
        state.open = false;
        return 1;
    }
    if (cancelled || !state.open) {
        state = ConfirmState{};
        return -1;
    }
    return 0;
}

}  // namespace telim::chat_actions
