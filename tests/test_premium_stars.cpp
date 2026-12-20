// Batch 13: Premium, Stars, boosts, business and paid content —
// request shapes, parsing, state transitions, Star amount formatting,
// opening hours and the browser hand-off URLs. Pure logic, no display.

#include <cstdio>
#include <string>
#include <vector>

#include "data/model.h"
#include "json.h"
#include "tdlib_client.h"
#include "ui/menu.h"
#include "ui/premium.h"
#include "ui/premium_view.h"

static int failures = 0;
static int checks = 0;
#define CHECK(cond) do { \
    checks++; \
    if (!(cond)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } \
} while (0)

namespace {

using telim::Json;
namespace pr = telim::premium;

Json parse(const std::string &s) {
    Json j;
    if (!telim::JsonParser(s).parse(j)) std::printf("bad json: %s\n", s.c_str());
    return j;
}
std::string str(const Json &j, const char *k) {
    const Json *v = j.find(k);
    return v ? v->asString() : std::string();
}
int64_t num(const Json &j, const char *k) {
    const Json *v = j.find(k);
    return v ? v->asInt() : -999;
}
bool flag(const Json &j, const char *k) {
    const Json *v = j.find(k);
    return v && v->asBool();
}
const Json &sub(const Json &j, const char *k) {
    static Json null;
    const Json *v = j.find(k);
    return v ? *v : null;
}

// Records every request; answers with increasing @extra ids.
struct Recorder {
    std::vector<Json> sent;
    int64_t next = 100;
    pr::Sender sender() {
        return [this](const Json &r) {
            sent.push_back(r);
            return ++next;
        };
    }
    const Json *last(const std::string &type) const {
        for (auto it = sent.rbegin(); it != sent.rend(); ++it)
            if (it->tdType() == type) return &*it;
        return nullptr;
    }
};

Json answer(const std::string &body, int64_t extra) {
    Json j = parse(body);
    j.set("@extra", Json::makeInt(extra));
    return j;
}

void testStarFormatting() {
    CHECK(pr::groupThousands(0) == "0");
    CHECK(pr::groupThousands(999) == "999");
    CHECK(pr::groupThousands(1000) == "1,000");
    CHECK(pr::groupThousands(1234567) == "1,234,567");
    CHECK(pr::groupThousands(-2500) == "-2,500");
    CHECK(pr::formatStars(1) == "1 Star");
    CHECK(pr::formatStars(0) == "0 Stars");
    CHECK(pr::formatStars(2500) == "2,500 Stars");
    CHECK(pr::formatStarAmount({12, 0}) == "12");
    CHECK(pr::formatStarAmount({12, 500000000}) == "12.5");
    CHECK(pr::formatStarAmount({12, 250000000}) == "12.25");
    CHECK(pr::formatStarAmount({0, 990000000}) == "0.99");
    CHECK(pr::formatStarAmount({0, 999000000}) == "1");      // rounds up
    CHECK(pr::formatStarAmount({1250, 0}, true) == "+1,250");
    CHECK(pr::formatStarAmount({-50, 0}, true) == "-50");
    CHECK(pr::formatStarAmount({0, -250000000}) == "-0.25");
    CHECK(pr::formatStarAmount({0, 0}, true) == "0");
    CHECK(pr::formatPrice(499, "USD") == "4.99 USD");
    CHECK(pr::formatPrice(123456, "EUR") == "1,234.56 EUR");
    CHECK(pr::formatPrice(500, "JPY") == "500 JPY");
    CHECK(pr::formatPrice(250, "XTR") == "250 Stars");
    CHECK(pr::isStarsCurrency("XTR") && !pr::isStarsCurrency("USD"));
    Json aj = parse(R"({"@type":"starAmount","star_count":"42","nanostar_count":100000000})");
    pr::StarAmount a = pr::parseStarAmount(&aj);
    CHECK(a.stars == 42 && a.nanostars == 100000000);
    CHECK(pr::parseStarAmount(nullptr).stars == 0);
}

void testHandOffUrls() {
    CHECK(pr::premiumPageUrl() == "https://t.me/premium");
    CHECK(pr::premiumPageUrl("settings") == "https://t.me/premium?ref=settings");
    CHECK(pr::starsPurchaseUrl().rfind("https://", 0) == 0);
    CHECK(pr::giftCodeUrl("AbC123") == "https://t.me/giftcode/AbC123");
    CHECK(pr::parseGiftCodeLink("https://t.me/giftcode/AbC123") == "AbC123");
    CHECK(pr::parseGiftCodeLink("t.me/giftcode/AbC123?x=1") == "AbC123");
    CHECK(pr::parseGiftCodeLink("https://telegram.me/giftcode/Q_w-e") == "Q_w-e");
    CHECK(pr::parseGiftCodeLink("tg://giftcode?slug=ZZ9") == "ZZ9");
    CHECK(pr::parseGiftCodeLink("https://t.me/premium").empty());
    CHECK(pr::parseGiftCodeLink("https://t.me/giftcode/bad code").empty());
    CHECK(pr::boostUrl("telimnews", -1001234) == "https://t.me/boost/telimnews");
    CHECK(pr::boostUrl("", -1001234567890LL) == "https://t.me/boost?c=1234567890");
    CHECK(pr::businessLinkSlug("https://t.me/m/AbCdEf") == "AbCdEf");
    CHECK(pr::businessLinkSlug("https://t.me/x").empty());
    CHECK(pr::isHandOffUrl("https://t.me/premium"));
    CHECK(!pr::isHandOffUrl("tg://premium_offer"));
    CHECK(!pr::isHandOffUrl("javascript:alert(1)"));
    CHECK(!pr::isHandOffUrl("https://a b"));
}

void testPremiumState() {
    Json st = parse(R"({"@type":"premiumState","state":{"@type":"formattedText","text":"Active until 1 Jan","entities":[]},
        "payment_options":[
          {"@type":"premiumStatePaymentOption","payment_option":{"@type":"premiumPaymentOption","currency":"USD","amount":3599,
            "discount_percentage":40,"month_count":12,"store_product_id":"","payment_link":{"@type":"internalLinkTypeBotStart","bot_username":"PremiumBot","start_parameter":"y","autostart":true}},
            "is_current":false,"is_upgrade":true,"last_transaction_id":""},
          {"@type":"premiumStatePaymentOption","payment_option":{"@type":"premiumPaymentOption","currency":"USD","amount":499,
            "discount_percentage":0,"month_count":1,"store_product_id":"","payment_link":null},
            "is_current":true,"is_upgrade":false,"last_transaction_id":""}],
        "animations":[],"business_animations":[]})");
    pr::PremiumStatus s = pr::parsePremiumState(st);
    CHECK(s.loaded && s.stateText == "Active until 1 Jan");
    CHECK(s.options.size() == 2);
    CHECK(s.options[0].months == 12 && s.options[0].discount == 40 && s.options[0].isUpgrade);
    CHECK(s.options[0].paymentLink.tdType() == "internalLinkTypeBotStart");
    CHECK(s.options[1].isCurrent && s.options[1].paymentLink.isNull());
    CHECK(pr::perMonthPrice(s.options[0]) == "2.99 USD/month");
    CHECK(pr::monthsLabel(1) == "1 month" && pr::monthsLabel(3) == "3 months");
    CHECK(pr::monthsLabel(12) == "1 year");
    CHECK(!pr::parsePremiumState(parse(R"({"@type":"error"})")).loaded);
    auto f = pr::parsePremiumFeatures(parse(R"({"@type":"premiumFeatures","features":[
        {"@type":"premiumFeatureVoiceRecognition"},{"@type":"premiumFeatureFutureThing"},
        {"@type":"premiumFeatureBusiness"}],"limits":[],"payment_link":null})"));
    CHECK(f.size() == 2 && f[0].title == "Voice-to-text" && f[1].title == "Telegram Business");
    CHECK(pr::defaultPremiumFeatures().size() >= 10);
    for (const auto &d : pr::defaultPremiumFeatures()) CHECK(!d.title.empty() && !d.description.empty());
}

