// Chat-list batch 1 tests: archive / unarchive, mark read / unread,
// clear history / delete chat / leave / delete for everyone, pinned
// reordering and mute durations — pure logic only:
//   * TDLib wire shapes of the request builders (addChatToList,
//     toggleChatIsMarkedAsUnread, setPinnedChats, deleteChatHistory,
//     deleteChat, leaveChat, readAllChat*);
//   * the Session side of TDLib's echoes (updateChatPosition in both
//     orders, order-0 removal, updateChatIsMarkedAsUnread,
//     updateChatNotificationSettings, the chat object's new flags);
//   * menu rights per chat type (what is offered, what is hidden);
//   * chat_actions plans, confirmation scope/text and the mock-mode
//     application of every plan;
//   * the unified scrolling tab row (type tabs + folders).
// No CUI rendering is executed (screenshots cover that); the modules are
// linked with libcui.a so the draw functions are link-checked.

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <string>

#include "apiwrap/api_wrap.h"
#include "data/model.h"
#include "tdlib_client.h"
#include "ui/chat_actions.h"
#include "ui/dialogs.h"
#include "ui/menu.h"

static int failures = 0;
static int checks = 0;
#define CHECK(cond) do { \
    checks++; \
    if (!(cond)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } \
} while (0)

namespace {

using telim::Json;
using telim::data::Chat;
using telim::data::Session;
using telim::menu::MenuAction;
namespace ca = telim::chat_actions;

Json obj(const char *type) {
    Json j = Json::makeObj();
    j.set("@type", Json::makeStr(type));
    return j;
}

Json position(const char *list, int64_t order, bool pinned = false) {
    Json p = obj("chatPosition");
    p.set("list", obj(list));
    p.set("order", Json::makeInt(order));
    p.set("is_pinned", Json::makeBool(pinned));
    return p;
}

Chat mkChat(int64_t id, const char *title, const char *kind) {
    Chat c;
    c.id = id;
    c.title = title;
    c.kind = kind;
    return c;
}

bool has(const telim::menu::Menu &m, MenuAction a) {
    for (const auto &it : m.items)
        if (it.action == (int)a) return true;
    return false;
}

const telim::menu::MenuItem *find(const telim::menu::Menu &m, MenuAction a) {
    for (const auto &it : m.items)
        if (it.action == (int)a) return &it;
    return nullptr;
}

bool boolField(const Json &j, const char *k) {
    const Json *v = j.find(k);
    return v && v->asBool();
}

}  // namespace

