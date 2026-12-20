// Telim — batch 13 dialogs (see premium_view.h).

#include "ui/premium_view.h"

#include <cstdio>
#include <ctime>

namespace telim::premium {

namespace {

int64_t nowSec() { return (int64_t)std::time(nullptr); }

void track(State &s, const Sender &send, const Json &req, Req kind) {
    if (s.mock || !send) return;
    int64_t extra = send(req);
    if (extra != 0) s.pending[extra] = kind;
}

void mockToast(State &s, const std::string &what) {
    s.toast = what + " (mock: nothing sent)";
}

std::string nameOf(const State &s, int64_t id) {
    auto it = s.names.find(id);
    if (it != s.names.end()) return it->second;
    if (id == 0) return "Anonymous";
    return "User " + std::to_string(id);
}

void muted(cui_ctx *ui, const std::string &t) { cui_muted(ui, t.c_str()); }

bool primary(cui_ctx *ui, const char *label, const char *icon = nullptr,
             bool disabled = false) {
    cui_button_opts o{};
    o.variant = CUI_BUTTON_PRIMARY;
    o.full_width = true;
    o.icon = icon;
    o.disabled = disabled;
    return cui_button_ex(ui, label, &o);
}

bool secondary(cui_ctx *ui, const char *label, const char *icon = nullptr) {
    cui_button_opts o{};
    o.variant = CUI_BUTTON_SECONDARY;
    o.icon = icon;
    return cui_button_ex(ui, label, &o);
}

bool small(cui_ctx *ui, const char *label, cui_button_variant v = CUI_BUTTON_GHOST) {
    cui_button_opts o{};
    o.variant = v;
    o.size = CUI_SIZE_SM;
    return cui_button_ex(ui, label, &o);
}

void badge(cui_ctx *ui, const std::string &t, cui_tone tone) {
    cui_badge_opts o{};
    o.tone = tone;
    cui_badge_ex(ui, t.c_str(), &o);
}

// Big centred balance line: "⭐ 1,250".
void balanceHeader(cui_ctx *ui, const StarAmount &a, const char *caption) {
    cui_box col{};
    col.align = CUI_ALIGN_CENTER;
    col.gap = 2;
    col.pad_y = 6;
    cui_column_begin(ui, &col);
    {
        // The star is an icon: the UI font has no colour emoji.
        cui_box row{};
        row.gap = 8;
        row.align = CUI_ALIGN_CENTER;
        cui_row_begin(ui, &row);
        cui_icon(ui, CUI_ICON_STAR, 26, CUI_COLOR_ACCENT);
        std::string t = formatStarAmount(a);
        cui_text_opts to{};
        to.font = CUI_FONT_DISPLAY;
        to.size = 30;
        cui_text_ex(ui, t.c_str(), &to);
        cui_box_end(ui);
    }
    cui_muted(ui, caption);
    cui_box_end(ui);
}

void listRow(cui_ctx *ui, const std::string &title, const std::string &sub,
             const std::string &trailing, const char *icon) {
    cui_list_item_opts o{};
    o.icon = icon;
    o.subtitle = sub.empty() ? nullptr : sub.c_str();
    o.trailing = trailing.empty() ? nullptr : trailing.c_str();
    cui_list_item_ex(ui, title.c_str(), &o);
}

void scrollBegin(cui_ctx *ui, const char *id, float h) {
    cui_scroll_opts so{};
    so.id = id;
    so.height = cui_size{CUI_SIZE_FIXED, h};
    so.gap = 2;
    so.fade_edges = true;
    cui_scroll_begin(ui, &so);
}

void requestLink(State &s, const Sender &send, const Json &linkType,
                 const std::string &fallback) {
    if (s.mock || !send || linkType.isNull() || !linkType.isObject()) {
        s.handOffUrl = fallback;
        return;
    }
    track(s, send, reqGetInternalLink(linkType, true), Req::InternalLink);
}

const char *screenTitle(Screen sc) {
    switch (sc) {
        case Screen::Premium: return "Telegram Premium";
        case Screen::GiftCode: return "Gift code";
        case Screen::Giveaway: return "Giveaway";
        case Screen::LaunchGiveaway: return "Start prepaid giveaway";
        case Screen::GiftPremium: return "Gift Premium";
        case Screen::Stars: return "Telegram Stars";
        case Screen::Subscriptions: return "Subscriptions";
        case Screen::BuyStars: return "Buy Stars";
        case Screen::PaidReaction: return "Send Stars";
        case Screen::PaidMedia: return "Paid content";
        case Screen::Boosts: return "Boosts";
        case Screen::BusinessLinks: return "Chat links";
        case Screen::BusinessBot: return "Chatbots";
        case Screen::QuickReplies: return "Quick replies";
        case Screen::Greeting: return "Greeting message";
        case Screen::Away: return "Away message";
        case Screen::Invoice: return "Invoice";
        case Screen::None: break;
    }
    return "";
}

}  // namespace

// ---------------------------------------------------------------- mock
void seedMock(State &s) {
    s.mock = true;
    s.myUserId = 1;
    s.names = {{1, "You"}, {2, "Alice Fluid"}, {3, "Bob Stone"},
               {4, "Maya Lin"}, {5, "Jonas Weber"}, {6, "Priya Nair"},
               {-1001, "Telim News"}, {-1002, "Design Weekly"},
               {777, "ShopBot"}, {778, "Support Bot"}};
    s.premium = PremiumStatus{};
    s.premium.loaded = true;
    s.premium.stateText = "";
    s.premium.options = {
        {12, "USD", 3599, 40, false, false, Json()},
        {6, "USD", 2399, 20, false, false, Json()},
        {1, "USD", 499, 0, false, false, Json()},
    };
    s.features = defaultPremiumFeatures();
    s.balance = {1250, 500000000};
    s.tx.clear();
    int64_t d = 1766300000;
    auto tx = [&](const char *id, int64_t stars, const char *type, int64_t peer,
                  int64_t date, bool refund = false, const char *title = "") {
        StarTransaction t;
        t.id = id;
        t.amount = {stars, 0};
        t.type = type;
        t.peerId = peer;
        t.date = date;
        t.isRefund = refund;
        t.productTitle = title;
        s.tx.push_back(t);
    };
    tx("t1", 1000, "starTransactionTypeFragmentDeposit", 0, d);
    tx("t2", -50, "starTransactionTypeChannelPaidReactionSend", -1001, d - 3600);
    tx("t3", -250, "starTransactionTypeChannelSubscriptionPurchase", -1002, d - 86400);
    tx("t4", 120, "starTransactionTypeBotInvoicePurchase", 777, d - 2 * 86400, true, "Fluid sticker pack");
    tx("t5", -120, "starTransactionTypeBotInvoicePurchase", 777, d - 3 * 86400, false, "Fluid sticker pack");
    tx("t6", 500, "starTransactionTypeUserDeposit", 2, d - 5 * 86400);
    tx("t7", -25, "starTransactionTypeChannelPaidMediaPurchase", -1001, d - 6 * 86400);
    s.subs.clear();
    StarSubscription a;
    a.id = "sub1"; a.chatId = -1002; a.expirationDate = d + 20 * 86400;
    a.period = 2592000; a.stars = 250; a.canReuse = true;
    StarSubscription b;
    b.id = "sub2"; b.chatId = 778; b.isBot = true; b.title = "Support Pro";
    b.expirationDate = d + 9 * 86400; b.period = 2592000; b.stars = 99;
    b.isCanceled = true;
    StarSubscription c;
    c.id = "sub3"; c.chatId = -1001; c.expirationDate = d - 86400;
    c.period = 2592000; c.stars = 100; c.canReuse = true;
    s.subs = {a, b, c};
    s.starOptions = {{100, "USD", 199, false}, {250, "USD", 499, false},
                     {500, "USD", 999, false}, {1000, "USD", 1999, false},
                     {2500, "USD", 4999, false}, {10000, "USD", 19999, true}};
    s.giftOptions = {{3, 1000}, {6, 1500}, {12, 2500}};
    s.reactors = {{2, 500, true, false, false}, {1, 120, true, true, false},
                  {0, 100, true, false, true}, {4, 50, false, false, false}};
    s.boost = BoostStatus{};
    s.boost.loaded = true;
    s.boost.url = "https://t.me/boost/telimnews";
    s.boost.level = 3;
    s.boost.boostCount = 42;
    s.boost.currentLevelBoosts = 35;
    s.boost.nextLevelBoosts = 55;
    s.boost.giftCodeBoosts = 6;
    s.boost.premiumMembers = 318;
    s.boost.premiumPercent = 4.7;
    s.boost.prepaid = {{9001, 10, 3, 0, 40, d - 7 * 86400}};
    s.boosts = BoostList{};
    s.boosts.total = 42;
    s.boosts.items = {
        {"b1", 4, "premium", 2, "", 0, false, d - 10 * 86400, d + 20 * 86400},
        {"b2", 1, "premium", 5, "", 0, false, d - 3 * 86400, d + 27 * 86400},
        {"b3", 1, "giftCode", 6, "GIFT6PRIYA", 0, false, d - 2 * 86400, d + 88 * 86400},
        {"b4", 1, "giveaway", 0, "", 0, true, d - 86400, d + 89 * 86400},
    };
    s.levelFeatures = {"4 stories per day", "3 custom emoji reactions",
                       "8 name colours", "Reply logo", "Emoji status",
                       "Voice-to-text for members"};
    s.slots = {{1, -1001, d + 20 * 86400, 0}, {2, 0, 0, 0}};
    s.links = {
        {"https://t.me/m/AbCdEf123", "Pricing question",
         "Hi! I'd like to know more about your pricing.", 128},
        {"https://t.me/m/QwErTy456", "", "Hello, I'm interested in a demo.", 7},
    };
    s.bot = ConnectedBot{true, 778, true, true};
    s.quickReplies = {{11, "hello", "Hi! Thanks for reaching out. How can I help?", 1},
                      {12, "hours", "We're open Mon–Fri 09:00–18:00 (CET).", 1},
                      {13, "pricing", "Our plans start at 9 USD/month.", 2}};
    s.greetingOn = true;
    s.awayOn = false;
}

// ---------------------------------------------------------------- open
void openScreen(State &s, Screen screen, bool mock, const Sender &send) {
    s.mock = mock;
    s.open = true;
    s.screen = screen;
    s.toast.clear();
    switch (screen) {
        case Screen::Premium:
            if (s.features.empty()) s.features = defaultPremiumFeatures();
            if (!s.premiumRequested) {
                s.premiumRequested = true;
                track(s, send, reqGetPremiumState(), Req::PremiumState);
                track(s, send, reqGetPremiumFeatures(), Req::Features);
            }
            break;
        case Screen::Stars:
            if (!s.txRequested) {
                s.txRequested = true;
                track(s, send, reqGetStarTransactions(s.myUserId, TxFilter::All, "", 50), Req::Tx);
            }
            break;
        case Screen::Subscriptions:
            if (!s.subsRequested) {
                s.subsRequested = true;
                track(s, send, reqGetStarSubscriptions(false, ""), Req::Subs);
            }
            break;
        case Screen::GiftPremium:
            if (mock && s.giftUserId == 0) {
                s.giftUserId = 2;
                s.giftUserName = "Alice Fluid";
            }
            if (!mock && s.giftOptions.empty())
                track(s, send, reqGetPremiumGiftPaymentOptions(), Req::GiftOptions);
            break;
        case Screen::BuyStars:
            if (s.starOptions.empty())
                track(s, send, reqGetStarPaymentOptions(), Req::StarOptions);
            break;
        case Screen::BusinessLinks:
            s.editingLink = -2;
            track(s, send, reqGetBusinessChatLinks(), Req::Links);
            break;
        case Screen::BusinessBot:
            track(s, send, reqGetConnectedBot(), Req::Bot);
            break;
        case Screen::QuickReplies:
        case Screen::Greeting:
        case Screen::Away:
            s.editingQR = -2;
            track(s, send, reqLoadQuickReplies(), Req::LoadQR);
            break;
        default:
            break;
    }
}

void openGiftCode(State &s, const std::string &code, bool mock,
                  const Sender &send) {
    openScreen(s, Screen::GiftCode, mock, send);
    std::snprintf(s.codeBuf, sizeof s.codeBuf, "%s", code.c_str());
    s.code = GiftCodeInfo{};
    s.codeError.clear();
    s.codeApplied = false;
    s.codeChecked = code;
    if (code.empty()) return;
    if (mock) {
        s.code.valid = true;
        s.code.creatorId = -1001;
        s.code.creatorIsChat = true;
        s.code.creationDate = 1766200000;
        s.code.isFromGiveaway = true;
        s.code.monthCount = 3;
        return;
    }
    track(s, send, reqCheckGiftCode(code), Req::CheckCode);
}

void openGiveaway(State &s, int64_t chatId, int64_t messageId,
                  const std::string &chatTitle, const std::string &prize,
                  int32_t winners, bool mock, const Sender &send) {
    openScreen(s, Screen::Giveaway, mock, send);
    s.chatId = chatId;
    s.messageId = messageId;
    s.chatTitle = chatTitle;
    s.giveawayPrize = prize;
    s.giveawayWinners = winners;
    s.giveaway = GiveawayInfo{};
    if (mock) {
        s.giveaway.valid = true;
        s.giveaway.creationDate = 1766100000;
        s.giveaway.status = "giveawayParticipantStatusParticipating";
        return;
    }
    track(s, send, reqGetGiveawayInfo(chatId, messageId), Req::Giveaway);
}

void openPaidReaction(State &s, int64_t chatId, int64_t messageId,
                      const std::string &chatTitle,
                      const std::vector<PaidReactor> &reactors, bool mock,
                      const Sender &send) {
    openScreen(s, Screen::PaidReaction, mock, send);
    s.chatId = chatId;
    s.messageId = messageId;
    s.chatTitle = chatTitle;
    if (!reactors.empty() || !mock) s.reactors = reactors;
    s.prSent = false;
    s.prStars = 50;
    s.prSlider = 50;
}

void openPaidMedia(State &s, int64_t chatId, int64_t messageId,
                   const PaidMediaMessage &m, bool mock) {
    s.mock = mock;
    s.open = true;
    s.screen = Screen::PaidMedia;
    s.chatId = chatId;
    s.messageId = messageId;
    s.paidMedia = m;
}

void openInvoice(State &s, int64_t chatId, int64_t messageId,
                 const InvoiceMessage &m, bool mock) {
    s.mock = mock;
    s.open = true;
    s.screen = Screen::Invoice;
    s.chatId = chatId;
    s.messageId = messageId;
    s.invoice = m;
}

void openBoosts(State &s, int64_t chatId, const std::string &title,
                bool isChannel, const std::string &username, bool canManage,
                bool mock, const Sender &send) {
    openScreen(s, Screen::Boosts, mock, send);
    s.boostChatId = chatId;
    s.chatTitle = title;
    s.boostIsChannel = isChannel;
    s.boostUsername = username;
    s.canManageBoosts = canManage;
    s.boostTab = 0;
    s.boosted = false;
    if (mock) return;
    s.boost = BoostStatus{};
    s.boosts = BoostList{};
    s.levelFeatures.clear();
    track(s, send, reqGetChatBoostStatus(chatId), Req::BoostStatus);
    track(s, send, reqGetAvailableBoostSlots(), Req::Slots);
    if (canManage)
        track(s, send, reqGetChatBoosts(chatId, false, "", 50), Req::Boosts);
}

void openGiftPremium(State &s, int64_t userId, const std::string &name,
                     bool mock, const Sender &send) {
    openScreen(s, Screen::GiftPremium, mock, send);
    s.giftUserId = userId;
    s.giftUserName = name;
    s.giftChoice = 0;
    s.gifted = false;
    if (!mock) {
        s.giftOptions.clear();
        track(s, send, reqGetPremiumGiftPaymentOptions(), Req::GiftOptions);
    }
}

// ---------------------------------------------------------------- frames
bool applyFrame(State &s, const Json &frame) {
    const std::string t = frame.tdType();
    // Observed updates (never consumed: other modules may want them).
    if (t == "updateOwnedStarCount") {
        s.balance = parseStarAmount(frame.find("star_amount"));
        return false;
    }
    if (t == "updateQuickReplyShortcut") {
        if (const Json *sc = frame.find("shortcut")) {
            QuickReply q = parseQuickReply(*sc);
            bool found = false;
            for (auto &x : s.quickReplies)
                if (x.id == q.id) x = q, found = true;
            if (!found) s.quickReplies.push_back(q);
        }
        return false;
    }
    if (t == "updateQuickReplyShortcutDeleted") {
        int32_t id = 0;
        if (const Json *v = frame.find("shortcut_id")) id = (int32_t)v->asInt();
        for (size_t i = 0; i < s.quickReplies.size(); i++)
            if (s.quickReplies[i].id == id) {
                s.quickReplies.erase(s.quickReplies.begin() + (long)i);
                break;
            }
        return false;
    }
    const Json *ex = frame.find("@extra");
    if (!ex) return false;
    auto it = s.pending.find(ex->asInt());
    if (it == s.pending.end()) return false;
    Req kind = it->second;
    s.pending.erase(it);
    if (t == "error") {
        const Json *m = frame.find("message");
        std::string msg = m ? m->asString() : "Request failed";
        if (kind == Req::CheckCode || kind == Req::ApplyCode)
            s.codeError = msg == "PREMIUM_GIFT_CODE_INVALID" || msg == "GIFT_CODE_INVALID"
                              ? "This gift code is invalid."
                              : msg;
        else if (kind == Req::AddPaid || kind == Req::CommitPaid ||
                 kind == Req::GiftStars) {
            if (msg.find("BALANCE_TOO_LOW") != std::string::npos) {
                s.screen = Screen::BuyStars;
                s.toast = "Not enough Stars";
            } else {
                s.toast = msg;
            }
        } else
            s.toast = msg;
        return true;
    }
    switch (kind) {
        case Req::PremiumState: s.premium = parsePremiumState(frame); break;
        case Req::Features: {
            auto f = parsePremiumFeatures(frame);
            if (!f.empty()) s.features = f;
            break;
        }
        case Req::InternalLink: {
            const Json *u = frame.find("url");
            std::string url = u ? u->asString() : "";
            if (isHandOffUrl(url)) s.handOffUrl = url;
            else s.toast = "No payment link available";
            break;
        }
        case Req::CheckCode:
            s.code = parseGiftCodeInfo(frame);
            break;
        case Req::ApplyCode:
            s.codeApplied = true;
            s.isPremium = true;
            s.toast = "Gift code activated. Welcome to Premium!";
            break;
        case Req::Giveaway: s.giveaway = parseGiveawayInfo(frame); break;
        case Req::Launch:
            s.launched = true;
            s.toast = "Giveaway started";
            break;
        case Req::GiftStars:
            s.gifted = true;
            s.toast = "Premium gifted";
            break;
        case Req::GiftOptions: {
            s.giftOptions.clear();
            if (const Json *arr = frame.find("options"); arr && arr->isArray())
                for (const Json &o : arr->arr) {
                    const Json *st = o.find("star_count");
                    const Json *mc = o.find("month_count");
                    if (st && st->asInt() > 0 && mc)
                        s.giftOptions.push_back({(int32_t)mc->asInt(), st->asInt()});
                }
            break;
        }
        case Req::Tx: {
            StarTransactionPage p = parseStarTransactions(frame);
            s.balance = p.balance;
            if (s.txOffset.empty()) s.tx = p.items;
            else s.tx.insert(s.tx.end(), p.items.begin(), p.items.end());
            s.txOffset = p.nextOffset;
            break;
        }
        case Req::Subs: {
            StarSubscriptionPage p = parseStarSubscriptions(frame);
            s.subs = p.items;
            s.balance = p.balance;
            s.neededStars = p.requiredStars;
            break;
        }
        case Req::EditSub:
        case Req::ReuseSub:
            s.subsRequested = false;
            s.toast = kind == Req::ReuseSub ? "Subscription renewed" : "Subscription updated";
            break;
        case Req::StarOptions: s.starOptions = parseStarPaymentOptions(frame); break;
        case Req::AddPaid: break;  // commit follows
        case Req::CommitPaid:
            s.prSent = true;
            s.toast = "Stars sent";
            break;
        case Req::BoostStatus: s.boost = parseBoostStatus(frame); break;
        case Req::Boosts: s.boosts = parseChatBoosts(frame); break;
        case Req::BoostLink: {
            const Json *l = frame.find("link");
            if (l) s.boost.url = l->asString();
            break;
        }
        case Req::Slots: s.slots = parseBoostSlots(frame); break;
        case Req::BoostChat:
            s.slots = parseBoostSlots(frame);
            s.boosted = true;
            s.boost.boostCount++;
            s.toast = "Boosted!";
            break;
        case Req::LevelFeatures: s.levelFeatures = parseLevelFeatures(frame); break;
        case Req::Links: s.links = parseBusinessChatLinks(frame); break;
        case Req::CreateLink: s.links.push_back(parseBusinessChatLink(frame)); break;
        case Req::EditLink: {
            BusinessChatLink l = parseBusinessChatLink(frame);
            for (auto &x : s.links)
                if (x.link == l.link) x = l;
            break;
        }
        case Req::DeleteLink: s.toast = "Link deleted"; break;
        case Req::Bot: s.bot = parseConnectedBot(frame); break;
        case Req::SetBot: s.toast = "Chatbot connected"; break;
        case Req::DeleteBot:
            s.bot = ConnectedBot{};
            s.toast = "Chatbot disconnected";
            break;
        case Req::LoadQR:
        case Req::RenameQR:
        case Req::DeleteQR:
        case Req::AddQR:
            break;  // the shortcut updates carry the data
        case Req::Greeting: s.toast = "Greeting message saved"; break;
        case Req::Away: s.toast = "Away message saved"; break;
    }
    return true;
}

// ---------------------------------------------------------------- screens
static void drawPremium(cui_ctx *ui, State &s, const Sender &send) {
    {
        cui_box col{};
        col.align = CUI_ALIGN_CENTER;
        col.gap = 4;
        cui_column_begin(ui, &col);
        cui_icon(ui, CUI_ICON_STAR, 40, CUI_COLOR_ACCENT);
        cui_text_opts to{};
        to.align = CUI_TEXT_CENTER;
        if (s.isPremium) {
            badge(ui, "Premium active", CUI_TONE_VIOLET);
            cui_text_ex(ui, "Thanks for supporting Telegram.", &to);
        } else {
            cui_text_ex(ui, "Go beyond the limits and unlock dozens of exclusive features.", &to);
        }
        if (!s.premium.stateText.empty()) muted(ui, s.premium.stateText);
        cui_box_end(ui);
    }
    scrollBegin(ui, "premium-features", 250);
    for (const auto &f : s.features)
        listRow(ui, f.title, f.description, "", CUI_ICON_SPARKLES);
    cui_scroll_end(ui);
    if (!s.isPremium) {
        const PremiumOption *best = nullptr;
        for (const auto &o : s.premium.options)
            if (!best || o.months > best->months) best = &o;
        std::string label = "Subscribe in browser";
        if (best)
            label = "Subscribe for " + perMonthPrice(*best);
        if (primary(ui, label.c_str(), CUI_ICON_EXTERNAL_LINK))
            requestLink(s, send, best ? best->paymentLink : Json(), premiumPageUrl());
        muted(ui, "Payment opens in your browser. Telim never handles your card.");
    }
    cui_box row{};
    row.gap = 8;
    cui_row_begin(ui, &row);
    if (secondary(ui, "Use gift code", CUI_ICON_GIFT)) openGiftCode(s, "", s.mock, send);
    if (secondary(ui, "Gift Premium", CUI_ICON_GIFT)) {
        int64_t uid = s.giftUserId ? s.giftUserId : 2;
        openGiftPremium(s, uid, nameOf(s, uid), s.mock, send);
    }
    cui_box_end(ui);
}

static void drawGiftCode(cui_ctx *ui, State &s, const Sender &send) {
    cui_input_opts io{};
    io.label = "Gift code or t.me/giftcode link";
    io.placeholder = "e.g. AbCdEfGh123";
    io.error = s.codeError.empty() ? nullptr : s.codeError.c_str();
    int r = cui_input_ex(ui, "giftcode-input", s.codeBuf, sizeof s.codeBuf, &io);
    std::string raw = s.codeBuf;
    std::string code = parseGiftCodeLink(raw);
    if (code.empty()) code = raw;
    if (((r & CUI_SUBMITTED) || small(ui, "Check code", CUI_BUTTON_OUTLINE)) &&
        !code.empty()) {
        if (s.mock) openGiftCode(s, code, true, send);
        else {
            s.code = GiftCodeInfo{};
            s.codeError.clear();
            s.codeChecked = code;
            track(s, send, reqCheckGiftCode(code), Req::CheckCode);
        }
    }
    if (!s.code.valid) {
        if (!s.codeChecked.empty() && s.codeError.empty() && !s.mock)
            muted(ui, "Checking…");
        return;
    }
    cui_card_opts co{};
    co.gap = 4;
    cui_card_begin(ui, &co);
    cui_heading(ui, ("Telegram Premium · " + giftCodeDuration(s.code)).c_str(), 4);
    listRow(ui, "From", nameOf(s, s.code.creatorId), "", CUI_ICON_GIFT);
    listRow(ui, "To", s.code.userId ? nameOf(s, s.code.userId) : "Anyone with the link", "", nullptr);
    listRow(ui, "Gift", s.code.isFromGiveaway ? "Giveaway prize" : "Gift", "", nullptr);
    listRow(ui, "Date", formatDate(s.code.creationDate), "", CUI_ICON_CLOCK);
    cui_card_end(ui);
    GiftCodeState st = giftCodeState(s.code, s.myUserId);
    if (s.codeApplied || st == GiftCodeState::UsedByMe) {
        badge(ui, "Activated", CUI_TONE_SUCCESS);
    } else if (st == GiftCodeState::Used) {
        badge(ui, "Already used on " + formatDate(s.code.useDate), CUI_TONE_WARNING);
    } else if (st == GiftCodeState::ForSomeoneElse) {
        badge(ui, "This code is for another user", CUI_TONE_WARNING);
    } else if (primary(ui, "Use gift code", CUI_ICON_CHECK)) {
        if (s.mock) {
            s.codeApplied = true;
            s.isPremium = true;
            mockToast(s, "Gift code applied");
        } else {
            track(s, send, reqApplyGiftCode(s.codeChecked), Req::ApplyCode);
        }
    }
    if (small(ui, "Copy link")) s.toast = "copy:" + giftCodeUrl(s.codeChecked);
}

static void drawGiveaway(cui_ctx *ui, State &s, const Sender &send) {
    cui_heading(ui, s.giveawayPrize.empty() ? "Giveaway" : s.giveawayPrize.c_str(), 3);
    if (s.giveawayWinners > 0)
        muted(ui, std::to_string(s.giveawayWinners) + " winners in " + s.chatTitle);
    if (!s.giveaway.valid) {
        muted(ui, "Loading giveaway details…");
        return;
    }
    listRow(ui, "Started", formatDate(s.giveaway.creationDate), "", CUI_ICON_CLOCK);
    if (s.giveaway.completed)
        listRow(ui, "Winners chosen", formatDate(s.giveaway.selectionDate), "", CUI_ICON_CLOCK);
    cui_alert_opts ao{};
    ao.tone = s.giveaway.isWinner ? CUI_TONE_SUCCESS : CUI_TONE_INFO;
    std::string text = giveawayStatusText(s.giveaway);
    ao.description = text.c_str();
    cui_alert_ex(ui, s.giveaway.completed ? "Results" : "Your status", &ao);
    if (s.giveaway.isWinner && !s.giveaway.giftCode.empty())
        if (primary(ui, "View my gift code", CUI_ICON_GIFT))
            openGiftCode(s, s.giveaway.giftCode, s.mock, send);
}

static void drawLaunchGiveaway(cui_ctx *ui, State &s, const Sender &send) {
    std::string what = s.prepaid.stars > 0
                           ? formatStars(s.prepaid.stars)
                           : monthsLabel(s.prepaid.months) + " of Premium";
    cui_heading(ui, ("Prepaid: " + what).c_str(), 4);
    muted(ui, std::to_string(s.prepaid.winnerCount) + " winners, " +
                  std::to_string(s.prepaid.boostCount) + " boosts for " + s.chatTitle);
    cui_slider_opts so{};
    so.step = 1;
    so.show_value = true;
    so.format = "%.0f days";
    cui_slider_ex(ui, "Ends in", &s.launchDays, 1, 30, &so);
    cui_checkbox_ex(ui, "Only new members", &s.launchOnlyNew, nullptr);
    cui_checkbox_ex(ui, "Show winners publicly", &s.launchPublicWinners, nullptr);
    cui_input_opts io{};
    io.label = "Additional prize (optional)";
    cui_input_ex(ui, "launch-prize", s.launchPrize, sizeof s.launchPrize, &io);
    GiveawayParams p;
    p.boostedChatId = s.boostChatId ? s.boostChatId : s.chatId;
    p.selectionDate = (int32_t)(nowSec() + (int64_t)s.launchDays * 86400);
    p.onlyNewMembers = s.launchOnlyNew;
    p.hasPublicWinners = s.launchPublicWinners;
    p.prizeDescription = s.launchPrize;
    std::string err = validateGiveaway(p, s.prepaid.winnerCount, nowSec());
    if (!err.empty()) muted(ui, err);
    if (s.launched) {
        badge(ui, "Giveaway started", CUI_TONE_SUCCESS);
        return;
    }
    if (primary(ui, "Start giveaway", CUI_ICON_ROCKET, !err.empty())) {
        if (s.mock) {
            s.launched = true;
            mockToast(s, "Giveaway started");
        } else {
            track(s, send, reqLaunchPrepaidGiveaway(s.prepaid.id, p, s.prepaid.winnerCount, s.prepaid.stars),
                  Req::Launch);
        }
    }
}

static void drawGiftPremium(cui_ctx *ui, State &s, const Sender &send) {
    if (s.giftUserId == 0) {
        muted(ui, "Open a private chat, then choose Gift Premium to gift that person.");
        return;
    }
    cui_text_ex(ui, ("Give " + s.giftUserName + " Telegram Premium, paid with your Stars.").c_str(), nullptr);
    muted(ui, "Balance: " + formatStarAmount(s.balance) + " Stars");
    if (s.giftOptions.empty()) {
        muted(ui, "Loading options…");
        return;
    }
    std::vector<std::string> labels;
    for (const auto &o : s.giftOptions)
        labels.push_back(monthsLabel(o.months) + " — " + formatStars(o.stars));
    std::vector<const char *> items;
    for (auto &l : labels) items.push_back(l.c_str());
    cui_radio_group(ui, "gift-premium-opt", items.data(), (int)items.size(), &s.giftChoice);
    cui_input_opts io{};
    io.label = "Message (optional)";
    cui_input_ex(ui, "gift-text", s.giftText, sizeof s.giftText, &io);
    if (s.gifted) {
        badge(ui, "Gift sent", CUI_TONE_SUCCESS);
        return;
    }
    if (s.giftChoice < 0 || s.giftChoice >= (int)s.giftOptions.size()) s.giftChoice = 0;
    const GiftOption &g = s.giftOptions[(size_t)s.giftChoice];
    bool enough = s.balance.stars >= g.stars;
    std::string label = "Gift for " + formatStars(g.stars);
    if (primary(ui, label.c_str(), CUI_ICON_GIFT)) {
        if (!enough) {
            s.neededStars = g.stars - s.balance.stars;
            openScreen(s, Screen::BuyStars, s.mock, send);
        } else if (s.mock) {
            s.gifted = true;
            s.balance.stars -= g.stars;
            mockToast(s, "Premium gifted");
        } else {
            track(s, send, reqGiftPremiumWithStars(s.giftUserId, g.stars, g.months, s.giftText),
                  Req::GiftStars);
        }
    }
}

static void drawStars(cui_ctx *ui, State &s, const Sender &send) {
    balanceHeader(ui, s.balance, "Your balance");
    cui_box row{};
    row.gap = 8;
    row.justify = CUI_JUSTIFY_CENTER;
    cui_row_begin(ui, &row);
    if (secondary(ui, "Buy Stars")) openScreen(s, Screen::BuyStars, s.mock, send);
    if (secondary(ui, "Subscriptions")) openScreen(s, Screen::Subscriptions, s.mock, send);
    if (secondary(ui, "Gift")) openGiftPremium(s, s.giftUserId ? s.giftUserId : 2,
                                               s.giftUserId ? s.giftUserName : nameOf(s, 2), s.mock, send);
    cui_box_end(ui);
    const char *tabs[] = {"All", "Incoming", "Outgoing"};
    int prev = s.txFilter;
    cui_segmented_opts sg{};
    sg.full_width = true;
    cui_segmented_ex(ui, "stars-filter", tabs, 3, &s.txFilter, &sg);
    (void)prev;
    std::vector<StarTransaction> list = filterTransactions(s.tx, (TxFilter)s.txFilter);
    scrollBegin(ui, "stars-tx", 260);
    if (list.empty()) muted(ui, "No transactions yet.");
    for (const auto &t : list) {
        std::string sub = nameOf(s, t.peerId);
        if (t.peerId == 0) sub = "Telegram";
        sub += " · " + formatDate(t.date);
        std::string amount = formatStarAmount(t.amount, true);
        listRow(ui, starTransactionTitle(t), sub, amount,
                t.isRefund ? CUI_ICON_REPEAT
                           : (t.incoming() ? CUI_ICON_PLUS_CIRCLE : CUI_ICON_STAR));
    }
    if (!s.txOffset.empty() && !s.mock && small(ui, "Load more")) {
        track(s, send, reqGetStarTransactions(s.myUserId, TxFilter::All, s.txOffset, 50), Req::Tx);
    }
    cui_scroll_end(ui);
}

static void drawSubscriptions(cui_ctx *ui, State &s, const Sender &send) {
    if (!s.subsRequested && !s.mock) {
        s.subsRequested = true;
        track(s, send, reqGetStarSubscriptions(false, ""), Req::Subs);
    }
    muted(ui, "Channels and bots you pay for in Stars.");
    if (s.subs.empty()) muted(ui, "No subscriptions.");
    scrollBegin(ui, "stars-subs", 300);
    int64_t now = s.mock ? 1766300000 : nowSec();
    for (size_t i = 0; i < s.subs.size(); i++) {
        StarSubscription &sub = s.subs[i];
        cui_push_id_int(ui, (int)i);
        cui_card_opts co{};
        co.gap = 2;
        co.pad = 10;
        cui_card_begin(ui, &co);
        std::string title = sub.isBot && !sub.title.empty() ? sub.title + " · " + nameOf(s, sub.chatId)
                                                            : nameOf(s, sub.chatId);
        cui_label(ui, title.c_str());
        muted(ui, subscriptionPriceText(sub) + " · " + subscriptionStatusText(sub, now));
        switch (subscriptionAction(sub, now)) {
            case SubAction::Cancel:
                if (small(ui, "Cancel subscription", CUI_BUTTON_DANGER)) {
                    if (s.mock) { sub.isCanceled = true; mockToast(s, "Subscription cancelled"); }
                    else track(s, send, reqEditStarSubscription(sub.id, true), Req::EditSub);
                }
                break;
            case SubAction::Renew:
                if (small(ui, "Renew subscription", CUI_BUTTON_OUTLINE)) {
                    if (s.mock) { sub.isCanceled = false; mockToast(s, "Subscription renewed"); }
                    else track(s, send, reqEditStarSubscription(sub.id, false), Req::EditSub);
                }
                break;
            case SubAction::Rejoin:
                if (small(ui, "Rejoin channel", CUI_BUTTON_OUTLINE)) {
                    if (s.mock) { sub.expirationDate = now + sub.period; mockToast(s, "Rejoined"); }
                    else track(s, send, reqReuseStarSubscription(sub.id), Req::ReuseSub);
                }
                break;
            case SubAction::None:
                break;
        }
        cui_card_end(ui);
        cui_pop_id(ui);
    }
    cui_scroll_end(ui);
}

static void drawBuyStars(cui_ctx *ui, State &s, const Sender &send) {
    (void)send;
    balanceHeader(ui, s.balance, "Current balance");
    if (s.neededStars > 0)
        muted(ui, "You need " + formatStars(s.neededStars) + " more.");
    muted(ui, "Stars are bought on Telegram's payment page in your browser. "
              "Your balance updates here once the purchase completes.");
    scrollBegin(ui, "stars-options", 240);
    if (s.starOptions.empty()) muted(ui, "Loading packages…");
    for (size_t i = 0; i < s.starOptions.size(); i++) {
        const StarOption &o = s.starOptions[i];
        cui_push_id_int(ui, (int)i);
        cui_list_item_opts lo{};
        lo.icon = CUI_ICON_STAR;
        std::string price = formatPrice(o.amount, o.currency);
        lo.trailing = price.c_str();
        std::string title = formatStars(o.stars);
        if (cui_list_item_ex(ui, title.c_str(), &lo)) {
            Json link = Json::makeObj();
            link.set("@type", Json::makeStr("internalLinkTypeStarPurchase"));
            link.set("star_count", Json::makeInt(o.stars));
            link.set("purpose", Json::makeStr("topup"));
            requestLink(s, send, link, starsPurchaseUrl());
        }
        cui_pop_id(ui);
    }
    cui_scroll_end(ui);
}

static void drawPaidReaction(cui_ctx *ui, State &s, const Sender &send) {
    muted(ui, "Support " + s.chatTitle + " with Stars. The author receives them.");
    {
        cui_box row{};
        row.gap = 6;
        row.wrap = true;
        cui_row_begin(ui, &row);
        for (int64_t p : paidReactionPresets()) {
            cui_push_id_int(ui, (int)p);
            cui_button_opts o{};
            o.size = CUI_SIZE_SM;
            o.variant = s.prStars == p ? CUI_BUTTON_PRIMARY : CUI_BUTTON_OUTLINE;
            o.icon = CUI_ICON_STAR;
            std::string l = groupThousands(p);
            if (cui_button_ex(ui, l.c_str(), &o)) {
                s.prStars = p;
                s.prSlider = (float)p;
            }
            cui_pop_id(ui);
        }
        cui_box_end(ui);
    }
    cui_slider_opts so{};
    so.step = 1;
    so.show_value = true;
    if (cui_slider_ex(ui, "Amount", &s.prSlider, 1, 2500, &so))
        s.prStars = clampPaidReaction((int64_t)s.prSlider);
    cui_checkbox_ex(ui, "Send anonymously (hide me from top senders)", &s.prAnonymous, nullptr);
    if (!s.reactors.empty()) {
        cui_heading(ui, "Top senders", 4);
        size_t shown = 0;
        for (const auto &r : s.reactors) {
            if (shown++ >= 3) break;
            std::string who = r.isMe ? std::string("You")
                              : r.isAnonymous ? std::string("Anonymous")
                                              : nameOf(s, r.senderId);
            cui_list_item_opts lo{};
            lo.avatar = who.c_str();
            std::string tr = groupThousands(r.stars) + " Stars";
            lo.trailing = tr.c_str();
            cui_list_item_ex(ui, who.c_str(), &lo);
        }
        muted(ui, "Total: " + formatStars(paidReactionTotal(s.reactors)));
    }
    std::string err = paidReactionError(s.prStars, s.balance.stars);
    muted(ui, "Balance: " + formatStarAmount(s.balance) + " Stars");
    if (s.prSent) {
        badge(ui, "Sent " + formatStars(s.prStars), CUI_TONE_SUCCESS);
        return;
    }
    std::string label = "Send " + formatStars(s.prStars);
    if (primary(ui, label.c_str(), CUI_ICON_STAR)) {
        if (s.prStars > s.balance.stars) {
            s.neededStars = s.prStars - s.balance.stars;
            openScreen(s, Screen::BuyStars, s.mock, send);
        } else if (s.mock) {
            s.prSent = true;
            s.balance.stars -= s.prStars;
            mockToast(s, "Stars sent");
        } else {
            // tdesktop keeps a short undo window before committing; Telim
            // commits right away (the reaction is final once sent).
            track(s, send, reqAddPaidReaction(s.chatId, s.messageId, s.prStars, s.prAnonymous),
                  Req::AddPaid);
            track(s, send, reqCommitPaidReaction(s.chatId, s.messageId), Req::CommitPaid);
        }
    }
    if (!err.empty() && s.prStars > s.balance.stars) muted(ui, err);
}

static void drawPaidMedia(cui_ctx *ui, State &s, const Sender &send) {
    (void)send;
    cui_icon(ui, CUI_ICON_LOCK, 36, CUI_COLOR_ACCENT);
    std::string what = s.paidMedia.count == 1 ? "1 photo or video"
                                             : std::to_string(s.paidMedia.count) + " photos or videos";
    cui_text_ex(ui, ("Unlock " + what + " for " + formatStars(s.paidMedia.stars) + ".").c_str(), nullptr);
    if (!s.paidMedia.caption.empty()) muted(ui, s.paidMedia.caption);
    muted(ui, "Balance: " + formatStarAmount(s.balance) + " Stars");
    if (!s.paidMedia.locked) {
        badge(ui, "Unlocked", CUI_TONE_SUCCESS);
        return;
    }
    std::string label = "Unlock for " + formatStars(s.paidMedia.stars);
    if (primary(ui, label.c_str(), CUI_ICON_STAR)) {
        if (s.paidMedia.stars > s.balance.stars) {
            s.neededStars = s.paidMedia.stars - s.balance.stars;
            openScreen(s, Screen::BuyStars, s.mock, send);
        } else {
            // Paid media is a Stars invoice on the message: the checkout
            // (getPaymentForm with inputInvoiceMessage) confirms it.
            s.payChatId = s.chatId;
            s.payMessageId = s.messageId;
            s.open = false;
        }
    }
}

static void drawInvoice(cui_ctx *ui, State &s, const Sender &send) {
    (void)send;
    const InvoiceMessage &m = s.invoice;
    cui_heading(ui, m.title.c_str(), 3);
    if (!m.description.empty()) cui_text_ex(ui, m.description.c_str(), nullptr);
    {
        cui_box row{};
        row.gap = 6;
        cui_row_begin(ui, &row);
        badge(ui, formatPrice(m.totalAmount, m.currency), CUI_TONE_ACCENT);
        if (m.isTest) badge(ui, "Test invoice", CUI_TONE_WARNING);
        if (m.needShipping) badge(ui, "Shipping", CUI_TONE_NEUTRAL);
        cui_box_end(ui);
    }
    if (m.receiptMessageId != 0) {
        badge(ui, "Paid", CUI_TONE_SUCCESS);
        if (primary(ui, "View receipt", CUI_ICON_CHECK)) {
            s.receiptChatId = s.chatId;
            s.receiptMessageId = m.receiptMessageId;
            s.open = false;
        }
        return;
    }
    if (primary(ui, ("Pay " + formatPrice(m.totalAmount, m.currency)).c_str(),
                CUI_ICON_CREDIT_CARD)) {
        s.payChatId = s.chatId;
        s.payMessageId = s.messageId;
        s.open = false;
    }
    muted(ui, isStarsCurrency(m.currency)
                  ? "Paid from your Stars balance."
                  : "Card details are never sent through Telegram: providers with "
                    "their own payment page open it in your browser.");
}

static void drawBoosts(cui_ctx *ui, State &s, const Sender &send) {
    const BoostStatus &b = s.boost;
    if (!b.loaded) {
        muted(ui, "Loading boosts…");
        return;
    }
    {
        cui_box row{};
        row.gap = 8;
        row.align = CUI_ALIGN_CENTER;
        cui_row_begin(ui, &row);
        cui_icon(ui, CUI_ICON_ZAP, 22, CUI_COLOR_ACCENT);
        cui_heading(ui, ("Level " + std::to_string(b.level)).c_str(), 3);
        cui_spacer(ui);
        badge(ui, std::to_string(b.boostCount) + " boosts", CUI_TONE_VIOLET);
        cui_box_end(ui);
    }
    cui_progress_opts po{};
    po.tone = CUI_TONE_VIOLET;
    po.height = 8;
    cui_progress_ex(ui, boostProgress(b), &po);
    int32_t left = boostsToNextLevel(b);
    muted(ui, left > 0 ? std::to_string(left) + " more boosts for level " + std::to_string(b.level + 1)
                       : "Maximum level reached");
    if (s.canManageBoosts) {
        const char *tabs[] = {"Overview", "Boosters", "Gift codes"};
        cui_segmented_opts sg{};
        sg.full_width = true;
        cui_segmented_ex(ui, "boost-tabs", tabs, 3, &s.boostTab, &sg);
    }
    if (s.boostTab == 0) {
        listRow(ui, "Premium subscribers", std::to_string(b.premiumMembers),
                [&] { char p[16]; std::snprintf(p, sizeof p, "%.1f%%", b.premiumPercent); return std::string(p); }(),
                CUI_ICON_STAR);
        if (s.levelFeatures.empty() && !s.mock) {
            s.levelFeatures.push_back("");  // request once
            track(s, send, reqGetBoostLevelFeatures(s.boostIsChannel, b.level + 1), Req::LevelFeatures);
        }
        bool any = false;
        for (const auto &f : s.levelFeatures) any = any || !f.empty();
        if (any) {
            cui_heading(ui, ("Level " + std::to_string(b.level + 1) + " unlocks").c_str(), 4);
            for (const auto &f : s.levelFeatures)
                if (!f.empty()) listRow(ui, f, "", "", CUI_ICON_CHECK);
        }
        std::string url = b.url.empty() ? boostUrl(s.boostUsername, s.boostChatId) : b.url;
        {
            cui_box row{};
            row.gap = 8;
            cui_row_begin(ui, &row);
            if (secondary(ui, "Copy boost link", CUI_ICON_LINK)) s.toast = "copy:" + url;
            if (s.canManageBoosts)
                for (const auto &pg : b.prepaid) {
                    cui_push_id_int(ui, (int)pg.id);
                    if (secondary(ui, "Start prepaid giveaway", CUI_ICON_GIFT)) {
                        s.prepaid = pg;
                        s.launched = false;
                        s.screen = Screen::LaunchGiveaway;
                    }
                    cui_pop_id(ui);
                    break;
                }
            cui_box_end(ui);
        }
        bool mine = false;
        for (int32_t id : b.appliedSlots) mine = mine || id != 0;
        if (s.boosted || mine) {
            badge(ui, "You boosted this channel", CUI_TONE_SUCCESS);
        } else if (primary(ui, s.boostIsChannel ? "Boost channel" : "Boost group", CUI_ICON_ZAP)) {
            int64_t now = s.mock ? 1766300000 : nowSec();
            std::vector<int32_t> slots = pickBoostSlots(s.slots, s.boostChatId, now);
            if (slots.empty()) {
                s.toast = s.isPremium ? "All your boosts are on cooldown"
                                      : "Boosting needs Telegram Premium";
                if (!s.isPremium) s.screen = Screen::Premium;
            } else if (s.mock) {
                s.boosted = true;
                s.boost.boostCount++;
                mockToast(s, "Boosted");
            } else {
                track(s, send, reqBoostChat(s.boostChatId, slots), Req::BoostChat);
            }
        }
        return;
    }
    bool codesOnly = s.boostTab == 2;
    scrollBegin(ui, "boost-list", 260);
    int shown = 0;
    for (const auto &bo : s.boosts.items) {
        if (codesOnly && bo.source == "premium") continue;
        shown++;
        std::string who = bo.isUnclaimed ? "Unclaimed" : nameOf(s, bo.userId);
        std::string sub = (bo.source == "premium" ? "Premium" : bo.source == "giftCode" ? "Gift code" : "Giveaway") +
                          std::string(" · until ") + formatDate(bo.expirationDate);
        std::string tr = bo.count > 1 ? "x" + std::to_string(bo.count) : "";
        cui_list_item_opts lo{};
        lo.avatar = who.c_str();
        lo.subtitle = sub.c_str();
        lo.trailing = tr.empty() ? nullptr : tr.c_str();
        cui_list_item_ex(ui, who.c_str(), &lo);
    }
    if (shown == 0) muted(ui, codesOnly ? "No boosts from gift codes yet." : "No boosts yet.");
    cui_scroll_end(ui);
}

static void drawBusinessLinks(cui_ctx *ui, State &s, const Sender &send) {
    if (s.editingLink != -2) {
        bool isNew = s.editingLink == -1;
        cui_input_opts t{};
        t.label = "Name (optional, only you see it)";
        cui_input_ex(ui, "biz-link-title", s.linkTitle, sizeof s.linkTitle, &t);
        cui_input_opts m{};
        m.label = "Message pre-filled for the customer";
        m.height = 80;
        cui_textarea_ex(ui, "biz-link-text", s.linkText, sizeof s.linkText, &m);
        cui_box row{};
        row.gap = 8;
        cui_row_begin(ui, &row);
        if (small(ui, "Cancel")) s.editingLink = -2;
        cui_spacer(ui);
        if (small(ui, isNew ? "Create link" : "Save", CUI_BUTTON_PRIMARY)) {
            if (s.mock) {
                if (isNew)
                    s.links.push_back({"https://t.me/m/Mock" + std::to_string(s.links.size() + 1),
                                       s.linkTitle, s.linkText, 0});
                else if (s.editingLink < (int)s.links.size()) {
                    s.links[(size_t)s.editingLink].title = s.linkTitle;
                    s.links[(size_t)s.editingLink].text = s.linkText;
                }
                mockToast(s, isNew ? "Link created" : "Link saved");
            } else if (isNew) {
                track(s, send, reqCreateBusinessChatLink(s.linkTitle, s.linkText), Req::CreateLink);
            } else if (s.editingLink < (int)s.links.size()) {
                track(s, send, reqEditBusinessChatLink(s.links[(size_t)s.editingLink].link, s.linkTitle, s.linkText),
                      Req::EditLink);
            }
            s.editingLink = -2;
        }
        cui_box_end(ui);
        return;
    }
    muted(ui, "Links that open a chat with you and fill in a message.");
    if (primary(ui, "Create a link", CUI_ICON_PLUS)) {
        s.editingLink = -1;
        s.linkTitle[0] = s.linkText[0] = 0;
    }
    scrollBegin(ui, "biz-links", 260);
    if (s.links.empty()) muted(ui, "No links yet.");
    for (size_t i = 0; i < s.links.size(); i++) {
        BusinessChatLink &l = s.links[i];
        cui_push_id_int(ui, (int)i);
        cui_card_opts co{};
        co.gap = 2;
        co.pad = 10;
        cui_card_begin(ui, &co);
        cui_label(ui, (l.title.empty() ? l.link : l.title).c_str());
        muted(ui, l.text + " · " + std::to_string(l.views) + (l.views == 1 ? " click" : " clicks"));
        cui_box row{};
        row.gap = 6;
        cui_row_begin(ui, &row);
        if (small(ui, "Copy")) s.toast = "copy:" + l.link;
        if (small(ui, "Edit")) {
            s.editingLink = (int)i;
            std::snprintf(s.linkTitle, sizeof s.linkTitle, "%s", l.title.c_str());
            std::snprintf(s.linkText, sizeof s.linkText, "%s", l.text.c_str());
        }
        bool del = small(ui, "Delete", CUI_BUTTON_DANGER);
        cui_box_end(ui);
        cui_card_end(ui);
        cui_pop_id(ui);
        if (del) {
            if (!s.mock) track(s, send, reqDeleteBusinessChatLink(l.link), Req::DeleteLink);
            else mockToast(s, "Link deleted");
            s.links.erase(s.links.begin() + (long)i);
            break;
        }
    }
    cui_scroll_end(ui);
}

static void drawBusinessBot(cui_ctx *ui, State &s, const Sender &send) {
    muted(ui, "A bot that answers customers in your private chats.");
    if (s.bot.present) {
        cui_card_opts co{};
        co.gap = 4;
        cui_card_begin(ui, &co);
        listRow(ui, nameOf(s, s.bot.botUserId), s.bot.allChats ? "All private chats" : "Selected chats",
                "", CUI_ICON_MESSAGE_SQUARE);
        bool reply = s.bot.canReply;
        if (cui_checkbox_ex(ui, "Can reply to messages", &reply, nullptr)) {
            s.bot.canReply = reply;
            if (s.mock) mockToast(s, "Chatbot updated");
            else track(s, send, reqSetConnectedBot(s.bot.botUserId, reply), Req::SetBot);
        }
        if (small(ui, "Disconnect", CUI_BUTTON_DANGER)) {
            if (s.mock) { s.bot = ConnectedBot{}; mockToast(s, "Chatbot disconnected"); }
            else track(s, send, reqDeleteConnectedBot(s.bot.botUserId), Req::DeleteBot);
        }
        cui_card_end(ui);
        return;
    }
    cui_input_opts io{};
    io.label = "Bot user id";
    io.placeholder = "Numeric id of the bot";
    io.hint = "Bots that support Telegram Business can be connected.";
    cui_input_ex(ui, "biz-bot", s.botBuf, sizeof s.botBuf, &io);
    cui_checkbox_ex(ui, "Can reply to messages", &s.botCanReply, nullptr);
    int64_t id = 0;
    try { id = std::stoll(s.botBuf); } catch (...) { id = 0; }
    if (primary(ui, "Connect", CUI_ICON_LINK, id <= 0)) {
        if (s.mock) {
            s.bot = ConnectedBot{true, id, s.botCanReply, true};
            mockToast(s, "Chatbot connected");
        } else {
            s.bot = ConnectedBot{true, id, s.botCanReply, true};
            track(s, send, reqSetConnectedBot(id, s.botCanReply), Req::SetBot);
        }
    }
}

static void drawQuickReplies(cui_ctx *ui, State &s, const Sender &send) {
    if (s.editingQR != -2) {
        bool isNew = s.editingQR == -1;
        cui_input_opts n{};
        n.label = "Shortcut (type /shortcut in a chat)";
        n.prefix = "/";
        n.error = s.qrError.empty() ? nullptr : s.qrError.c_str();
        cui_input_ex(ui, "qr-name", s.qrName, sizeof s.qrName, &n);
        if (isNew) {
            cui_input_opts m{};
            m.label = "Message";
            m.height = 80;
            cui_textarea_ex(ui, "qr-text", s.qrText, sizeof s.qrText, &m);
        }
        cui_box row{};
        row.gap = 8;
        cui_row_begin(ui, &row);
        if (small(ui, "Cancel")) s.editingQR = -2;
        cui_spacer(ui);
        if (small(ui, isNew ? "Add" : "Rename", CUI_BUTTON_PRIMARY)) {
            s.qrError = validateShortcutName(s.qrName);
            if (isNew && s.qrError.empty() && !s.qrText[0]) s.qrError = "Enter the message.";
            if (s.qrError.empty()) {
                if (s.mock) {
                    if (isNew) s.quickReplies.push_back({(int32_t)(100 + s.quickReplies.size()), s.qrName, s.qrText, 1});
                    else if (s.editingQR < (int)s.quickReplies.size())
                        s.quickReplies[(size_t)s.editingQR].name = s.qrName;
                    mockToast(s, "Quick reply saved");
                } else if (isNew) {
                    track(s, send, reqAddQuickReplyMessage(s.qrName, s.qrText), Req::AddQR);
                } else if (s.editingQR < (int)s.quickReplies.size()) {
                    track(s, send, reqRenameQuickReply(s.quickReplies[(size_t)s.editingQR].id, s.qrName),
                          Req::RenameQR);
                }
                s.editingQR = -2;
            }
        }
        cui_box_end(ui);
        return;
    }
    muted(ui, "Saved messages you send with a /shortcut in any chat.");
    if (primary(ui, "Add quick reply", CUI_ICON_PLUS)) {
        s.editingQR = -1;
        s.qrName[0] = s.qrText[0] = 0;
        s.qrError.clear();
    }
    scrollBegin(ui, "qr-list", 260);
    if (s.quickReplies.empty()) muted(ui, "No quick replies yet.");
    for (size_t i = 0; i < s.quickReplies.size(); i++) {
        QuickReply &q = s.quickReplies[i];
        cui_push_id_int(ui, (int)i);
        cui_box row{};
        row.gap = 6;
        row.align = CUI_ALIGN_CENTER;
        cui_row_begin(ui, &row);
        {
            cui_box col{};
            col.width = cui_size{CUI_SIZE_GROW, 1};
            cui_column_begin(ui, &col);
            cui_label(ui, ("/" + q.name).c_str());
            muted(ui, q.firstText + (q.messageCount > 1 ? " (+" + std::to_string(q.messageCount - 1) + ")" : ""));
            cui_box_end(ui);
        }
        bool rename = small(ui, "Rename");
        bool del = small(ui, "Delete", CUI_BUTTON_DANGER);
        cui_box_end(ui);
        cui_pop_id(ui);
        if (rename) {
            s.editingQR = (int)i;
            std::snprintf(s.qrName, sizeof s.qrName, "%s", q.name.c_str());
            s.qrError.clear();
        }
        if (del) {
            if (!s.mock) track(s, send, reqDeleteQuickReply(q.id), Req::DeleteQR);
            else mockToast(s, "Quick reply deleted");
            s.quickReplies.erase(s.quickReplies.begin() + (long)i);
            break;
        }
    }
    cui_scroll_end(ui);
}

static int shortcutPicker(cui_ctx *ui, const State &s, const char *id, int *choice) {
    std::vector<std::string> labels;
    for (const auto &q : s.quickReplies) labels.push_back("/" + q.name + " — " + q.firstText);
    std::vector<const char *> items;
    for (auto &l : labels) items.push_back(l.c_str());
    if (items.empty()) {
        muted(ui, "Add a quick reply first; its message is what gets sent.");
        return -1;
    }
    if (*choice < 0 || *choice >= (int)items.size()) *choice = 0;
    cui_radio_group(ui, id, items.data(), (int)items.size(), choice);
    return s.quickReplies[(size_t)*choice].id;
}

static void drawGreeting(cui_ctx *ui, State &s, const Sender &send) {
    muted(ui, "Greet new customers, or customers who haven't written for a while.");
    cui_switch_ex(ui, "Send greeting message", &s.greetingOn, nullptr);
    if (!s.greetingOn) {
        if (primary(ui, "Save")) {
            if (s.mock) mockToast(s, "Greeting off");
            else track(s, send, reqClearGreeting(), Req::Greeting);
        }
        return;
    }
    int32_t sc = shortcutPicker(ui, s, "greet-shortcut", &s.greetingShortcut);
    cui_slider_opts so{};
    so.step = 1;
    so.show_value = true;
    so.format = "%.0f days";
    cui_slider_ex(ui, "After inactivity of", &s.greetingDays, 7, 365, &so);
    if (primary(ui, "Save", nullptr, sc < 0)) {
        if (s.mock) mockToast(s, "Greeting message saved");
        else track(s, send, reqSetGreeting(sc, (int32_t)s.greetingDays), Req::Greeting);
    }
}

static void drawAway(cui_ctx *ui, State &s, const Sender &send) {
    muted(ui, "Reply automatically while you're away.");
    cui_switch_ex(ui, "Send away message", &s.awayOn, nullptr);
    if (!s.awayOn) {
        if (primary(ui, "Save")) {
            if (s.mock) mockToast(s, "Away message off");
            else track(s, send, reqClearAway(), Req::Away);
        }
        return;
    }
    int32_t sc = shortcutPicker(ui, s, "away-shortcut", &s.awayShortcut);
    cui_checkbox_ex(ui, "Only outside opening hours", &s.awayOutsideHours, nullptr);
    cui_checkbox_ex(ui, "Only when I'm offline", &s.awayOfflineOnly, nullptr);
    if (primary(ui, "Save", nullptr, sc < 0)) {
        if (s.mock) mockToast(s, "Away message saved");
        else track(s, send, reqSetAway(sc, s.awayOutsideHours, s.awayOfflineOnly), Req::Away);
    }
}

bool draw(cui_ctx *ui, State &s, const Sender &send, bool mock) {
    s.mock = mock;
    if (!s.open || s.screen == Screen::None) return false;
    cui_dialog_opts d{};
    d.width = 440;
    bool open = s.open;
    if (!cui_dialog_begin(ui, screenTitle(s.screen), &open, &d)) {
        s.open = open;
        return false;
    }
    switch (s.screen) {
        case Screen::Premium: drawPremium(ui, s, send); break;
        case Screen::GiftCode: drawGiftCode(ui, s, send); break;
        case Screen::Giveaway: drawGiveaway(ui, s, send); break;
        case Screen::LaunchGiveaway: drawLaunchGiveaway(ui, s, send); break;
        case Screen::GiftPremium: drawGiftPremium(ui, s, send); break;
        case Screen::Stars: drawStars(ui, s, send); break;
        case Screen::Subscriptions: drawSubscriptions(ui, s, send); break;
        case Screen::BuyStars: drawBuyStars(ui, s, send); break;
        case Screen::PaidReaction: drawPaidReaction(ui, s, send); break;
        case Screen::PaidMedia: drawPaidMedia(ui, s, send); break;
        case Screen::Boosts: drawBoosts(ui, s, send); break;
        case Screen::BusinessLinks: drawBusinessLinks(ui, s, send); break;
        case Screen::BusinessBot: drawBusinessBot(ui, s, send); break;
        case Screen::QuickReplies: drawQuickReplies(ui, s, send); break;
        case Screen::Greeting: drawGreeting(ui, s, send); break;
        case Screen::Away: drawAway(ui, s, send); break;
        case Screen::Invoice: drawInvoice(ui, s, send); break;
        case Screen::None: break;
    }
    cui_dialog_end(ui);
    if (!open) s.open = false;
    return s.open;
}

static Screen g_requested = Screen::None;
void requestScreen(Screen screen) { g_requested = screen; }
Screen takeRequestedScreen() {
    Screen s = g_requested;
    g_requested = Screen::None;
    return s;
}

bool openDebug(State &s, const std::string &v, const Sender &send) {
    seedMock(s);
    if (v == "premium") openScreen(s, Screen::Premium, true, send);
    else if (v == "giftcode") openGiftCode(s, "AbCdEfGh123", true, send);
    else if (v == "giveaway")
        openGiveaway(s, -1001, 501, "Telim News", "3 months of Telegram Premium", 10, true, send);
    else if (v == "stars") openScreen(s, Screen::Stars, true, send);
    else if (v == "subscriptions") openScreen(s, Screen::Subscriptions, true, send);
    else if (v == "buystars") openScreen(s, Screen::BuyStars, true, send);
    else if (v == "paidreaction")
        openPaidReaction(s, -1001, 502, "Telim News", s.reactors, true, send);
    else if (v == "paidmedia") {
        PaidMediaMessage m;
        m.valid = true;
        m.stars = 25;
        m.count = 3;
        m.caption = "Behind the scenes of the Fluid redesign";
        openPaidMedia(s, -1001, 503, m, true);
    } else if (v == "boosts")
        openBoosts(s, -1001, "Telim News", true, "telimnews", true, true, send);
    else if (v == "business") openScreen(s, Screen::BusinessLinks, true, send);
    else if (v == "chatbot") openScreen(s, Screen::BusinessBot, true, send);
    else if (v == "quickreplies") openScreen(s, Screen::QuickReplies, true, send);
    else if (v == "greeting") openScreen(s, Screen::Greeting, true, send);
    else if (v == "away") openScreen(s, Screen::Away, true, send);
    else if (v == "giftpremium") openGiftPremium(s, 2, "Alice Fluid", true, send);
    else if (v == "launchgiveaway") {
        openBoosts(s, -1001, "Telim News", true, "telimnews", true, true, send);
        s.prepaid = s.boost.prepaid.front();
        s.screen = Screen::LaunchGiveaway;
    } else if (v == "invoice") {
        InvoiceMessage m;
        m.valid = true;
        m.title = "Fluid hoodie";
        m.description = "Organic cotton hoodie with the Telim logo. Size M.";
        m.currency = "USD";
        m.totalAmount = 4900;
        m.isTest = true;
        m.needShipping = true;
        openInvoice(s, 777, 504, m, true);
    } else if (v == "receipt") {
        s.receiptChatId = 777;
        s.receiptMessageId = 505;
    } else
        return false;
    return true;
}

}  // namespace telim::premium