void testGiftCodes() {
    Json info = parse(R"({"@type":"premiumGiftCodeInfo","creator_id":{"@type":"messageSenderChat","chat_id":-1001},
        "creation_date":1766200000,"is_from_giveaway":true,"giveaway_message_id":77,"month_count":3,"day_count":0,
        "user_id":0,"use_date":0})");
    pr::GiftCodeInfo g = pr::parseGiftCodeInfo(info);
    CHECK(g.valid && g.creatorId == -1001 && g.creatorIsChat && g.isFromGiveaway);
    CHECK(g.giveawayMessageId == 77 && g.monthCount == 3);
    CHECK(pr::giftCodeState(g, 5) == pr::GiftCodeState::Unused);
    CHECK(pr::giftCodeCanApply(g, 5));
    CHECK(pr::giftCodeDuration(g) == "3 months");
    g.userId = 9;
    CHECK(pr::giftCodeState(g, 5) == pr::GiftCodeState::ForSomeoneElse);
    CHECK(!pr::giftCodeCanApply(g, 5));
    g.useDate = 1766300000;
    CHECK(pr::giftCodeState(g, 9) == pr::GiftCodeState::UsedByMe);
    CHECK(pr::giftCodeState(g, 5) == pr::GiftCodeState::Used);
    pr::GiftCodeInfo d;
    d.dayCount = 7;
    CHECK(pr::giftCodeDuration(d) == "7 days");
    CHECK(!pr::parseGiftCodeInfo(parse(R"({"@type":"ok"})")).valid);

    Json c = pr::reqCheckGiftCode("AbC");
    CHECK(c.tdType() == "checkPremiumGiftCode" && str(c, "code") == "AbC");
    Json a = pr::reqApplyGiftCode("AbC");
    CHECK(a.tdType() == "applyPremiumGiftCode" && str(a, "code") == "AbC");

    // State: check -> info -> apply -> ok.
    Recorder r;
    pr::State s;
    pr::openGiftCode(s, "AbC", false, r.sender());
    CHECK(s.open && s.screen == pr::Screen::GiftCode);
    CHECK(r.sent.size() == 1 && r.sent[0].tdType() == "checkPremiumGiftCode");
    CHECK(pr::applyFrame(s, answer(info.dump(), r.next)));
    CHECK(s.code.valid && s.code.monthCount == 3);
    // An invalid code maps to a friendly error.
    pr::openGiftCode(s, "Bad", false, r.sender());
    CHECK(pr::applyFrame(s, answer(R"({"@type":"error","code":400,"message":"PREMIUM_GIFT_CODE_INVALID"})", r.next)));
    CHECK(s.codeError == "This gift code is invalid.");
    // Unknown @extra is not consumed.
    CHECK(!pr::applyFrame(s, answer(R"({"@type":"ok"})", 99999)));
}

void testGiveaways() {
    Json q = pr::reqGetGiveawayInfo(-1001, 55);
    CHECK(q.tdType() == "getGiveawayInfo" && num(q, "chat_id") == -1001 && num(q, "message_id") == 55);
    pr::GiveawayInfo on = pr::parseGiveawayInfo(parse(R"({"@type":"giveawayInfoOngoing","creation_date":10,
        "status":{"@type":"giveawayParticipantStatusDisallowedCountry","user_country_code":"XX"},"is_ended":false})"));
    CHECK(on.valid && !on.completed && on.disallowedCountry == "XX");
    CHECK(pr::giveawayStatusText(on).find("XX") != std::string::npos);
    pr::GiveawayInfo done = pr::parseGiveawayInfo(parse(R"({"@type":"giveawayInfoCompleted","creation_date":10,
        "actual_winners_selection_date":20,"was_refunded":false,"is_winner":true,"winner_count":5,"activation_count":2,
        "gift_code":"WIN1","won_star_count":0})"));
    CHECK(done.completed && done.isWinner && done.giftCode == "WIN1" && done.winnerCount == 5);
    CHECK(pr::giveawayStatusText(done) == "You won a Premium gift code.");
    done.wonStars = 500;
    CHECK(pr::giveawayStatusText(done) == "You won 500 Stars!");
    done.wasRefunded = true;
    CHECK(pr::giveawayStatusText(done).find("refunded") != std::string::npos);
    pr::GiveawayInfo part;
    part.valid = true;
    part.status = "giveawayParticipantStatusParticipating";
    CHECK(pr::giveawayStatusText(part) == "You are taking part in this giveaway.");

    pr::GiveawayParams p;
    p.boostedChatId = -1001;
    p.additionalChatIds = {-1002};
    p.selectionDate = 2000;
    p.onlyNewMembers = true;
    p.countryCodes = {"DE", "FR"};
    p.prizeDescription = "Stickers";
    CHECK(pr::validateGiveaway(p, 10, 1000).empty());
    CHECK(!pr::validateGiveaway(p, 0, 1000).empty());
    CHECK(!pr::validateGiveaway(p, 10, 3000).empty());
    pr::GiveawayParams none;
    CHECK(!pr::validateGiveaway(none, 1, 0).empty());
    Json l = pr::reqLaunchPrepaidGiveaway(9001, p, 10, 0);
    CHECK(l.tdType() == "launchPrepaidGiveaway");
    CHECK(str(l, "giveaway_id") == "9001");  // int64 as string
    CHECK(num(l, "winner_count") == 10 && num(l, "star_count") == 0);
    const Json &gp = sub(l, "parameters");
    CHECK(gp.tdType() == "giveawayParameters" && num(gp, "boosted_chat_id") == -1001);
    CHECK(flag(gp, "only_new_members") && !flag(gp, "has_public_winners"));
    CHECK(sub(gp, "country_codes").arr.size() == 2 && sub(gp, "additional_chat_ids").arr.size() == 1);
    CHECK(str(gp, "prize_description") == "Stickers");
    Json gift = pr::reqGiftPremiumWithStars(7, 1000, 3, "Enjoy");
    CHECK(gift.tdType() == "giftPremiumWithStars" && num(gift, "user_id") == 7);
    CHECK(num(gift, "star_count") == 1000 && num(gift, "month_count") == 3);
    CHECK(sub(gift, "text").tdType() == "formattedText" && str(sub(gift, "text"), "text") == "Enjoy");
}