int main() {
    // ------------------------------------------------- request builders
    {
        Json a = telim::addChatToListRequest(42, true);
        CHECK(a.tdType() == "addChatToList");
        CHECK(a.find("chat_id")->asInt() == 42);
        CHECK(a.find("chat_list")->tdType() == "chatListArchive");
        Json m = telim::addChatToListRequest(42, false);
        CHECK(m.find("chat_list")->tdType() == "chatListMain");

        Json u = telim::toggleChatIsMarkedAsUnreadRequest(7, true);
        CHECK(u.tdType() == "toggleChatIsMarkedAsUnread");
        CHECK(boolField(u, "is_marked_as_unread"));
        CHECK(!boolField(telim::toggleChatIsMarkedAsUnreadRequest(7, false),
                         "is_marked_as_unread"));

        Json p = telim::setPinnedChatsRequest({3, 1, 2}, false);
        CHECK(p.tdType() == "setPinnedChats");
        CHECK(p.find("chat_list")->tdType() == "chatListMain");
        const Json *ids = p.find("chat_ids");
        CHECK(ids && ids->isArray() && ids->arr.size() == 3);
        CHECK(ids && ids->arr[0].asInt() == 3 && ids->arr[2].asInt() == 2);
        CHECK(telim::setPinnedChatsRequest({}, true).find("chat_list")->tdType() ==
              "chatListArchive");

        Json h = telim::deleteChatHistoryRequest(5, true, false);
        CHECK(h.tdType() == "deleteChatHistory");
        CHECK(boolField(h, "remove_from_chat_list"));
        CHECK(!boolField(h, "revoke"));
        CHECK(boolField(telim::deleteChatHistoryRequest(5, false, true), "revoke"));

        CHECK(telim::deleteChatRequest(9).tdType() == "deleteChat");
        CHECK(telim::deleteChatRequest(9).find("chat_id")->asInt() == 9);
        CHECK(telim::leaveChatRequest(9).tdType() == "leaveChat");
        CHECK(telim::readAllChatReactionsRequest(9).tdType() ==
              "readAllChatReactions");
        CHECK(telim::readAllChatMentionsRequest(9).tdType() ==
              "readAllChatMentions");
        CHECK(telim::readAllChatPollVotesRequest(9).tdType() ==
              "readAllChatPollVotes");
    }

    // ------------------------------------- Session: position echoes
    {
        Session s;
        s.addChat(mkChat(1, "Alice", "Chat"));
        // Archive, order A: Main 0 first, then Archive N.
        s.applyChatPosition(1, position("chatListMain", 0));
        CHECK(s.chat(1)->removedFromLists);  // in between: in no list
        s.applyChatPosition(1, position("chatListArchive", 500));
        CHECK(s.chat(1)->archived);
        CHECK(!s.chat(1)->removedFromLists);
        // Unarchive, order A: Archive 0 first, then Main N.
        s.applyChatPosition(1, position("chatListArchive", 0));
        CHECK(!s.chat(1)->archived);
        s.applyChatPosition(1, position("chatListMain", 600, true));
        CHECK(!s.chat(1)->archived && !s.chat(1)->removedFromLists);
        CHECK(s.chat(1)->pinned && s.chat(1)->order == 600);

        // Archive, order B: Archive N first, then Main 0 — the old code
        // flipped archived back to false here.
        s.applyChatPosition(1, position("chatListArchive", 700));
        s.applyChatPosition(1, position("chatListMain", 0));
        CHECK(s.chat(1)->archived);
        CHECK(!s.chat(1)->removedFromLists);
        // Unarchive, order B: Main N first, then Archive 0.
        s.applyChatPosition(1, position("chatListMain", 800));
        s.applyChatPosition(1, position("chatListArchive", 0));
        CHECK(!s.chat(1)->archived && !s.chat(1)->removedFromLists);
        CHECK(s.chat(1)->order == 800);

        // Deleted / left: Main 0 while not archived hides the chat.
        s.applyChatPosition(1, position("chatListMain", 0));
        CHECK(s.chat(1)->removedFromLists && !s.chat(1)->pinned);
        telim::dialogs::DialogsState st;
        CHECK(telim::dialogs::visibleChats(s, st).empty());
        // ... and a later position brings it back.
        s.applyChatPosition(1, position("chatListMain", 900));
        CHECK(telim::dialogs::visibleChats(s, st).size() == 1);
    }

    // ------------------------- Session: chat flags + update handlers
    {
        Session s;
        Json chat = obj("chat");
        chat.set("id", Json::makeInt(-100));
        chat.set("title", Json::makeStr("Group"));
        Json type = obj("chatTypeBasicGroup");
        type.set("basic_group_id", Json::makeInt(100));
        chat.set("type", type);
        chat.set("is_marked_as_unread", Json::makeBool(true));
        chat.set("can_be_deleted_only_for_self", Json::makeBool(true));
        chat.set("can_be_deleted_for_all_users", Json::makeBool(false));
        Json ns = obj("chatNotificationSettings");
        ns.set("mute_for", Json::makeInt(3600));
        chat.set("notification_settings", ns);
        Json lm = obj("message");
        lm.set("id", Json::makeInt(77));
        lm.set("date", Json::makeInt(1700000000));
        Json content = obj("messageText");
        Json ft = obj("formattedText");
        ft.set("text", Json::makeStr("hi"));
        content.set("text", ft);
        lm.set("content", content);
        chat.set("last_message", lm);
        s.upsertChat(chat);
        const Chat *c = s.chat(-100);
        CHECK(c != nullptr);
        CHECK(c && c->markedUnread);
        CHECK(c && c->canBeDeletedOnlyForSelf && !c->canBeDeletedForAllUsers);
        CHECK(c && c->mute == Chat::Mute::Muted && c->muteUntil > 0);
        CHECK(c && c->lastMessageId == 77);

        // Forever (INT32_MAX) is stored as muteUntil 0 while Muted.
        Json forever = obj("chatNotificationSettings");
        forever.set("mute_for", Json::makeInt(2147483647));
        s.applyChatNotificationSettings(-100, forever);
        CHECK(s.chat(-100)->mute == Chat::Mute::Muted);
        CHECK(s.chat(-100)->muteUntil == 0);

        // Through ApiWrap::handleUpdates (the live path).
        telim::TdClient td;
        telim::ApiWrap api(td, s);
        Json u1 = obj("updateChatIsMarkedAsUnread");
        u1.set("chat_id", Json::makeInt(-100));
        u1.set("is_marked_as_unread", Json::makeBool(false));
        Json unmute = obj("chatNotificationSettings");
        unmute.set("mute_for", Json::makeInt(0));
        Json u2 = obj("updateChatNotificationSettings");
        u2.set("chat_id", Json::makeInt(-100));
        u2.set("notification_settings", unmute);
        api.handleUpdates({u1, u2}, 0);
        CHECK(!s.chat(-100)->markedUnread);
        CHECK(s.chat(-100)->mute == Chat::Mute::Unmuted);

        // Tracked chat-list action: an error response surfaces its text
        // and clears the in-flight modify key; ok clears it silently.
        int64_t ex = api.deleteChat(-100);
        CHECK(api.hasInflightWork());
        Json err = obj("error");
        err.set("@extra", Json::makeInt(ex));
        err.set("code", Json::makeInt(400));
        err.set("message", Json::makeStr("CHAT_ADMIN_REQUIRED"));
        api.handleUpdates({err}, 0);
        CHECK(api.lastChatActionError == "CHAT_ADMIN_REQUIRED");
        CHECK(!api.hasInflightWork());
        api.lastChatActionError.clear();
        int64_t ex2 = api.deleteChatHistory(-100, true, false);
        CHECK(api.hasInflightWork());
        Json ok = obj("ok");
        ok.set("@extra", Json::makeInt(ex2));
        api.handleUpdates({ok}, 0);
        CHECK(!api.hasInflightWork());
        CHECK(api.lastChatActionError.empty());
    }

    // ------------------------------------------------ menu rights
    {
        Chat alice = mkChat(1, "Alice", "Chat");
        alice.canBeDeletedForAllUsers = true;
        telim::menu::Menu m = telim::menu::chatContextMenu(alice);
        CHECK(has(m, MenuAction::kArchive) && !has(m, MenuAction::kUnarchive));
        CHECK(has(m, MenuAction::kMarkUnread) && !has(m, MenuAction::kMarkRead));
        CHECK(has(m, MenuAction::kClearHistory));
        CHECK(has(m, MenuAction::kDeleteChat));
        CHECK(!has(m, MenuAction::kLeaveChat));
        CHECK(!has(m, MenuAction::kDeleteForEveryone));
        CHECK(has(m, MenuAction::kMuteCustom) && !has(m, MenuAction::kUnmute));
        const telim::menu::MenuItem *del = find(m, MenuAction::kDeleteChat);
        CHECK(del && del->destructive && del->enabled);
        CHECK(telim::menu::chatActionRights(alice).canRevoke);

        Chat archived = alice;
        archived.archived = true;
        archived.markedUnread = true;
        archived.mute = Chat::Mute::Muted;
        telim::menu::Menu ma = telim::menu::chatContextMenu(archived);
        CHECK(has(ma, MenuAction::kUnarchive) && !has(ma, MenuAction::kArchive));
        CHECK(has(ma, MenuAction::kMarkRead) && !has(ma, MenuAction::kMarkUnread));
        CHECK(has(ma, MenuAction::kUnmute) && !has(ma, MenuAction::kMuteCustom));

        Chat saved = mkChat(2, "Saved Messages", "Saved");
        saved.canBeDeletedForAllUsers = true;  // never revocable anyway
        telim::menu::ChatActionRights rs = telim::menu::chatActionRights(saved);
        CHECK(!rs.canArchive && !rs.canUnarchive);  // TDLib refuses
        CHECK(rs.canClearHistory && !rs.canRevoke);

        Chat bot = mkChat(3, "BotFather", "Bot");
        bot.canBeDeletedForAllUsers = true;
        CHECK(!telim::menu::chatActionRights(bot).canRevoke);

        Chat group = mkChat(4, "Family", "Group");  // supergroup member
        telim::menu::Menu mg = telim::menu::chatContextMenu(group);
        CHECK(has(mg, MenuAction::kLeaveChat));
        CHECK(!has(mg, MenuAction::kDeleteChat));
        CHECK(!has(mg, MenuAction::kClearHistory));  // no per-user history
        CHECK(!has(mg, MenuAction::kDeleteForEveryone));
        CHECK(find(mg, MenuAction::kLeaveChat)->label == "Leave group…");
        group.canBeDeletedOnlyForSelf = true;  // basic group
        group.canBeDeletedForAllUsers = true;  // owner
        telim::menu::Menu mo = telim::menu::chatContextMenu(group);
        CHECK(has(mo, MenuAction::kClearHistory));
        CHECK(has(mo, MenuAction::kDeleteForEveryone));
        CHECK(find(mo, MenuAction::kDeleteForEveryone)->label == "Delete group…");

        Chat channel = mkChat(5, "News", "Channel");
        telim::menu::Menu mc = telim::menu::chatContextMenu(channel);
        CHECK(has(mc, MenuAction::kLeaveChat));
        CHECK(find(mc, MenuAction::kLeaveChat)->label == "Leave channel…");
        CHECK(!has(mc, MenuAction::kClearHistory));
        CHECK(!has(mc, MenuAction::kDeleteForEveryone));
        channel.canBeDeletedForAllUsers = true;
        CHECK(has(telim::menu::chatContextMenu(channel),
                  MenuAction::kDeleteForEveryone));

        // Pinned move rows come from the context only.
        Chat pinned = alice;
        pinned.pinned = true;
        CHECK(!has(telim::menu::chatContextMenu(pinned), MenuAction::kMovePinnedUp));
        telim::menu::ChatMenuContext ctx;
        ctx.canMovePinnedUp = true;
        telim::menu::Menu mp = telim::menu::chatContextMenu(pinned, ctx);
        CHECK(has(mp, MenuAction::kMovePinnedUp));
        CHECK(!has(mp, MenuAction::kMovePinnedDown));
        CHECK(has(mp, MenuAction::kUnpin));
    }

    // ----------------------------------------------- plans + mock apply
    {
        Session s;
        Chat a = mkChat(1, "Alice", "Chat");
        a.canBeDeletedForAllUsers = true;
        a.unread = 4;
        a.unreadMentions = 1;
        a.unreadReactions = 2;
        telim::data::Message m1;
        m1.id = 10;
        m1.text = "one";
        a.messages.push_back(m1);
        telim::data::Message m2;
        m2.id = 11;
        m2.text = "two";
        a.messages.push_back(m2);
        a.lastText = "two";
        s.addChat(a);
        s.addChat(mkChat(2, "Bob", "Chat"));
        Chat g = mkChat(3, "Group", "Group");
        g.canBeDeletedOnlyForSelf = true;
        s.addChat(g);
        Chat n = mkChat(4, "News", "Channel");
        s.addChat(n);
        const int64_t now = 1000000;

        // Archive -> one addChatToList(archive) step; mock apply moves it.
        ca::Plan p = ca::planMenuAction(s, 2, MenuAction::kArchive);
        CHECK(p.size() == 1 && p[0].kind == ca::StepKind::AddToArchive);
        CHECK(ca::applyPlan(s, p, now) == 1);
        CHECK(s.chat(2)->archived);
        telim::dialogs::DialogsState st;
        CHECK(telim::dialogs::archivedChats(s, st).size() == 1);
        // Archive again is a no-op plan (already archived).
        CHECK(ca::planMenuAction(s, 2, MenuAction::kArchive).empty());
        p = ca::planMenuAction(s, 2, MenuAction::kUnarchive);
        CHECK(p.size() == 1 && p[0].kind == ca::StepKind::AddToMain);
        ca::applyPlan(s, p, now);
        CHECK(!s.chat(2)->archived);

        // Mark read: viewMessages(last id) + mentions + reactions.
        p = ca::planMenuAction(s, 1, MenuAction::kMarkRead);
        CHECK(p.size() == 3);
        CHECK(p[0].kind == ca::StepKind::ViewMessages && p[0].value == 11);
        CHECK(p[1].kind == ca::StepKind::ReadAllMentions);
        CHECK(p[2].kind == ca::StepKind::ReadAllReactions);
        ca::applyPlan(s, p, now);
        CHECK(!telim::menu::chatHasUnread(*s.chat(1)));
        // Mark unread -> toggleChatIsMarkedAsUnread(true); Unread tab
        // and the badge logic see it.
        p = ca::planMenuAction(s, 1, MenuAction::kMarkUnread);
        CHECK(p.size() == 1 && p[0].kind == ca::StepKind::SetMarkedUnread &&
              p[0].flag);
        ca::applyPlan(s, p, now);
        CHECK(s.chat(1)->markedUnread);
        CHECK(telim::dialogs::chatMatchesTab(*s.chat(1),
                                             telim::dialogs::DialogsTab::Unread));
        // Mark read of a marked chat clears only the mark.
        p = ca::planMenuAction(s, 1, MenuAction::kMarkRead);
        CHECK(p.size() == 1 && p[0].kind == ca::StepKind::SetMarkedUnread &&
              !p[0].flag);

        // Pin + reorder.
        ca::applyPlan(s, ca::planMenuAction(s, 1, MenuAction::kPin), now);
        ca::applyPlan(s, ca::planMenuAction(s, 2, MenuAction::kPin), now);
        ca::applyPlan(s, ca::planMenuAction(s, 3, MenuAction::kPin), now);
        std::vector<int64_t> order = ca::pinnedOrder(s, false);
        CHECK(order.size() == 3);
        CHECK(order.size() == 3 && order[0] == 3);  // newest pin on top
        telim::menu::ChatMenuContext ctxTop = ca::menuContextFor(s, *s.chat(3));
        CHECK(!ctxTop.canMovePinnedUp && ctxTop.canMovePinnedDown);
        p = ca::planMenuAction(s, 1, MenuAction::kMovePinnedUp);
        CHECK(p.size() == 1 && p[0].kind == ca::StepKind::SetPinnedChats);
        CHECK(p.size() == 1 && p[0].ids == std::vector<int64_t>({3, 1, 2}));
        ca::applyPlan(s, p, now);
        CHECK(ca::pinnedOrder(s, false) == std::vector<int64_t>({3, 1, 2}));
        CHECK(telim::dialogs::visibleChats(s, st)[1]->id == 1);
        // Edges: the top cannot move up.
        CHECK(ca::planMenuAction(s, 3, MenuAction::kMovePinnedUp).empty());
        std::vector<int64_t> o2 = {5, 6};
        CHECK(!ca::movePinned(o2, 6, 1));
        CHECK(ca::movePinned(o2, 6, -1) && o2[0] == 6);
        CHECK(!ca::movePinned(o2, 99, -1));
        p = ca::planMenuAction(s, 2, MenuAction::kUnpin);
        CHECK(p.size() == 1 && p[0].kind == ca::StepKind::TogglePinned &&
              !p[0].flag);
        ca::applyPlan(s, p, now);
        CHECK(ca::pinnedOrder(s, false) == std::vector<int64_t>({3, 1}));

        // Mute durations: 1h / 8h / 2d / forever / unmute.
        ca::applyPlan(s, ca::planMute(2, 3600), now);
        CHECK(s.chat(2)->mute == Chat::Mute::Muted &&
              s.chat(2)->muteUntil == now + 3600);
        CHECK(ca::expireMutes(s, now + 3599) == 0);
        CHECK(ca::expireMutes(s, now + 3600) == 1);
        CHECK(s.chat(2)->mute == Chat::Mute::Unmuted);
        ca::applyPlan(s, ca::planMute(2, 2 * 86400), now);
        CHECK(s.chat(2)->muteUntil == now + 2 * 86400);
        ca::applyPlan(s, ca::planMute(2, -1), now);
        CHECK(s.chat(2)->mute == Chat::Mute::Muted && s.chat(2)->muteUntil == 0);
        CHECK(ca::expireMutes(s, now + 10 * 365 * 86400LL) == 0);  // forever
        p = ca::planMenuAction(s, 2, MenuAction::kUnmute);
        CHECK(p.size() == 1 && p[0].kind == ca::StepKind::SetMute &&
              p[0].value == 0);
        ca::applyPlan(s, p, now);
        CHECK(s.chat(2)->mute == Chat::Mute::Unmuted);
        CHECK(ca::planMute(2, -2).empty());  // nothing picked

        // Destructive actions never plan from the menu directly.
        CHECK(ca::planMenuAction(s, 1, MenuAction::kDeleteChat).empty());
        CHECK(ca::confirmKindFor(MenuAction::kDeleteChat) ==
              ca::ConfirmKind::DeleteChat);
        CHECK(ca::confirmKindFor(MenuAction::kPin) == ca::ConfirmKind::None);

        // Clear history (private, revoke offered but unchecked).
        ca::ConfirmState cs = ca::openConfirm(*s.chat(1), ca::ConfirmKind::ClearHistory);
        CHECK(cs.open && cs.revokeOffered && !cs.revoke);
        ca::ConfirmText ct = ca::confirmText(cs, *s.chat(1));
        CHECK(ct.title == "Clear history with Alice?");
        CHECK(ct.checkboxLabel == "Also delete for Alice");
        CHECK(ct.confirmLabel == "Clear history");
        p = ca::planConfirmed(*s.chat(1), cs);
        CHECK(p.size() == 1 && p[0].kind == ca::StepKind::DeleteHistory &&
              !p[0].flag && !p[0].flag2);
        cs.revoke = true;
        p = ca::planConfirmed(*s.chat(1), cs);
        CHECK(p.size() == 1 && p[0].flag2);  // revoke only when ticked
        ca::applyPlan(s, p, now);
        CHECK(s.chat(1)->messages.empty() && s.chat(1)->lastText.empty());
        CHECK(!s.chat(1)->removedFromLists);  // clear keeps the chat

        // Delete chat (remove_from_chat_list = true) hides it.
        cs = ca::openConfirm(*s.chat(1), ca::ConfirmKind::DeleteChat);
        CHECK(ca::confirmText(cs, *s.chat(1)).title == "Delete chat with Alice?");
        p = ca::planConfirmed(*s.chat(1), cs);
        CHECK(p.size() == 1 && p[0].kind == ca::StepKind::DeleteHistory &&
              p[0].flag && !p[0].flag2);
        ca::applyPlan(s, p, now);
        CHECK(s.chat(1)->removedFromLists);
        CHECK(ca::pinnedOrder(s, false) == std::vector<int64_t>({3}));
        for (const Chat *c : telim::dialogs::visibleChats(s, st))
            CHECK(c->id != 1);

        // A forged revoke on a chat without the right is dropped.
        Chat nobody = mkChat(9, "Nobody", "Chat");  // no all-users flag
        ca::ConfirmState forged;
        forged.open = true;
        forged.kind = ca::ConfirmKind::DeleteChat;
        forged.chatId = 9;
        forged.revokeOffered = true;
        forged.revoke = true;
        p = ca::planConfirmed(nobody, forged);
        CHECK(p.size() == 1 && !p[0].flag2);

        // Not allowed -> confirmation never opens.
        CHECK(!ca::openConfirm(*s.chat(4), ca::ConfirmKind::ClearHistory).open);
        CHECK(!ca::openConfirm(*s.chat(4), ca::ConfirmKind::DeleteForEveryone).open);
        CHECK(!ca::openConfirm(*s.chat(3), ca::ConfirmKind::DeleteChat).open);

        // Leave a basic group: leaveChat + deleteChatHistory(remove).
        cs = ca::openConfirm(*s.chat(3), ca::ConfirmKind::Leave);
        CHECK(cs.open && !cs.revokeOffered);
        CHECK(ca::confirmText(cs, *s.chat(3)).confirmLabel == "Leave group");
        p = ca::planConfirmed(*s.chat(3), cs);
        CHECK(p.size() == 2 && p[0].kind == ca::StepKind::LeaveChat &&
              p[1].kind == ca::StepKind::DeleteHistory && p[1].flag &&
              !p[1].flag2);
        ca::applyPlan(s, p, now);
        CHECK(s.chat(3)->removedFromLists);

        // Leave a channel: leaveChat only.
        cs = ca::openConfirm(*s.chat(4), ca::ConfirmKind::Leave);
        CHECK(ca::confirmText(cs, *s.chat(4)).title == "Leave News?");
        p = ca::planConfirmed(*s.chat(4), cs);
        CHECK(p.size() == 1 && p[0].kind == ca::StepKind::LeaveChat);

        // Owner deletes the channel for everyone: deleteChat.
        s.chat(4)->canBeDeletedForAllUsers = true;
        cs = ca::openConfirm(*s.chat(4), ca::ConfirmKind::DeleteForEveryone);
        CHECK(cs.open);
        CHECK(ca::confirmText(cs, *s.chat(4)).confirmLabel == "Delete channel");
        p = ca::planConfirmed(*s.chat(4), cs);
        CHECK(p.size() == 1 && p[0].kind == ca::StepKind::DeleteChat);
        ca::applyPlan(s, p, now);
        CHECK(s.chat(4)->removedFromLists);

        // Toasts.
        CHECK(ca::toastFor(MenuAction::kArchive, *s.chat(2)) == "Chat archived");
        CHECK(ca::toastFor(MenuAction::kLeaveChat, *s.chat(4)) ==
              "You left the channel");
        CHECK(ca::toastFor(MenuAction::kReply, *s.chat(2)).empty());
    }

    // --------------------------------------------- scrolling tab row
    {
        Session s;
        telim::data::ChatFolder work;
        work.id = 7;
        work.name = "Work";
        s.setFolder(work);
        telim::data::ChatFolder fam;
        fam.id = 9;
        fam.name = "Family";
        s.setFolder(fam);
        std::vector<std::string> labels = telim::dialogs::dialogTabLabels(s);
        CHECK(labels.size() == 6);
        CHECK(labels.size() == 6 && labels[0] == "All" && labels[3] == "Channels" &&
              labels[4] == "Work" && labels[5] == "Family");
        telim::dialogs::DialogsState st;
        CHECK(telim::dialogs::dialogTabIndex(s, st) == 0);
        telim::dialogs::applyDialogTabClick(s, st, 2);  // Groups
        CHECK(st.tab == telim::dialogs::DialogsTab::Groups && st.folderId == 0);
        telim::dialogs::applyDialogTabClick(s, st, 5);  // Family folder
        CHECK(st.folderId == 9 && st.tab == telim::dialogs::DialogsTab::All);
        CHECK(telim::dialogs::dialogTabIndex(s, st) == 5);
        telim::dialogs::applyDialogTabClick(s, st, 1);  // Unread clears folder
        CHECK(st.folderId == 0 && st.tab == telim::dialogs::DialogsTab::Unread);
        telim::dialogs::applyDialogTabClick(s, st, -1);  // nothing clicked
        CHECK(st.tab == telim::dialogs::DialogsTab::Unread);
    }

    std::printf("test_chat_actions: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
