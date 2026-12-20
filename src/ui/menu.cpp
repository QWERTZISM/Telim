// Telim — context menus. See menu.h.

#include "ui/menu.h"

#include <cui/cui_icons.h>

#include "ui/fluid_assets.h"
#include "ui/i18n.h"

namespace telim::menu {

namespace {

MenuItem item(const char *label, MenuAction action, const char *icon = nullptr,
              bool enabled = true, bool destructive = false,
              const char *packIcon = nullptr) {
    MenuItem it;
    it.label = label;
    it.icon = icon;
    it.enabled = enabled;
    it.destructive = destructive;
    it.action = (int)action;
    it.packIcon = packIcon;
    return it;
}

// Blank slot-keeper for a pack-icon row: cui_menu_item_ex draws its icon
// from a glyph string only, so the raster icon is overlaid on the row
// (see renderMenuItems) while this string reserves the 16px icon slot
// without drawing anything. The Lucide icon font has no blank glyph
// with a 16px advance (its .notdef advance is 0), so the slot is four
// U+00A0 no-break spaces: each falls back to Inter (4.5px at 16pt),
// 4 x 4.5 = 18px, i.e. labels on pack rows sit 2px further right than
// on glyph rows (16px slot). The raster itself sits exactly in the
// 16px slot, and the spaces render nothing (no contours in Inter).
// Deliberately NOT a real icon: this is spacing, never a faked glyph.
const char *kPackIconSlot = "\xC2\xA0\xC2\xA0\xC2\xA0\xC2\xA0";

// Shared item rendering for drawMenu / drawPopoverMenu: separators,
// icons, disabled and destructive styles; returns the chosen action.
int renderMenuItems(cui_ctx *ui, const Menu &menu) {
    int chosen = 0;
    const bool dark = telim::fluid_assets::dark_theme(ui);
    for (const MenuItem &it : menu.items) {
        if (it.label.empty()) {
            cui_menu_separator(ui);
            continue;
        }
        cui_menu_item_opts io{};
        io.shortcut = it.shortcut;
        io.danger = it.destructive;
        io.disabled = !it.enabled;
        // Pack art only for enabled rows: a disabled row's raster would
        // not inherit the item's disabled opacity (it is an overlay, not
        // a child of the item node), so disabled rows keep the glyph
        // exactly as before. Missing art falls back the same way.
        cui_texture packTex = 0;
        if (it.enabled && it.packIcon)
            packTex = telim::fluid_assets::icon_texture(ui, it.packIcon, dark);
        if (!packTex) {
            io.icon = it.icon;
            if (cui_menu_item_ex(ui, it.label.c_str(), &io)) chosen = it.action;
            continue;
        }
        // STACK overlay (the same shape fluid_assets::icon_button
        // uses): the menu item itself still owns all behaviour — hover
        // bg, arrow-key nav, Enter to pick, popup close on choose —
        // and the 16px raster paints above it in the icon slot.
        // cui_menu_item_ex builds its row as pad 10 / icon 16 / gap 10
        // / label (cui_overlay.c), so the overlay row below reproduces
        // exactly that geometry: pad-left 10, 16px image. The overlay
        // row and image are plain non-interactive nodes, so hover and
        // clicks still reach the item underneath.
        io.icon = kPackIconSlot;
        cui_box st{};
        st.dir = CUI_STACK;
        st.width = CUI_FILL;
        st.height = CUI_PX(32);  // cui_menu_item_ex row height
        st.justify = CUI_JUSTIFY_CENTER;
        cui_box_begin(ui, &st);
        if (cui_menu_item_ex(ui, it.label.c_str(), &io)) chosen = it.action;
        cui_box overlay{};
        overlay.dir = CUI_ROW;
        overlay.pad_left = 10;
        overlay.align = CUI_ALIGN_CENTER;
        cui_row_begin(ui, &overlay);
        cui_image_opts imo{};
        imo.width = CUI_PX(16);
        imo.height = CUI_PX(16);
        // Pack icons are monochrome ink; tint a destructive row danger
        // so it keeps the red icon the glyph had (label + hover bg
        // already stay danger via io.danger).
        if (it.destructive) imo.tint = CUI_COLOR_DANGER;
        cui_image_ex(ui, packTex, &imo);
        cui_box_end(ui);  // overlay row
        cui_box_end(ui);  // stack
    }
    return chosen;
}

}  // namespace

bool chatHasUnread(const data::Chat &chat) {
    return chat.unread > 0 || chat.unreadMentions > 0 ||
           chat.unreadReactions > 0 || chat.unreadPollVotes > 0 ||
           chat.markedUnread;
}

ChatActionRights chatActionRights(const data::Chat &chat) {
    ChatActionRights r;
    const bool saved = chat.kind == "Saved";
    const bool isGroup = chat.kind == "Group";
    const bool isChannel = chat.kind == "Channel";
    const bool privateLike = !isGroup && !isChannel;  // Chat/Bot/Saved/Secret
    r.canArchive = !saved && !chat.archived;
    r.canUnarchive = !saved && chat.archived;
    r.canMarkRead = chatHasUnread(chat);
    r.canMarkUnread = !r.canMarkRead;
    if (privateLike) {
        // deleteChatHistory(revoke=false) always works for private-type
        // chats; the flags only decide whether revoke is possible.
        r.canClearHistory = true;
        r.canDeleteChat = true;
        r.canRevoke = chat.canBeDeletedForAllUsers && !saved &&
                      !chat.isSecret() && chat.kind != "Bot";
    } else if (isGroup) {
        r.canLeave = true;
        r.canClearHistory = chat.canBeDeletedOnlyForSelf;
        r.canDeleteForEveryone = chat.canBeDeletedForAllUsers;
    } else {  // channel
        r.canLeave = true;
        r.canDeleteForEveryone = chat.canBeDeletedForAllUsers;
    }
    return r;
}

Menu chatContextMenu(const data::Chat &chat) {
    return chatContextMenu(chat, ChatMenuContext{});
}

Menu chatContextMenu(const data::Chat &chat, const ChatMenuContext &ctx) {
    Menu menu;
    const ChatActionRights rights = chatActionRights(chat);
    // Mute: Unmute while muted; otherwise "Mute…" opens the duration
    // picker (1 hour / 8 hours / 2 days / 1 week / forever / custom —
    // completion::drawMutePicker). Telim has no submenu primitive, so
    // the durations live in that dialog (menu_mute.cpp offers the same
    // presets as a submenu).
    if (chat.mute == data::Chat::Mute::Muted)
        menu.items.push_back(
            item(i18n::trc("telim_menu_unmute"), MenuAction::kUnmute, CUI_ICON_VOLUME_2, true,
                 false, "volume"));
    else
        menu.items.push_back(item(i18n::trc("telim_menu_mute"), MenuAction::kMuteCustom,
                                  CUI_ICON_VOLUME_X, true, false, "mute"));
    // Mark as read / Mark as unread flip with the unread state
    // (toggleChatIsMarkedAsUnread for the latter).
    if (rights.canMarkRead)
        menu.items.push_back(item(i18n::trc("lng_context_mark_read"), MenuAction::kMarkRead,
                                  CUI_ICON_CHECK_CHECK, true, false,
                                  "check-double"));
    else
        menu.items.push_back(item(i18n::trc("lng_context_mark_unread"), MenuAction::kMarkUnread,
                                  CUI_ICON_MAIL, true, false,
                                  "mark-unread"));
    // Pin/Unpin flips with the pinned flag; pinned chats can be moved
    // within the pinned block (setPinnedChats).
    if (chat.pinned) {
        menu.items.push_back(item(i18n::trc("lng_context_unpin_from_top"), MenuAction::kUnpin, CUI_ICON_MAP_PIN,
                                  true, false, "unpin"));
        if (ctx.canMovePinnedUp)
            menu.items.push_back(item(i18n::trc("telim_menu_move_up"), MenuAction::kMovePinnedUp,
                                      CUI_ICON_ARROW_UP, true, false,
                                      "chevron-up"));
        if (ctx.canMovePinnedDown)
            menu.items.push_back(item(i18n::trc("telim_menu_move_down"),
                                      MenuAction::kMovePinnedDown,
                                      CUI_ICON_ARROW_DOWN, true, false,
                                      "chevron-down"));
    } else {
        menu.items.push_back(item(i18n::trc("lng_context_pin_to_top"), MenuAction::kPin, CUI_ICON_MAP_PIN,
                                  true, false, "pin"));
    }
    // Archive / Unarchive: addChatToList (chatListArchive / chatListMain).
    if (rights.canArchive)
        menu.items.push_back(item(i18n::trc("lng_archived_add"), MenuAction::kArchive,
                                  CUI_ICON_ARCHIVE, true, false, "archive"));
    if (rights.canUnarchive)
        menu.items.push_back(item(i18n::trc("lng_archived_remove"), MenuAction::kUnarchive,
                                  CUI_ICON_ARCHIVE, true, false,
                                  "archive"));
    // Report photo (boxes tail-A): only when TDLib says the chat can
    // be reported and it has a photo (reportChatPhoto td_api.tl:17713
    // requires chat.can_be_reported; full-photo id from PeerFull).
    if (chat.canBeReported && chat.hasPhoto)
        menu.items.push_back(item(i18n::trc("telim_menu_report_photo"), MenuAction::kReportPhoto,
                                  CUI_ICON_FLAG, true, false, "flag"));
    // Batch 13: boosts (status, link, boost) for channels and groups.
    if (chat.kind == "Channel" || chat.kind == "Group")
        menu.items.push_back(item(i18n::trc("telim_menu_boosts"), MenuAction::kBoosts,
                                  CUI_ICON_ZAP, true, false, nullptr));
    // Destructive group, after a separator. Each row opens a Fluid
    // confirmation (chat_actions.h); nothing is deleted from here.
    bool anyDanger = rights.canClearHistory || rights.canDeleteChat ||
                     rights.canLeave || rights.canDeleteForEveryone ||
                     chat.isSecret();
    if (anyDanger) menu.items.push_back(MenuItem{});  // separator
    if (rights.canClearHistory)
        menu.items.push_back(item(i18n::trc("telim_menu_clear_history"), MenuAction::kClearHistory,
                                  CUI_ICON_TRASH_2, true, true,
                                  "clear-history"));
    if (rights.canDeleteChat)
        menu.items.push_back(item(i18n::trc("telim_menu_delete_chat"), MenuAction::kDeleteChat,
                                  CUI_ICON_TRASH_2, true, true, "delete"));
    if (rights.canLeave)
        menu.items.push_back(item(chat.kind == "Channel" ? i18n::trc("telim_menu_leave_channel")
                                                         : i18n::trc("telim_menu_leave_group"),
                                  MenuAction::kLeaveChat, CUI_ICON_LOG_OUT,
                                  true, true, "logout"));
    if (rights.canDeleteForEveryone)
        menu.items.push_back(item(chat.kind == "Channel" ? i18n::trc("telim_menu_delete_channel")
                                                         : i18n::trc("telim_menu_delete_group"),
                                  MenuAction::kDeleteForEveryone,
                                  CUI_ICON_TRASH_2, true, true, "delete"));
    // Secret chats (TDLib-only): closeSecretChat ends the encrypted
    // chat (td_api.tl:17132). Destructive: the chat and its messages
    // are gone on this device.
    if (chat.isSecret())
        menu.items.push_back(item(i18n::trc("telim_menu_close_secret"),
                                  MenuAction::kCloseSecretChat,
                                  CUI_ICON_TRASH_2, true, true));
    return menu;
}

Menu messageContextMenu(const data::Message &msg, bool mine) {
    Menu menu;
    menu.items.push_back(item(i18n::trc("lng_context_reply_msg"), MenuAction::kReply, CUI_ICON_UNDO_2,
                              true, false, "reply"));
    menu.items.push_back(item(i18n::trc("lng_context_forward_msg"), MenuAction::kForward,
                              CUI_ICON_SKIP_FORWARD, true, false, "forward"));
    MenuItem copy = item(i18n::trc("lng_context_copy_text"), MenuAction::kCopy, CUI_ICON_COPY, true,
                         false, "copy");
    copy.enabled = !msg.text.empty();
    menu.items.push_back(copy);
    // Edit is offered for the user's own messages only. (TDLib edit
    // rights for others' messages depend on chat admin rights, which
    // the model does not carry — the item is omitted, not faked.)
    if (mine)
        menu.items.push_back(item(i18n::trc("lng_context_edit_msg"), MenuAction::kEdit, CUI_ICON_PENCIL,
                                  true, false, "edit"));
    // Delete is always offered; the caller decides revoke vs
    // delete-for-self from the chat type and the user's rights.
    // NOTE: deleting OTHERS' messages for everyone requires admin rights
    // in groups/channels — Telim does not model per-chat admin rights
    // yet, so main.cpp must confirm (and, for others' messages, only
    // offer delete-for-all when the user is known to be an admin).
    menu.items.push_back(item(i18n::trc("lng_context_delete_msg"), MenuAction::kDelete, CUI_ICON_TRASH_2,
                              true, true, "delete"));
    menu.items.push_back(item(i18n::trc("telim_menu_react"), MenuAction::kReact, CUI_ICON_HEART,
                              true, false, "reaction-heart"));
    // Pin / Unpin (boxes-A): the label flips with the message's pinned
    // state (td_api.tl:7232 `message.is_pinned`, updateMessageIsPinned
    // :11705; pin is pinChatMessage :15299, unpin unpinChatMessage
    // :15305). Previously the menu offered "Pin" only — the model
    // carried no per-message pinned state, so unpinning was deferred.
    if (msg.isPinned) {
        menu.items.push_back(item(i18n::trc("lng_context_unpin_msg"), MenuAction::kUnpinMessage,
                                  CUI_ICON_MAP_PIN, true, false, "pin"));
        // Unpin all (boxes tail-A): unpinAllChatMessages, confirm box.
        menu.items.push_back(item(i18n::trc("telim_menu_unpin_all"),
                                  MenuAction::kUnpinAllMessages,
                                  CUI_ICON_MAP_PIN, true, false, "unpin"));
    }
    else
        menu.items.push_back(item(i18n::trc("lng_context_pin_msg"), MenuAction::kPinMessage,
                                  CUI_ICON_MAP_PIN, true, false, "pin"));
    // Report this message (boxes-A report box: multi-step reportChat
    // flow; reasons come from the server, never a local list).
    menu.items.push_back(item(i18n::trc("lng_context_report_msg"), MenuAction::kReportMessage,
                              CUI_ICON_FLAG, true, false, "flag"));
    // Translate this message (boxes_b.cpp: the dialog shows the
    // original above the translation; translateMessageText is the
    // TDLib call, td_api.tl:13699). Text messages only.
    MenuItem translate = item(i18n::trc("lng_context_translate"), MenuAction::kTranslate,
                              CUI_ICON_GLOBE, true, false,
                              "languages");
    translate.enabled = !msg.text.empty();
    menu.items.push_back(translate);
    return menu;
}

Menu messageContextMenu(const data::Message &msg, bool mine,
                        bool canCopyLink) {
    Menu menu = messageContextMenu(msg, mine);
    // Insert after "Copy text": Copy message link, then Select.
    size_t at = 0;
    for (size_t i = 0; i < menu.items.size(); i++)
        if (menu.items[i].action == static_cast<int>(MenuAction::kCopy))
            at = i + 1;
    std::vector<MenuItem> extra;
    if (canCopyLink)
        extra.push_back(item(i18n::trc("lng_context_copy_message_link"), MenuAction::kCopyLink,
                             CUI_ICON_LINK, true, false, nullptr));
    extra.push_back(item(i18n::trc("lng_context_select_msg"), MenuAction::kSelect, CUI_ICON_CIRCLE_CHECK,
                         true, false, nullptr));
    menu.items.insert(menu.items.begin() + (long)at, extra.begin(),
                      extra.end());
    // Batch 5: thread entry after Reply; poll actions at the end.
    if (msg.hasReplyInfo && msg.id > 0 && !msg.scheduled &&
        (msg.isChannelPost || msg.replyCount > 0)) {
        size_t r = 0;
        for (size_t i = 0; i < menu.items.size(); i++)
            if (menu.items[i].action == static_cast<int>(MenuAction::kReply)) r = i + 1;
        menu.items.insert(menu.items.begin() + (long)r,
                          item(msg.isChannelPost ? i18n::trc("telim_menu_view_comments") : i18n::trc("telim_menu_view_replies"),
                               MenuAction::kViewReplies, CUI_ICON_MESSAGE_SQUARE,
                               true, false, nullptr));
    }
    if (msg.poll.valid) {
        bool voted = false;
        for (const auto &o : msg.poll.options) voted = voted || o.chosen;
        if (voted && !msg.poll.closed && !msg.poll.quiz && msg.poll.revoting)
            menu.items.push_back(item(i18n::trc("telim_menu_retract_vote"), MenuAction::kRetractVote,
                                      CUI_ICON_UNDO_2, true, false, nullptr));
        if (!msg.poll.anonymous && msg.poll.totalVoters > 0 &&
            (voted || msg.poll.closed))
            menu.items.push_back(item(i18n::trc("telim_menu_view_results"), MenuAction::kPollResults,
                                      CUI_ICON_CHART_BAR, true, false, nullptr));
        if (mine && !msg.poll.closed && !msg.scheduled && msg.id > 0)
            menu.items.push_back(item(msg.poll.quiz ? i18n::trc("telim_menu_stop_quiz") : i18n::trc("telim_menu_stop_poll"),
                                      MenuAction::kStopPoll, CUI_ICON_CIRCLE_X,
                                      true, true, nullptr));
    }
    // Batch 13: commerce actions and paid reactions.
    if (msg.id > 0 && !msg.scheduled) {
        if (msg.commerceKind == "invoice") {
            bool paid = msg.commerceJson.find("\"receipt_message_id\":0") ==
                            std::string::npos &&
                        msg.commerceJson.find("\"receipt_message_id\"") !=
                            std::string::npos;
            menu.items.push_back(item(paid ? i18n::trc("telim_menu_view_receipt")
                                           : i18n::trc("telim_menu_pay_invoice"),
                                      paid ? MenuAction::kViewReceipt : MenuAction::kPayInvoice,
                                      CUI_ICON_CREDIT_CARD, true, false, nullptr));
        } else if (msg.commerceKind == "paidMedia") {
            menu.items.push_back(item(i18n::trc("telim_menu_unlock_media"),
                                      MenuAction::kUnlockPaidMedia, CUI_ICON_LOCK,
                                      true, false, nullptr));
        } else if (msg.commerceKind == "giveaway") {
            menu.items.push_back(item(i18n::trc("telim_menu_giveaway_info"),
                                      MenuAction::kGiveawayInfo, CUI_ICON_GIFT,
                                      true, false, nullptr));
        } else if (msg.commerceKind == "giftCode") {
            menu.items.push_back(item(i18n::trc("telim_menu_use_gift_code"),
                                      MenuAction::kUseGiftCode, CUI_ICON_GIFT,
                                      true, false, nullptr));
        }
        if (msg.isChannelPost && !mine)
            menu.items.push_back(item(i18n::trc("telim_menu_send_stars"),
                                      MenuAction::kSendStars, CUI_ICON_STAR,
                                      true, false, nullptr));
    }
    return menu;
}

Menu muteDurationMenu(bool muted) {
    Menu menu;
    // menu.md §2.3: ToggleMuteForever flips mute on/off; the full menu
    // offers preset durations and a custom duration. The 8-hour default
    // (kMuteDurSecondsDefault = 8 * 3600) is the first preset.
    if (muted) {
        menu.items.push_back(item(i18n::trc("telim_menu_unmute"), MenuAction::kUnmuteAction,
                                  CUI_ICON_VOLUME_2, true, false, "volume"));
    } else {
        menu.items.push_back(item(i18n::trc("telim_menu_mute_forever"), MenuAction::kMuteForever,
                                  CUI_ICON_VOLUME_X, true, false, "mute"));
        menu.items.push_back(item("Mute for 1 hour", MenuAction::kMute1Hour,
                                  CUI_ICON_CLOCK, true, false, "clock"));
        menu.items.push_back(item("Mute for 8 hours", MenuAction::kMute8Hours,
                                  CUI_ICON_CLOCK, true, false, "clock"));
        menu.items.push_back(item("Mute for 2 days", MenuAction::kMute2Days,
                                  CUI_ICON_CLOCK, true, false, "clock"));
        menu.items.push_back(item(i18n::trc("telim_menu_custom_duration"), MenuAction::kMuteCustom,
                                  CUI_ICON_CLOCK, true, false, "clock"));
    }
    return menu;
}

Menu sendOptionsMenu(bool canSchedule, bool canSendWhenOnline) {
    Menu menu;
    // menu.md §3 rows 1-3 (FillSendMenu): silent send, schedule, send
    // when online (only for Type::ScheduledToUser — the flag stands in
    // for that here).
    menu.items.push_back(item(i18n::trc("lng_send_silent_message"), MenuAction::kSendSilent,
                              CUI_ICON_BELL, true, false, "bell"));
    MenuItem schedule = item(i18n::trc("lng_schedule_message"), MenuAction::kSchedule,
                             CUI_ICON_CLOCK, true, false, "schedule");
    schedule.enabled = canSchedule;
    menu.items.push_back(schedule);
    MenuItem online = item(i18n::trc("telim_send_when_online"), MenuAction::kSendWhenOnline,
                           CUI_ICON_CLOCK, true, false, "clock");
    online.enabled = canSendWhenOnline;
    menu.items.push_back(online);
    return menu;
}

int64_t muteActionSeconds(MenuAction action) {
    switch (action) {
        case MenuAction::kMuteForever: return -1;
        case MenuAction::kMute1Hour: return 3600;
        case MenuAction::kMute8Hours: return 8 * 3600;
        case MenuAction::kMute2Days: return 2 * 24 * 3600;
        case MenuAction::kMuteCustom: return -2;  // needs the picker
        case MenuAction::kUnmute:
        case MenuAction::kUnmuteAction: return 0;
        default: return -2;
    }
}

const char *disabledReason(const Menu &menu, MenuAction action) {
    for (const MenuItem &it : menu.items) {
        if (it.action == (int)action && !it.enabled) {
            return "This action is not available here.";
        }
    }
    return nullptr;
}

const char *sendActionNote(MenuAction action) {
    (void)action;
    return nullptr;  // all send-options rows are implemented now
}

int drawMenu(cui_ctx *ui, const char *id, const Menu &menu) {
    if (!ui || !id) return 0;
    int chosen = 0;
    if (cui_context_menu_begin(ui, id)) {
        chosen = renderMenuItems(ui, menu);
        cui_context_menu_end(ui);
    }
    return chosen;
}

int drawPopoverMenu(cui_ctx *ui, const char *id, const Menu &menu) {
    if (!ui || !id) return 0;
    int chosen = 0;
    cui_popover_opts po{};
    po.placement = CUI_PLACE_BOTTOM_START;
    po.width = 220;
    if (cui_popover_begin(ui, id, &po)) {
        chosen = renderMenuItems(ui, menu);
        cui_popover_end(ui);
    }
    return chosen;
}

int drawContextMenu(cui_ctx *ui, const char *id, const Menu &menu) {
    if (!ui || !id) return 0;
    int chosen = 0;
    if (cui_context_menu_begin(ui, id)) {
        chosen = renderMenuItems(ui, menu);
        cui_context_menu_end(ui);
    }
    return chosen;
}

}  // namespace telim::menu