void testStarsHistory() {
    Json tx = pr::reqGetStarTransactions(42, pr::TxFilter::Incoming, "off", 20);
    CHECK(tx.tdType() == "getStarTransactions");
    CHECK(sub(tx, "owner_id").tdType() == "messageSenderUser" && num(sub(tx, "owner_id"), "user_id") == 42);
    CHECK(sub(tx, "direction").tdType() == "transactionDirectionIncoming");
    CHECK(str(tx, "subscription_id") == "" && str(tx, "offset") == "off" && num(tx, "limit") == 20);
    CHECK(sub(pr::reqGetStarTransactions(1, pr::TxFilter::Outgoing, "", 5), "direction").tdType() ==
          "transactionDirectionOutgoing");
    CHECK(sub(pr::reqGetStarTransactions(1, pr::TxFilter::All, "", 5), "direction").isNull());

    Json page = parse(R"({"@type":"starTransactions","star_amount":{"@type":"starAmount","star_count":900,"nanostar_count":0},
      "transactions":[
       {"@type":"starTransaction","id":"a","star_amount":{"star_count":-50,"nanostar_count":0},"is_refund":false,"date":100,
        "type":{"@type":"starTransactionTypeChannelPaidReactionSend","chat_id":-1001,"message_id":5}},
       {"@type":"starTransaction","id":"b","star_amount":{"star_count":120,"nanostar_count":0},"is_refund":true,"date":300,
        "type":{"@type":"starTransactionTypeBotInvoicePurchase","user_id":777,"product_info":{"title":"Pack"}}},
       {"@type":"starTransaction","id":"c","star_amount":{"star_count":1000,"nanostar_count":0},"is_refund":false,"date":200,
        "type":{"@type":"starTransactionTypeFragmentDeposit"}},
       {"@type":"starTransaction","id":"d","star_amount":{"star_count":-5,"nanostar_count":0},"is_refund":false,"date":50,
        "type":{"@type":"starTransactionTypeGiftPurchase","owner_id":{"@type":"messageSenderUser","user_id":3},"gift":{}}}],
      "next_offset":"n2"})");
    pr::StarTransactionPage p = pr::parseStarTransactions(page);
    CHECK(p.balance.stars == 900 && p.nextOffset == "n2" && p.items.size() == 4);
    CHECK(p.items[0].peerId == -1001 && !p.items[0].incoming());
    CHECK(p.items[1].isRefund && p.items[1].peerId == 777 && p.items[1].productTitle == "Pack");
    CHECK(p.items[3].peerId == 3);
    CHECK(pr::starTransactionTitle(p.items[0]) == "Paid reaction");
    CHECK(pr::starTransactionTitle(p.items[1]) == "Refund: Pack");
    CHECK(pr::starTransactionTitle(p.items[2]) == "Stars top-up (Fragment)");
    pr::StarTransaction unk;
    unk.type = "starTransactionTypeSomethingNew";
    unk.amount = {-3, 0};
    CHECK(pr::starTransactionTitle(unk) == "Stars spent");
    auto all = pr::filterTransactions(p.items, pr::TxFilter::All);
    CHECK(all.size() == 4 && all[0].id == "b" && all[1].id == "c" && all[3].id == "d");  // newest first
    auto in = pr::filterTransactions(p.items, pr::TxFilter::Incoming);
    CHECK(in.size() == 2 && in[0].id == "b");
    auto out = pr::filterTransactions(p.items, pr::TxFilter::Outgoing);
    CHECK(out.size() == 2 && out[0].id == "a");

    // State: opening Stars requests history once; the answer fills it;
    // updateOwnedStarCount is observed, not consumed.
    Recorder r;
    pr::State s;
    s.myUserId = 42;
    pr::openScreen(s, pr::Screen::Stars, false, r.sender());
    pr::openScreen(s, pr::Screen::Stars, false, r.sender());
    CHECK(r.sent.size() == 1 && r.sent[0].tdType() == "getStarTransactions");
    CHECK(pr::applyFrame(s, answer(page.dump(), r.next)));
    CHECK(s.tx.size() == 4 && s.balance.stars == 900 && s.txOffset == "n2");
    CHECK(!pr::applyFrame(s, parse(R"({"@type":"updateOwnedStarCount","star_amount":{"star_count":77,"nanostar_count":0}})")));
    CHECK(s.balance.stars == 77);
}

void testSubscriptions() {
    Json q = pr::reqGetStarSubscriptions(true, "x");
    CHECK(q.tdType() == "getStarSubscriptions" && flag(q, "only_expiring") && str(q, "offset") == "x");
    Json e = pr::reqEditStarSubscription("s1", true);
    CHECK(e.tdType() == "editStarSubscription" && str(e, "subscription_id") == "s1" && flag(e, "is_canceled"));
    CHECK(!flag(pr::reqEditStarSubscription("s1", false), "is_canceled"));
    Json reuse = pr::reqReuseStarSubscription("s1");
    CHECK(reuse.tdType() == "reuseStarSubscription" && str(reuse, "subscription_id") == "s1");
    Json page = parse(R"({"@type":"starSubscriptions","star_amount":{"star_count":10,"nanostar_count":0},
      "subscriptions":[
        {"@type":"starSubscription","id":"c1","chat_id":-1002,"expiration_date":5000,"is_canceled":false,"is_expiring":false,
         "pricing":{"@type":"starSubscriptionPricing","period":2592000,"star_count":250},
         "type":{"@type":"starSubscriptionTypeChannel","can_reuse":true,"invite_link":"https://t.me/+abc"}},
        {"@type":"starSubscription","id":"b1","chat_id":778,"expiration_date":5000,"is_canceled":true,"is_expiring":true,
         "pricing":{"period":604800,"star_count":99},
         "type":{"@type":"starSubscriptionTypeBot","is_canceled_by_bot":false,"title":"Pro","invoice_link":"https://t.me/$x"}}],
      "required_star_count":40,"next_offset":""})");
    pr::StarSubscriptionPage p = pr::parseStarSubscriptions(page);
    CHECK(p.items.size() == 2 && p.requiredStars == 40 && p.balance.stars == 10);
    CHECK(p.items[0].canReuse && p.items[0].stars == 250 && p.items[0].link == "https://t.me/+abc");
    CHECK(p.items[1].isBot && p.items[1].title == "Pro" && p.items[1].isCanceled);
    CHECK(pr::subscriptionPriceText(p.items[0]) == "250 Stars / month");
    CHECK(pr::subscriptionPriceText(p.items[1]) == "99 Stars / week");
    CHECK(pr::subscriptionAction(p.items[0], 1000) == pr::SubAction::Cancel);
    CHECK(pr::subscriptionAction(p.items[1], 1000) == pr::SubAction::Renew);
    CHECK(pr::subscriptionAction(p.items[0], 6000) == pr::SubAction::Rejoin);
    CHECK(pr::subscriptionAction(p.items[1], 6000) == pr::SubAction::None);
    CHECK(pr::subscriptionStatusText(p.items[0], 6000) == "Expired");
    CHECK(pr::subscriptionStatusText(p.items[0], 1000).rfind("Renews on", 0) == 0);
    CHECK(pr::subscriptionStatusText(p.items[1], 1000).rfind("Cancelled", 0) == 0);
    p.items[1].canceledByBot = true;
    CHECK(pr::subscriptionAction(p.items[1], 1000) == pr::SubAction::None);

    auto opts = pr::parseStarPaymentOptions(parse(R"({"@type":"starPaymentOptions","options":[
        {"currency":"USD","amount":199,"star_count":100,"store_product_id":"","is_additional":false},
        {"currency":"USD","amount":19999,"star_count":10000,"store_product_id":"","is_additional":true}]})"));
    CHECK(opts.size() == 2 && opts[1].isAdditional && opts[0].stars == 100 && opts[0].amount == 199);

    // Mock cancel / renew run locally and send nothing.
    Recorder r;
    pr::State s;
    pr::seedMock(s);
    pr::openScreen(s, pr::Screen::Subscriptions, true, r.sender());
    CHECK(r.sent.empty() && s.subs.size() == 3);
}

void testPaidReactions() {
    Json add = pr::reqAddPaidReaction(-1001, 9, 50, true);
    CHECK(add.tdType() == "addPendingPaidMessageReaction" && num(add, "chat_id") == -1001);
    CHECK(num(add, "message_id") == 9 && num(add, "star_count") == 50);
    CHECK(sub(add, "type").tdType() == "paidReactionTypeAnonymous");
    CHECK(sub(pr::reqAddPaidReaction(1, 2, 3, false), "type").tdType() == "paidReactionTypeRegular");
    Json commit = pr::reqCommitPaidReaction(-1001, 9);
    CHECK(commit.tdType() == "commitPendingPaidMessageReactions" && num(commit, "message_id") == 9);
    Json reactions = parse(R"({"@type":"messageReactions","reactions":[],"are_tags":false,"can_get_added_reactions":true,
      "paid_reactors":[
        {"sender_id":{"@type":"messageSenderUser","user_id":3},"star_count":10,"is_top":true,"is_me":false,"is_anonymous":false},
        {"sender_id":{"@type":"messageSenderUser","user_id":2},"star_count":500,"is_top":true,"is_me":false,"is_anonymous":false},
        {"star_count":100,"is_top":true,"is_me":true,"is_anonymous":true}]})");
    auto rs = pr::parsePaidReactors(&reactions);
    CHECK(rs.size() == 3 && rs[0].senderId == 2 && rs[0].stars == 500);  // sorted
    CHECK(rs[1].isAnonymous && rs[1].isMe && rs[1].senderId == 0);
    CHECK(pr::paidReactionTotal(rs) == 610);
    CHECK(pr::parsePaidReactors(nullptr).empty());
    CHECK(pr::paidReactionPresets().front() == 1 && pr::paidReactionPresets().size() >= 5);
    CHECK(pr::clampPaidReaction(0) == 1 && pr::clampPaidReaction(99999) == pr::kPaidReactionMax);
    CHECK(pr::paidReactionError(50, 100).empty());
    CHECK(pr::paidReactionError(150, 100).find("Not enough") != std::string::npos);
    CHECK(!pr::paidReactionError(0, 100).empty());

    // Model: paid reactors land on the message, raw kept for the dialog.
    telim::data::Session session;
    Json msg = parse(R"({"@type":"message","id":9,"chat_id":-1001,"is_channel_post":true,
      "sender_id":{"@type":"messageSenderChat","chat_id":-1001},"date":1,
      "content":{"@type":"messageText","text":{"@type":"formattedText","text":"post","entities":[]}},
      "interaction_info":{"@type":"messageInteractionInfo","view_count":1,"forward_count":0,"reactions":)" +
                     reactions.dump() + "}}");
    telim::data::Message m = session.parseMessage(msg);
    CHECK(m.paidReactionStars == 610 && !m.reactionsJson.empty());
    // Menu: channel posts from others offer "Send Stars".
    auto menu = telim::menu::messageContextMenu(m, false, true);
    bool hasStars = false;
    for (const auto &it : menu.items)
        hasStars = hasStars || it.action == (int)telim::menu::MenuAction::kSendStars;
    CHECK(hasStars);
    auto mineMenu = telim::menu::messageContextMenu(m, true, true);
    bool mineStars = false;
    for (const auto &it : mineMenu.items)
        mineStars = mineStars || it.action == (int)telim::menu::MenuAction::kSendStars;
    CHECK(!mineStars);

    // State: live send = add pending + commit; BALANCE_TOO_LOW -> Buy Stars.
    Recorder r;
    pr::State s;
    pr::openPaidReaction(s, -1001, 9, "News", rs, false, r.sender());
    CHECK(s.screen == pr::Screen::PaidReaction && s.reactors.size() == 3);
    s.pending[500] = pr::Req::AddPaid;
    CHECK(pr::applyFrame(s, answer(R"({"@type":"error","code":400,"message":"BALANCE_TOO_LOW"})", 500)));
    CHECK(s.screen == pr::Screen::BuyStars);
    s.pending[501] = pr::Req::CommitPaid;
    CHECK(pr::applyFrame(s, answer(R"({"@type":"ok"})", 501)));
    CHECK(s.prSent);
}

void testPaidMediaAndInvoices() {
    Json pm = parse(R"({"@type":"messagePaidMedia","star_count":25,"media":[
        {"@type":"paidMediaPreview","width":1,"height":1,"duration":0},{"@type":"paidMediaPreview"}],
        "caption":{"@type":"formattedText","text":"BTS","entities":[]},"show_caption_above_media":false})");
    pr::PaidMediaMessage p = pr::parsePaidMedia(pm);
    CHECK(p.valid && p.stars == 25 && p.count == 2 && p.locked && p.caption == "BTS");
    Json unlocked = parse(R"({"@type":"messagePaidMedia","star_count":25,"media":[{"@type":"paidMediaPhoto","photo":{}}],
        "caption":{"text":""}})");
    CHECK(!pr::parsePaidMedia(unlocked).locked);
    CHECK(!pr::parsePaidMedia(parse(R"({"@type":"messageText"})")).valid);
    CHECK(telim::messageContentText(pm) == "[Paid media \xE2\xAD\x90" "25] BTS");

    Json inv = parse(R"({"@type":"messageInvoice","product_info":{"@type":"productInfo","title":"Hoodie",
        "description":{"@type":"formattedText","text":"Size M","entities":[]},"photo":null},
        "currency":"USD","total_amount":4900,"start_parameter":"s","is_test":true,"need_shipping_address":true,
        "receipt_message_id":0,"paid_media":null,"paid_media_caption":null})");
    pr::InvoiceMessage i = pr::parseInvoiceMessage(inv);
    CHECK(i.valid && i.title == "Hoodie" && i.description == "Size M" && i.totalAmount == 4900);
    CHECK(i.isTest && i.needShipping && i.receiptMessageId == 0 && !i.hasPaidMedia);
    CHECK(telim::messageContentText(inv) == "[Invoice] Hoodie");
    Json rec = pr::reqGetPaymentReceipt(777, 88);
    CHECK(rec.tdType() == "getPaymentReceipt" && num(rec, "chat_id") == 777 && num(rec, "message_id") == 88);

    // Model + menu: unpaid invoices offer Pay, paid ones View receipt.
    telim::data::Session session;
    auto build = [&](const std::string &content) {
        return session.parseMessage(parse(R"({"@type":"message","id":4,"chat_id":777,"date":1,
            "sender_id":{"@type":"messageSenderUser","user_id":777},"content":)" + content + "}"));
    };
    telim::data::Message m = build(inv.dump());
    CHECK(m.commerceKind == "invoice" && !m.commerceJson.empty());
    auto has = [](const telim::menu::Menu &menu, telim::menu::MenuAction a) {
        for (const auto &it : menu.items)
            if (it.action == (int)a) return true;
        return false;
    };
    using MA = telim::menu::MenuAction;
    CHECK(has(telim::menu::messageContextMenu(m, false, false), MA::kPayInvoice));
    Json paid = inv;
    paid.set("receipt_message_id", Json::makeInt(99));
    telim::data::Message mp = build(paid.dump());
    CHECK(has(telim::menu::messageContextMenu(mp, false, false), MA::kViewReceipt));
    CHECK(!has(telim::menu::messageContextMenu(mp, false, false), MA::kPayInvoice));
    CHECK(build(pm.dump()).commerceKind == "paidMedia");
    CHECK(has(telim::menu::messageContextMenu(build(pm.dump()), false, false), MA::kUnlockPaidMedia));
    Json gw = parse(R"({"@type":"messageGiveaway","parameters":{"@type":"giveawayParameters","boosted_chat_id":-1001},
        "winner_count":10,"prize":{"@type":"giveawayPrizePremium","month_count":3},"sticker":null})");
    CHECK(build(gw.dump()).commerceKind == "giveaway");
    CHECK(has(telim::menu::messageContextMenu(build(gw.dump()), false, false), MA::kGiveawayInfo));
    CHECK(telim::messageContentText(gw).find("3 months of Premium for 10 winners") != std::string::npos);
    Json gws = parse(R"({"@type":"messageGiveaway","winner_count":2,"prize":{"@type":"giveawayPrizeStars","star_count":5000}})");
    CHECK(telim::messageContentText(gws).find("5000 Stars") != std::string::npos);
    Json code = parse(R"({"@type":"messagePremiumGiftCode","is_from_giveaway":false,"is_unclaimed":false,
        "month_count":6,"day_count":0,"code":"ABC"})");
    CHECK(build(code.dump()).commerceKind == "giftCode");
    CHECK(has(telim::menu::messageContextMenu(build(code.dump()), false, false), MA::kUseGiftCode));
    CHECK(telim::messageContentText(code).find("6 months") != std::string::npos);
    CHECK(telim::messageContentText(parse(R"({"@type":"messageGiftedStars","star_count":1})")).find("1 Star") != std::string::npos);
    CHECK(telim::messageContentText(parse(R"({"@type":"messagePaymentSuccessful"})")) == "Payment completed");
    CHECK(build(R"({"@type":"messageText","text":{"text":"hi"}})").commerceKind.empty());

    // State: Pay hands the message to the checkout host.
    pr::State s;
    pr::openInvoice(s, 777, 4, i, true);
    CHECK(s.screen == pr::Screen::Invoice && s.invoice.title == "Hoodie");
    pr::openPaidMedia(s, -1001, 5, p, true);
    CHECK(s.screen == pr::Screen::PaidMedia && s.paidMedia.stars == 25);
}

void testBoosts() {
    CHECK(pr::reqGetChatBoostStatus(-1001).tdType() == "getChatBoostStatus");
    Json b = pr::reqGetChatBoosts(-1001, true, "o", 25);
    CHECK(b.tdType() == "getChatBoosts" && flag(b, "only_gift_codes") && num(b, "limit") == 25);
    CHECK(num(pr::reqGetChatBoostLink(-1001), "chat_id") == -1001);
    CHECK(pr::reqGetAvailableBoostSlots().tdType() == "getAvailableChatBoostSlots");
    Json bc = pr::reqBoostChat(-1001, {2});
    CHECK(bc.tdType() == "boostChat" && sub(bc, "slot_ids").arr.size() == 1 && sub(bc, "slot_ids").arr[0].asInt() == 2);
    Json lf = pr::reqGetBoostLevelFeatures(true, 4);
    CHECK(lf.tdType() == "getChatBoostLevelFeatures" && flag(lf, "is_channel") && num(lf, "level") == 4);

    Json st = parse(R"({"@type":"chatBoostStatus","boost_url":"https://t.me/boost/x","applied_slot_ids":[],"level":3,
      "gift_code_boost_count":6,"boost_count":42,"current_level_boost_count":35,"next_level_boost_count":55,
      "premium_member_count":318,"premium_member_percentage":4.7,
      "prepaid_giveaways":[{"@type":"prepaidGiveaway","id":"9001","winner_count":10,
        "prize":{"@type":"giveawayPrizePremium","month_count":3},"boost_count":40,"payment_date":5}]})");
    pr::BoostStatus s = pr::parseBoostStatus(st);
    CHECK(s.loaded && s.level == 3 && s.boostCount == 42 && s.premiumMembers == 318);
    CHECK(s.prepaid.size() == 1 && s.prepaid[0].id == 9001 && s.prepaid[0].months == 3);
    CHECK(s.premiumPercent > 4.6 && s.premiumPercent < 4.8);
    CHECK(pr::boostsToNextLevel(s) == 13);
    float pg = pr::boostProgress(s);
    CHECK(pg > 0.34f && pg < 0.36f);
    s.nextLevelBoosts = 0;
    CHECK(pr::boostProgress(s) == 1.0f && pr::boostsToNextLevel(s) == 0);

    pr::BoostList l = pr::parseChatBoosts(parse(R"({"@type":"foundChatBoosts","total_count":3,"next_offset":"",
      "boosts":[{"id":"1","count":4,"source":{"@type":"chatBoostSourcePremium","user_id":2},"start_date":1,"expiration_date":9},
                {"id":"2","count":1,"source":{"@type":"chatBoostSourceGiftCode","user_id":6,"gift_code":"G"},"start_date":1,"expiration_date":9},
                {"id":"3","count":1,"source":{"@type":"chatBoostSourceGiveaway","user_id":0,"gift_code":"","star_count":0,
                 "giveaway_message_id":3,"is_unclaimed":true},"start_date":1,"expiration_date":9}]})"));
    CHECK(l.total == 3 && l.items.size() == 3);
    CHECK(l.items[0].source == "premium" && l.items[0].count == 4);
    CHECK(l.items[1].source == "giftCode" && l.items[1].giftCode == "G");
    CHECK(l.items[2].source == "giveaway" && l.items[2].isUnclaimed);

    auto slots = pr::parseBoostSlots(parse(R"({"@type":"chatBoostSlots","slots":[
        {"slot_id":1,"currently_boosted_chat_id":-1002,"start_date":0,"expiration_date":500,"cooldown_until_date":0},
        {"slot_id":2,"currently_boosted_chat_id":-1003,"start_date":0,"expiration_date":300,"cooldown_until_date":900},
        {"slot_id":3,"currently_boosted_chat_id":-1001,"start_date":0,"expiration_date":100,"cooldown_until_date":0}]})"));
    CHECK(slots.size() == 3);
    // No free slot: earliest expiring, not on cooldown, not this chat.
    CHECK(pr::pickBoostSlots(slots, -1001, 100) == std::vector<int32_t>{1});
    slots.push_back({4, 0, 0, 0});
    CHECK(pr::pickBoostSlots(slots, -1001, 100) == std::vector<int32_t>{4});
    CHECK(pr::pickBoostSlots({{5, -1001, 10, 0}}, -1001, 0).empty());

    auto feats = pr::parseLevelFeatures(parse(R"({"@type":"chatBoostLevelFeatures","level":4,"story_per_day_count":4,
        "custom_emoji_reaction_count":0,"can_set_emoji_status":true,"can_recognize_speech":false})"));
    CHECK(feats.size() == 2 && feats[0] == "4 stories per day" && feats[1] == "Emoji status");

    // State: opening as admin requests status, slots and the list.
    Recorder r;
    pr::State ps;
    pr::openBoosts(ps, -1001, "News", true, "news", true, false, r.sender());
    CHECK(r.sent.size() == 3 && r.last("getChatBoosts") && r.last("getAvailableChatBoostSlots"));
    CHECK(pr::applyFrame(ps, answer(st.dump(), 101)));
    CHECK(ps.boost.loaded && ps.boost.level == 3);
    Recorder r2;
    pr::openBoosts(ps, -1001, "News", true, "news", false, false, r2.sender());
    CHECK(r2.sent.size() == 2 && !r2.last("getChatBoosts"));
    ps.pending[700] = pr::Req::BoostChat;
    int before = ps.boost.boostCount;
    CHECK(pr::applyFrame(ps, answer(R"({"@type":"chatBoostSlots","slots":[]})", 700)));
    CHECK(ps.boosted && ps.boost.boostCount == before + 1);
}

void testBusiness() {
    Json c = pr::reqCreateBusinessChatLink("Pricing", "Hi!");
    CHECK(c.tdType() == "createBusinessChatLink");
    const Json &li = sub(c, "link_info");
    CHECK(li.tdType() == "inputBusinessChatLink" && str(li, "title") == "Pricing" && str(sub(li, "text"), "text") == "Hi!");
    Json e = pr::reqEditBusinessChatLink("https://t.me/m/x", "T", "B");
    CHECK(e.tdType() == "editBusinessChatLink" && str(e, "link") == "https://t.me/m/x");
    CHECK(pr::reqDeleteBusinessChatLink("L").tdType() == "deleteBusinessChatLink");
    CHECK(pr::reqGetBusinessChatLinks().tdType() == "getBusinessChatLinks");
    auto links = pr::parseBusinessChatLinks(parse(R"({"@type":"businessChatLinks","links":[
        {"@type":"businessChatLink","link":"https://t.me/m/a","text":{"text":"Hello"},"title":"A","view_count":3}]})"));
    CHECK(links.size() == 1 && links[0].text == "Hello" && links[0].views == 3);

    Json sb = pr::reqSetConnectedBot(55, true);
    CHECK(sb.tdType() == "setBusinessConnectedBot");
    const Json &bot = sub(sb, "bot");
    CHECK(bot.tdType() == "businessConnectedBot" && num(bot, "bot_user_id") == 55);
    CHECK(sub(bot, "recipients").tdType() == "businessRecipients" && flag(sub(bot, "recipients"), "select_new_chats"));
    CHECK(sub(bot, "rights").tdType() == "businessBotRights" && flag(sub(bot, "rights"), "can_reply"));
    CHECK(!flag(sub(bot, "rights"), "can_transfer_stars"));
    CHECK(num(pr::reqDeleteConnectedBot(55), "bot_user_id") == 55);
    pr::ConnectedBot cb = pr::parseConnectedBot(bot);
    CHECK(cb.present && cb.botUserId == 55 && cb.canReply && cb.allChats);
    CHECK(!pr::parseConnectedBot(parse(R"({"@type":"error"})")).present);

    // Quick replies.
    CHECK(pr::validateShortcutName("hello_1").empty());
    CHECK(!pr::validateShortcutName("").empty());
    CHECK(!pr::validateShortcutName("has space").empty());
    CHECK(!pr::validateShortcutName(std::string(33, 'a')).empty());
    Json add = pr::reqAddQuickReplyMessage("hello", "Hi there");
    CHECK(add.tdType() == "addQuickReplyShortcutMessage" && str(add, "shortcut_name") == "hello");
    CHECK(sub(add, "input_message_content").tdType() == "inputMessageText");
    CHECK(str(sub(sub(add, "input_message_content"), "text"), "text") == "Hi there");
    CHECK(pr::reqRenameQuickReply(3, "x").tdType() == "setQuickReplyShortcutName");
    CHECK(num(pr::reqDeleteQuickReply(3), "shortcut_id") == 3);
    CHECK(pr::reqLoadQuickReplies().tdType() == "loadQuickReplyShortcuts");
    CHECK(num(pr::reqLoadQuickReplyMessages(3), "shortcut_id") == 3);
    Json sq = pr::reqSendQuickReply(10, 3, 77);
    CHECK(sq.tdType() == "sendQuickReplyShortcutMessages" && num(sq, "sending_id") == 77);
    Json sc = parse(R"({"@type":"quickReplyShortcut","id":11,"name":"hello","message_count":2,
        "first_message":{"@type":"quickReplyMessage","id":1,"content":{"@type":"messageText","text":{"text":"Hi!"}}}})");
    pr::QuickReply q = pr::parseQuickReply(sc);
    CHECK(q.id == 11 && q.name == "hello" && q.firstText == "Hi!" && q.messageCount == 2);
    std::vector<pr::QuickReply> all = {q, {12, "hours", "x", 1}, {13, "Help", "y", 1}};
    CHECK(pr::matchQuickReplies(all, "/h").size() == 3);
    CHECK(pr::matchQuickReplies(all, "/HE").size() == 2);
    CHECK(pr::matchQuickReplies(all, "/hours").size() == 1);
    CHECK(pr::matchQuickReplies(all, "hello").empty());
    CHECK(pr::matchQuickReplies(all, "/hello there").empty());

    pr::State s;
    CHECK(!pr::applyFrame(s, parse(R"({"@type":"updateQuickReplyShortcut","shortcut":)" + sc.dump() + "}")));
    CHECK(s.quickReplies.size() == 1);
    Json renamed = sc;
    renamed.set("name", Json::makeStr("hi"));
    pr::applyFrame(s, parse(R"({"@type":"updateQuickReplyShortcut","shortcut":)" + renamed.dump() + "}"));
    CHECK(s.quickReplies.size() == 1 && s.quickReplies[0].name == "hi");
    pr::applyFrame(s, parse(R"({"@type":"updateQuickReplyShortcutDeleted","shortcut_id":11})"));
    CHECK(s.quickReplies.empty());

    // Greeting / away.
    Json g = pr::reqSetGreeting(11, 3);
    CHECK(g.tdType() == "setBusinessGreetingMessageSettings");
    const Json &gs = sub(g, "greeting_message_settings");
    CHECK(gs.tdType() == "businessGreetingMessageSettings" && num(gs, "shortcut_id") == 11);
    CHECK(num(gs, "inactivity_days") == 7);  // clamped to 7..365
    CHECK(num(sub(pr::reqSetGreeting(1, 999), "greeting_message_settings"), "inactivity_days") == 365);
    CHECK(sub(pr::reqClearGreeting(), "greeting_message_settings").isNull());
    Json a = pr::reqSetAway(12, true, false);
    const Json &as = sub(a, "away_message_settings");
    CHECK(a.tdType() == "setBusinessAwayMessageSettings" && num(as, "shortcut_id") == 12);
    CHECK(sub(as, "schedule").tdType() == "businessAwayMessageScheduleOutsideOfOpeningHours");
    CHECK(!flag(as, "offline_only"));
    CHECK(sub(sub(pr::reqSetAway(1, false, true), "away_message_settings"), "schedule").tdType() ==
          "businessAwayMessageScheduleAlways");
    CHECK(sub(pr::reqClearAway(), "away_message_settings").isNull());
}

void testOpeningHours() {
    // Mon-Fri 09:00-18:00, Sat 10:00-14:00, Sun closed; a Fri late
    // interval crossing midnight into Saturday.
    Json j = parse(R"({"@type":"businessOpeningHours","time_zone_id":"Europe/Berlin","opening_hours":[
        {"start_minute":540,"end_minute":1080},{"start_minute":1980,"end_minute":2520},
        {"start_minute":3420,"end_minute":3960},{"start_minute":4860,"end_minute":5400},
        {"start_minute":6300,"end_minute":6840},{"start_minute":7800,"end_minute":8040}]})");
    pr::OpeningHours h = pr::parseOpeningHours(&j);
    CHECK(h.timeZone == "Europe/Berlin" && h.intervals.size() == 6);
    auto lines = pr::formatOpeningHours(h);
    CHECK(lines.size() == 7);
    CHECK(lines[0] == "Mon 09:00\xE2\x80\x93" "18:00");
    CHECK(lines[5] == "Sat 10:00\xE2\x80\x93" "14:00");
    CHECK(lines[6] == "Sun Closed");
    CHECK(pr::isOpenAt(h, 600) && !pr::isOpenAt(h, 1100) && !pr::isOpenAt(h, 9000));
    pr::OpeningHours allDay;
    allDay.intervals = {{0, 1440}};
    CHECK(pr::formatOpeningHours(allDay)[0] == "Mon Open 24 hours");
    pr::OpeningHours cross;  // Fri 22:00 - Sat 02:00
    cross.intervals = {{4 * 1440 + 1320, 5 * 1440 + 120}};
    auto cl = pr::formatOpeningHours(cross);
    CHECK(cl[4] == "Fri 22:00\xE2\x80\x93" "24:00" && cl[5] == "Sat 00:00\xE2\x80\x93" "02:00");
    pr::OpeningHours wrap;  // Sun 22:00 - Mon 02:00 (wraps the week)
    wrap.intervals = {{6 * 1440 + 1320, 7 * 1440 + 120}};
    CHECK(pr::isOpenAt(wrap, 60) && pr::isOpenAt(wrap, 6 * 1440 + 1400));
    CHECK(pr::formatOpeningHours(wrap)[0] == "Mon 00:00\xE2\x80\x93" "02:00");
    // 1970-01-05 00:00 UTC was a Monday.
    CHECK(pr::minuteOfWeek(4 * 86400, 0) == 0);
    CHECK(pr::minuteOfWeek(4 * 86400 + 9 * 3600, 0) == 540);
    CHECK(pr::minuteOfWeek(4 * 86400, 3600) == 60);
    CHECK(pr::minuteOfWeek(0, 0) == 3 * 1440);  // Thursday
    CHECK(pr::parseOpeningHours(nullptr).intervals.empty());
}

void testStateAndDebug() {
    Recorder r;
    pr::State s;
    pr::openScreen(s, pr::Screen::Premium, false, r.sender());
    CHECK(r.last("getPremiumState") && r.last("getPremiumFeatures"));
    CHECK(sub(*r.last("getPremiumFeatures"), "source").tdType() == "premiumSourceSettings");
    // A payment link answer becomes the browser hand-off; non-http is refused.
    s.pending[900] = pr::Req::InternalLink;
    CHECK(pr::applyFrame(s, answer(R"({"@type":"httpUrl","url":"https://t.me/PremiumBot?start=y"})", 900)));
    CHECK(s.handOffUrl == "https://t.me/PremiumBot?start=y");
    s.handOffUrl.clear();
    s.pending[901] = pr::Req::InternalLink;
    pr::applyFrame(s, answer(R"({"@type":"httpUrl","url":"tg://resolve?domain=x"})", 901));
    CHECK(s.handOffUrl.empty() && !s.toast.empty());
    Json il = pr::reqGetInternalLink(parse(R"({"@type":"internalLinkTypePremiumFeaturesPage","referrer":""})"));
    CHECK(il.tdType() == "getInternalLink" && flag(il, "is_http"));
    // Mock mode never sends.
    Recorder m;
    pr::State ms;
    pr::seedMock(ms);
    for (pr::Screen sc : {pr::Screen::Premium, pr::Screen::Stars, pr::Screen::Subscriptions,
                          pr::Screen::BusinessLinks, pr::Screen::BusinessBot, pr::Screen::QuickReplies})
        pr::openScreen(ms, sc, true, m.sender());
    CHECK(m.sent.empty());
    // Debug hook values.
    for (const char *v : {"premium", "giftcode", "giveaway", "stars", "subscriptions", "paidreaction",
                          "paidmedia", "boosts", "business", "quickreplies", "invoice", "receipt"}) {
        pr::State d;
        CHECK(pr::openDebug(d, v, m.sender()));
    }
    pr::State d;
    CHECK(!pr::openDebug(d, "nope", m.sender()));
    pr::openDebug(d, "receipt", m.sender());
    CHECK(d.receiptMessageId != 0);
    pr::openDebug(d, "boosts", m.sender());
    CHECK(d.screen == pr::Screen::Boosts && d.boost.loaded);
    CHECK(m.sent.empty());
    // Settings requests are taken once.
    pr::requestScreen(pr::Screen::Stars);
    CHECK(pr::takeRequestedScreen() == pr::Screen::Stars);
    CHECK(pr::takeRequestedScreen() == pr::Screen::None);
    // Chat menu: channels and groups get Boosts.
    telim::data::Chat ch;
    ch.id = -1001;
    ch.kind = "Channel";
    bool boosts = false;
    for (const auto &it : telim::menu::chatContextMenu(ch).items)
        boosts = boosts || it.action == (int)telim::menu::MenuAction::kBoosts;
    CHECK(boosts);
    ch.kind = "Chat";
    boosts = false;
    for (const auto &it : telim::menu::chatContextMenu(ch).items)
        boosts = boosts || it.action == (int)telim::menu::MenuAction::kBoosts;
    CHECK(!boosts);
}

}  // namespace

int main() {
    testStarFormatting();
    testHandOffUrls();
    testPremiumState();
    testGiftCodes();
    testGiveaways();
    testStarsHistory();
    testSubscriptions();
    testPaidReactions();
    testPaidMediaAndInvoices();
    testBoosts();
    testBusiness();
    testOpeningHours();
    testStateAndDebug();
    std::printf("premium_stars: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
