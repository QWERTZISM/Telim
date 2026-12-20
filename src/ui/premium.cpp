// Telim — batch 13 pure logic: Premium, Stars, boosts, business, paid
// content. See premium.h for the TDLib references.

#include "ui/premium.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <ctime>

namespace telim::premium {

namespace {

Json obj(const char *type) {
    Json j = Json::makeObj();
    j.set("@type", Json::makeStr(type));
    return j;
}

int64_t fInt(const Json &j, const char *k) {
    const Json *v = j.find(k);
    return v ? v->asInt() : 0;
}
bool fBool(const Json &j, const char *k) {
    const Json *v = j.find(k);
    return v && v->asBool();
}
std::string fStr(const Json &j, const char *k) {
    const Json *v = j.find(k);
    return v ? v->asString() : std::string();
}
std::string fText(const Json &j, const char *k) {
    const Json *v = j.find(k);
    if (!v) return "";
    if (v->isObject()) return fStr(*v, "text");
    return v->asString();
}
const Json *fArr(const Json &j, const char *k) {
    const Json *v = j.find(k);
    return v && v->isArray() ? v : nullptr;
}

Json formatted(const std::string &text) {
    Json f = obj("formattedText");
    f.set("text", Json::makeStr(text));
    f.set("entities", Json::makeArr());
    return f;
}

Json allPrivateChats() {
    Json r = obj("businessRecipients");
    r.set("chat_ids", Json::makeArr());
    r.set("excluded_chat_ids", Json::makeArr());
    r.set("select_existing_chats", Json::makeBool(true));
    r.set("select_new_chats", Json::makeBool(true));
    r.set("select_contacts", Json::makeBool(true));
    r.set("select_non_contacts", Json::makeBool(true));
    r.set("exclude_selected", Json::makeBool(false));
    return r;
}

bool startsWith(const std::string &s, const std::string &p) {
    return s.size() >= p.size() && s.compare(0, p.size(), p) == 0;
}

std::string lower(std::string s) {
    for (char &c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

const char *kDayNames[7] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};

std::string hhmm(int32_t minuteOfDay) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "%02d:%02d", (minuteOfDay / 60) % 25,
                  minuteOfDay % 60);
    return buf;
}

}  // namespace

// ---------------------------------------------------------------- shared
std::string formatDate(int64_t unixTime) {
    if (unixTime <= 0) return "";
    std::time_t t = (std::time_t)unixTime;
    std::tm tm{};
    gmtime_r(&t, &tm);
    static const char *mon[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                  "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    char buf[32];
    std::snprintf(buf, sizeof buf, "%d %s %d", tm.tm_mday, mon[tm.tm_mon],
                  tm.tm_year + 1900);
    return buf;
}

std::string senderIdOf(const Json *sender, int64_t &id) {
    id = 0;
    if (!sender || !sender->isObject()) return "";
    if (sender->tdType() == "messageSenderUser") {
        id = fInt(*sender, "user_id");
        return "user";
    }
    if (sender->tdType() == "messageSenderChat") {
        id = fInt(*sender, "chat_id");
        return "chat";
    }
    return "";
}

// ---------------------------------------------------------------- Stars
StarAmount parseStarAmount(const Json *j) {
    StarAmount a;
    if (!j || !j->isObject()) return a;
    a.stars = fInt(*j, "star_count");
    a.nanostars = (int32_t)fInt(*j, "nanostar_count");
    return a;
}

std::string groupThousands(int64_t value) {
    bool neg = value < 0;
    uint64_t v = neg ? (uint64_t)(-(value + 1)) + 1 : (uint64_t)value;
    std::string digits = std::to_string(v);
    std::string out;
    int n = 0;
    for (auto it = digits.rbegin(); it != digits.rend(); ++it) {
        if (n && n % 3 == 0) out.push_back(',');
        out.push_back(*it);
        n++;
    }
    if (neg) out.push_back('-');
    std::reverse(out.begin(), out.end());
    return out;
}

std::string formatStars(int64_t stars) {
    return groupThousands(stars) + (stars == 1 || stars == -1 ? " Star" : " Stars");
}

std::string formatStarAmount(const StarAmount &a, bool withSign) {
    // Normalise sign: TDLib gives star_count and nanostar_count with the
    // same sign.
    bool neg = a.stars < 0 || (a.stars == 0 && a.nanostars < 0);
    int64_t whole = a.stars < 0 ? -a.stars : a.stars;
    int64_t nano = a.nanostars < 0 ? -(int64_t)a.nanostars : a.nanostars;
    int64_t cents = (nano + 5000000) / 10000000;  // two digits, rounded
    if (cents >= 100) {
        whole += 1;
        cents -= 100;
    }
    std::string out = groupThousands(whole);
    if (cents > 0) {
        char buf[8];
        if (cents % 10 == 0)
            std::snprintf(buf, sizeof buf, ".%lld", (long long)(cents / 10));
        else
            std::snprintf(buf, sizeof buf, ".%02lld", (long long)cents);
        out += buf;
    }
    if (neg && (whole > 0 || cents > 0)) return "-" + out;
    if (withSign && (whole > 0 || cents > 0)) return "+" + out;
    return out;
}

bool isStarsCurrency(const std::string &currency) { return currency == "XTR"; }

std::string formatPrice(int64_t minorAmount, const std::string &currency) {
    if (isStarsCurrency(currency)) return formatStars(minorAmount);
    static const char *zero[] = {"BIF", "CLP", "DJF", "GNF", "ISK", "JPY",
                                 "KMF", "KRW", "PYG", "RWF", "UGX", "VND",
                                 "VUV", "XAF", "XOF", "XPF"};
    bool zeroDecimal = false;
    for (const char *z : zero) zeroDecimal = zeroDecimal || currency == z;
    if (zeroDecimal) return groupThousands(minorAmount) + " " + currency;
    bool neg = minorAmount < 0;
    int64_t v = neg ? -minorAmount : minorAmount;
    char buf[8];
    std::snprintf(buf, sizeof buf, ".%02lld", (long long)(v % 100));
    return std::string(neg ? "-" : "") + groupThousands(v / 100) + buf + " " +
           currency;
}

// ---------------------------------------------------------------- URLs
std::string premiumPageUrl(const std::string &referrer) {
    std::string u = "https://t.me/premium";
    if (!referrer.empty()) u += "?ref=" + referrer;
    return u;
}

std::string starsPurchaseUrl() { return "https://fragment.com/stars/buy"; }

std::string giftCodeUrl(const std::string &code) {
    return "https://t.me/giftcode/" + code;
}

std::string parseGiftCodeLink(const std::string &url) {
    std::string u = url;
    for (const char *scheme : {"https://", "http://"})
        if (startsWith(lower(u), scheme)) u = u.substr(std::string(scheme).size());
    std::string code;
    std::string lu = lower(u);
    for (const char *host : {"t.me/giftcode/", "telegram.me/giftcode/",
                             "www.t.me/giftcode/"})
        if (startsWith(lu, host)) code = u.substr(std::string(host).size());
    if (code.empty() && startsWith(lu, "tg://giftcode?")) {
        std::string q = u.substr(14);
        size_t p = q.find("slug=");
        if (p != std::string::npos) code = q.substr(p + 5);
    }
    size_t cut = code.find_first_of("?&#/");
    if (cut != std::string::npos) code = code.substr(0, cut);
    for (char c : code)
        if (!std::isalnum((unsigned char)c) && c != '_' && c != '-') return "";
    return code;
}

std::string boostUrl(const std::string &username, int64_t chatId) {
    if (!username.empty()) return "https://t.me/boost/" + username;
    int64_t id = chatId < 0 ? -chatId : chatId;
    if (id > 1000000000000LL) id -= 1000000000000LL;
    return "https://t.me/boost?c=" + std::to_string(id);
}

std::string businessLinkSlug(const std::string &url) {
    std::string lu = lower(url);
    for (const char *p : {"https://t.me/m/", "http://t.me/m/", "t.me/m/"})
        if (startsWith(lu, p)) return url.substr(std::string(p).size());
    return "";
}

bool isHandOffUrl(const std::string &url) {
    std::string lu = lower(url);
    if (!(startsWith(lu, "https://") || startsWith(lu, "http://"))) return false;
    for (char c : url)
        if ((unsigned char)c <= 0x20) return false;
    return url.size() > 8;
}

// ---------------------------------------------------------------- Premium
std::string monthsLabel(int32_t months) {
    if (months == 12) return "1 year";
    if (months == 24) return "2 years";
    return std::to_string(months) + (months == 1 ? " month" : " months");
}

std::string perMonthPrice(const PremiumOption &o) {
    if (o.months <= 0) return formatPrice(o.amount, o.currency);
    return formatPrice(o.amount / o.months, o.currency) + "/month";
}

PremiumStatus parsePremiumState(const Json &j) {
    PremiumStatus s;
    if (j.tdType() != "premiumState") return s;
    s.loaded = true;
    s.stateText = fText(j, "state");
    if (const Json *opts = fArr(j, "payment_options")) {
        for (const Json &o : opts->arr) {
            const Json *po = o.find("payment_option");
            if (!po || !po->isObject()) continue;
            PremiumOption out;
            out.months = (int32_t)fInt(*po, "month_count");
            out.currency = fStr(*po, "currency");
            out.amount = fInt(*po, "amount");
            out.discount = (int32_t)fInt(*po, "discount_percentage");
            out.isCurrent = fBool(o, "is_current");
            out.isUpgrade = fBool(o, "is_upgrade");
            if (const Json *pl = po->find("payment_link"); pl && pl->isObject())
                out.paymentLink = *pl;
            s.options.push_back(out);
        }
    }
    return s;
}

PremiumFeature premiumFeatureInfo(const std::string &type) {
    struct Row { const char *type, *title, *desc; };
    static const Row rows[] = {
        {"premiumFeatureIncreasedLimits", "Doubled limits",
         "Up to 1000 channels, 20 folders, 10 pinned chats and more."},
        {"premiumFeatureIncreasedUploadFileSize", "4 GB uploads",
         "Send files of up to 4 GB each."},
        {"premiumFeatureImprovedDownloadSpeed", "Faster downloads",
         "No limits on download speed."},
        {"premiumFeatureVoiceRecognition", "Voice-to-text",
         "Read the transcript of any voice or video message."},
        {"premiumFeatureDisabledAds", "No ads",
         "No sponsored messages in public channels."},
        {"premiumFeatureUniqueReactions", "Infinite reactions",
         "React with thousands of emoji, several per message."},
        {"premiumFeatureUniqueStickers", "Premium stickers",
         "Exclusive stickers with full-screen effects."},
        {"premiumFeatureCustomEmoji", "Custom emoji",
         "Use animated emoji from any pack in messages."},
        {"premiumFeatureAdvancedChatManagement", "Advanced chat management",
         "Default folder, auto-archive and hide new chats."},
        {"premiumFeatureProfileBadge", "Premium badge",
         "A badge next to your name."},
        {"premiumFeatureEmojiStatus", "Emoji status",
         "Show an emoji next to your name."},
        {"premiumFeatureAnimatedProfilePhoto", "Animated profile pictures",
         "Video avatars that play everywhere."},
        {"premiumFeatureForumTopicIcon", "Topic icons",
         "Custom icons for forum topics."},
        {"premiumFeatureAppIcons", "App icons",
         "Extra app icons on mobile."},
        {"premiumFeatureRealTimeChatTranslation", "Real-time translation",
         "Translate whole chats as you read."},
        {"premiumFeatureUpgradedStories", "Upgraded stories",
         "Priority order, stealth mode, permanent views history."},
        {"premiumFeatureChatBoost", "Boosts",
         "Boost channels and groups you like."},
        {"premiumFeatureAccentColor", "Name and profile colours",
         "Choose a colour and logo for your name and profile."},
        {"premiumFeatureBackgroundForBoth", "Wallpapers for both sides",
         "Set a chat wallpaper for you and your contact."},
        {"premiumFeatureSavedMessagesTags", "Tags for messages",
         "Organise Saved Messages with tags."},
        {"premiumFeatureMessagePrivacy", "Message privacy",
         "Limit who can send you messages."},
        {"premiumFeatureLastSeenTimes", "Last seen times",
         "See others' last seen even when you hide yours."},
        {"premiumFeatureBusiness", "Telegram Business",
         "Opening hours, location, quick replies, greetings and chatbots."},
        {"premiumFeatureMessageEffects", "Message effects",
         "Add animated effects to messages you send."},
        {"premiumFeatureChecklists", "Checklists",
         "Plan tasks with checklists in any chat."},
        {"premiumFeaturePaidMessages", "Paid messages",
         "Charge Stars for messages from non-contacts."},
        {"premiumFeatureProtectPrivateChatContent", "Protected chats",
         "Stop forwarding and saving in private chats."},
        {"premiumFeatureTextComposition", "Text composition",
         "Writing tools for your messages."},
        {"premiumFeatureRichMessages", "Rich messages",
         "Richer formatting in messages."},
    };
    for (const Row &r : rows)
        if (type == r.type) return {r.type, r.title, r.desc};
    return {type, "", ""};
}

std::vector<PremiumFeature> parsePremiumFeatures(const Json &j) {
    std::vector<PremiumFeature> out;
    const Json *arr = fArr(j, "features");
    if (!arr) return out;
    for (const Json &f : arr->arr) {
        PremiumFeature info = premiumFeatureInfo(f.tdType());
        if (!info.title.empty()) out.push_back(info);
    }
    return out;
}

std::vector<PremiumFeature> defaultPremiumFeatures() {
    std::vector<PremiumFeature> out;
    for (const char *t :
         {"premiumFeatureIncreasedLimits", "premiumFeatureIncreasedUploadFileSize",
          "premiumFeatureImprovedDownloadSpeed", "premiumFeatureVoiceRecognition",
          "premiumFeatureDisabledAds", "premiumFeatureUniqueReactions",
          "premiumFeatureUniqueStickers", "premiumFeatureCustomEmoji",
          "premiumFeatureEmojiStatus", "premiumFeatureUpgradedStories",
          "premiumFeatureBusiness", "premiumFeatureRealTimeChatTranslation"})
        out.push_back(premiumFeatureInfo(t));
    return out;
}

GiftCodeInfo parseGiftCodeInfo(const Json &j) {
    GiftCodeInfo g;
    if (j.tdType() != "premiumGiftCodeInfo") return g;
    g.valid = true;
    g.creatorIsChat = senderIdOf(j.find("creator_id"), g.creatorId) == "chat";
    g.creationDate = fInt(j, "creation_date");
    g.isFromGiveaway = fBool(j, "is_from_giveaway");
    g.giveawayMessageId = fInt(j, "giveaway_message_id");
    g.monthCount = (int32_t)fInt(j, "month_count");
    g.dayCount = (int32_t)fInt(j, "day_count");
    g.userId = fInt(j, "user_id");
    g.useDate = fInt(j, "use_date");
    return g;
}

GiftCodeState giftCodeState(const GiftCodeInfo &g, int64_t myUserId) {
    if (g.useDate != 0)
        return g.userId == myUserId && myUserId != 0 ? GiftCodeState::UsedByMe
                                                     : GiftCodeState::Used;
    if (g.userId != 0 && g.userId != myUserId) return GiftCodeState::ForSomeoneElse;
    return GiftCodeState::Unused;
}

bool giftCodeCanApply(const GiftCodeInfo &g, int64_t myUserId) {
    return g.valid && giftCodeState(g, myUserId) == GiftCodeState::Unused;
}

std::string giftCodeDuration(const GiftCodeInfo &g) {
    if (g.monthCount > 0) return monthsLabel(g.monthCount);
    return std::to_string(g.dayCount) + (g.dayCount == 1 ? " day" : " days");
}

GiveawayInfo parseGiveawayInfo(const Json &j) {
    GiveawayInfo g;
    std::string t = j.tdType();
    if (t == "giveawayInfoOngoing") {
        g.valid = true;
        g.creationDate = fInt(j, "creation_date");
        g.isEnded = fBool(j, "is_ended");
        if (const Json *st = j.find("status"); st && st->isObject()) {
            g.status = st->tdType();
            g.disallowedCountry = fStr(*st, "user_country_code");
        }
    } else if (t == "giveawayInfoCompleted") {
        g.valid = true;
        g.completed = true;
        g.creationDate = fInt(j, "creation_date");
        g.selectionDate = fInt(j, "actual_winners_selection_date");
        g.wasRefunded = fBool(j, "was_refunded");
        g.isWinner = fBool(j, "is_winner");
        g.winnerCount = (int32_t)fInt(j, "winner_count");
        g.activationCount = (int32_t)fInt(j, "activation_count");
        g.giftCode = fStr(j, "gift_code");
        g.wonStars = fInt(j, "won_star_count");
    }
    return g;
}

std::string giveawayStatusText(const GiveawayInfo &g) {
    if (!g.valid) return "";
    if (g.completed) {
        if (g.wasRefunded) return "The giveaway was cancelled and refunded.";
        if (g.isWinner) {
            if (g.wonStars > 0) return "You won " + formatStars(g.wonStars) + "!";
            return "You won a Premium gift code.";
        }
        return "The giveaway is over. " + std::to_string(g.winnerCount) +
               " winners were chosen, " + std::to_string(g.activationCount) +
               " codes activated.";
    }
    if (g.isEnded) return "The giveaway has ended; winners are being chosen.";
    if (g.status == "giveawayParticipantStatusParticipating")
        return "You are taking part in this giveaway.";
    if (g.status == "giveawayParticipantStatusAlreadyWasMember")
        return "You can't take part: you joined before the giveaway started.";
    if (g.status == "giveawayParticipantStatusAdministrator")
        return "You can't take part: you're an admin of a participating chat.";
    if (g.status == "giveawayParticipantStatusDisallowedCountry")
        return "You can't take part from your country (" + g.disallowedCountry + ").";
    return "You're eligible. Join the channel to take part.";
}

Json giveawayParamsJson(const GiveawayParams &p) {
    Json j = obj("giveawayParameters");
    j.set("boosted_chat_id", Json::makeInt(p.boostedChatId));
    Json add = Json::makeArr();
    for (int64_t id : p.additionalChatIds) add.push(Json::makeInt(id));
    j.set("additional_chat_ids", add);
    j.set("winners_selection_date", Json::makeInt(p.selectionDate));
    j.set("only_new_members", Json::makeBool(p.onlyNewMembers));
    j.set("has_public_winners", Json::makeBool(p.hasPublicWinners));
    Json cc = Json::makeArr();
    for (const auto &c : p.countryCodes) cc.push(Json::makeStr(c));
    j.set("country_codes", cc);
    j.set("prize_description", Json::makeStr(p.prizeDescription));
    return j;
}

std::string validateGiveaway(const GiveawayParams &p, int32_t winners,
                             int64_t now) {
    if (p.boostedChatId == 0) return "Choose the channel to boost.";
    if (winners < 1) return "Choose at least one winner.";
    if (p.selectionDate <= now) return "The end date must be in the future.";
    if (p.selectionDate > now + 31LL * 86400 * 12)
        return "The end date is too far away.";
    if (p.additionalChatIds.size() > 10) return "At most 10 extra channels.";
    if (p.countryCodes.size() > 10) return "At most 10 countries.";
    if (p.prizeDescription.size() > 128) return "The prize text is too long.";
    return "";
}

// ---------------------------------------------------------------- Stars models
StarTransactionPage parseStarTransactions(const Json &j) {
    StarTransactionPage out;
    out.balance = parseStarAmount(j.find("star_amount"));
    out.nextOffset = fStr(j, "next_offset");
    const Json *arr = fArr(j, "transactions");
    if (!arr) return out;
    for (const Json &t : arr->arr) {
        StarTransaction tx;
        tx.id = fStr(t, "id");
        tx.amount = parseStarAmount(t.find("star_amount"));
        tx.isRefund = fBool(t, "is_refund");
        tx.date = fInt(t, "date");
        if (const Json *ty = t.find("type"); ty && ty->isObject()) {
            tx.type = ty->tdType();
            tx.peerId = fInt(*ty, "user_id");
            if (!tx.peerId) tx.peerId = fInt(*ty, "chat_id");
            if (!tx.peerId) senderIdOf(ty->find("owner_id"), tx.peerId);
            if (!tx.peerId) senderIdOf(ty->find("sender_id"), tx.peerId);
            if (const Json *pi = ty->find("product_info"); pi && pi->isObject())
                tx.productTitle = fStr(*pi, "title");
        }
        out.items.push_back(tx);
    }
    return out;
}

std::string starTransactionTitle(const StarTransaction &t) {
    struct Row { const char *key, *title; };
    static const Row rows[] = {
        {"PremiumBotDeposit", "Stars top-up"},
        {"AppStoreDeposit", "Stars top-up (App Store)"},
        {"GooglePlayDeposit", "Stars top-up (Google Play)"},
        {"FragmentDeposit", "Stars top-up (Fragment)"},
        {"UserDeposit", "Gift from a user"},
        {"GiveawayDeposit", "Giveaway prize"},
        {"FragmentWithdrawal", "Withdrawal to Fragment"},
        {"TelegramAdsWithdrawal", "Withdrawal to ads balance"},
        {"TelegramApiUsage", "Paid API usage"},
        {"BotPaidMediaPurchase", "Paid media"},
        {"BotPaidMediaSale", "Paid media sold"},
        {"ChannelPaidMediaPurchase", "Paid media"},
        {"ChannelPaidMediaSale", "Paid media sold"},
        {"BotInvoicePurchase", "Bot purchase"},
        {"BotInvoiceSale", "Bot sale"},
        {"BotSubscriptionPurchase", "Bot subscription"},
        {"BotSubscriptionSale", "Bot subscription sold"},
        {"ChannelSubscriptionPurchase", "Channel subscription"},
        {"ChannelSubscriptionSale", "Channel subscription sold"},
        {"GiftPurchase", "Gift"},
        {"GiftSale", "Gift converted"},
        {"GiftUpgrade", "Gift upgrade"},
        {"GiftTransfer", "Gift transfer"},
        {"UpgradedGiftPurchase", "Collectible gift"},
        {"UpgradedGiftSale", "Collectible gift sold"},
        {"ChannelPaidReactionSend", "Paid reaction"},
        {"ChannelPaidReactionReceive", "Paid reaction received"},
        {"PaidMessageSend", "Paid messages"},
        {"PaidMessageReceive", "Paid messages received"},
        {"PremiumPurchase", "Premium gift"},
        {"AffiliateProgramCommission", "Affiliate commission"},
        {"SuggestedPostPaymentSend", "Suggested post"},
        {"SuggestedPostPaymentReceive", "Suggested post"},
    };
    std::string base;
    const std::string pre = "starTransactionType";
    std::string key = startsWith(t.type, pre) ? t.type.substr(pre.size()) : t.type;
    for (const Row &r : rows)
        if (key == r.key) base = r.title;
    if (base.empty()) base = t.amount.stars >= 0 ? "Incoming Stars" : "Stars spent";
    if (!t.productTitle.empty() &&
        (key == "BotInvoicePurchase" || key == "BotInvoiceSale" ||
         key == "BotSubscriptionPurchase" || key == "BotSubscriptionSale"))
        base = t.productTitle;
    if (t.isRefund) base = "Refund: " + base;
    return base;
}

std::vector<StarTransaction> filterTransactions(
    const std::vector<StarTransaction> &all, TxFilter f) {
    std::vector<StarTransaction> out;
    for (const auto &t : all) {
        if (f == TxFilter::Incoming && !t.incoming()) continue;
        if (f == TxFilter::Outgoing && t.incoming()) continue;
        out.push_back(t);
    }
    std::stable_sort(out.begin(), out.end(),
                     [](const StarTransaction &a, const StarTransaction &b) {
                         return a.date > b.date;
                     });
    return out;
}

StarSubscriptionPage parseStarSubscriptions(const Json &j) {
    StarSubscriptionPage out;
    out.balance = parseStarAmount(j.find("star_amount"));
    out.requiredStars = fInt(j, "required_star_count");
    out.nextOffset = fStr(j, "next_offset");
    const Json *arr = fArr(j, "subscriptions");
    if (!arr) return out;
    for (const Json &s : arr->arr) {
        StarSubscription sub;
        sub.id = fStr(s, "id");
        sub.chatId = fInt(s, "chat_id");
        sub.expirationDate = fInt(s, "expiration_date");
        sub.isCanceled = fBool(s, "is_canceled");
        sub.isExpiring = fBool(s, "is_expiring");
        if (const Json *p = s.find("pricing"); p && p->isObject()) {
            sub.period = (int32_t)fInt(*p, "period");
            sub.stars = fInt(*p, "star_count");
        }
        if (const Json *ty = s.find("type"); ty && ty->isObject()) {
            if (ty->tdType() == "starSubscriptionTypeBot") {
                sub.isBot = true;
                sub.canceledByBot = fBool(*ty, "is_canceled_by_bot");
                sub.title = fStr(*ty, "title");
                sub.link = fStr(*ty, "invoice_link");
            } else {
                sub.canReuse = fBool(*ty, "can_reuse");
                sub.link = fStr(*ty, "invite_link");
            }
        }
        out.items.push_back(sub);
    }
    return out;
}

std::string subscriptionStatusText(const StarSubscription &s, int64_t now) {
    if (s.expirationDate > 0 && s.expirationDate <= now) return "Expired";
    if (s.canceledByBot) return "Cancelled by the bot";
    if (s.isCanceled) return "Cancelled, active until " + formatDate(s.expirationDate);
    return "Renews on " + formatDate(s.expirationDate);
}

std::string subscriptionPriceText(const StarSubscription &s) {
    std::string per;
    if (s.period == 2592000) per = "month";
    else if (s.period == 604800) per = "week";
    else if (s.period == 86400) per = "day";
    else if (s.period == 31536000) per = "year";
    else if (s.period > 0) per = std::to_string(s.period / 86400) + " days";
    return per.empty() ? formatStars(s.stars) : formatStars(s.stars) + " / " + per;
}

SubAction subscriptionAction(const StarSubscription &s, int64_t now) {
    bool expired = s.expirationDate > 0 && s.expirationDate <= now;
    if (expired) return s.canReuse ? SubAction::Rejoin : SubAction::None;
    if (s.canceledByBot) return SubAction::None;
    if (s.isCanceled) return SubAction::Renew;
    return SubAction::Cancel;
}

std::vector<StarOption> parseStarPaymentOptions(const Json &j) {
    std::vector<StarOption> out;
    const Json *arr = fArr(j, "options");
    if (!arr) return out;
    for (const Json &o : arr->arr) {
        StarOption s;
        s.stars = fInt(o, "star_count");
        s.currency = fStr(o, "currency");
        s.amount = fInt(o, "amount");
        s.isAdditional = fBool(o, "is_additional");
        out.push_back(s);
    }
    return out;
}

// ---------------------------------------------------------------- paid reactions
std::vector<PaidReactor> parsePaidReactors(const Json *reactions) {
    std::vector<PaidReactor> out;
    if (!reactions || !reactions->isObject()) return out;
    const Json *arr = fArr(*reactions, "paid_reactors");
    if (!arr) return out;
    for (const Json &r : arr->arr) {
        PaidReactor p;
        senderIdOf(r.find("sender_id"), p.senderId);
        p.stars = fInt(r, "star_count");
        p.isTop = fBool(r, "is_top");
        p.isMe = fBool(r, "is_me");
        p.isAnonymous = fBool(r, "is_anonymous");
        out.push_back(p);
    }
    std::stable_sort(out.begin(), out.end(),
                     [](const PaidReactor &a, const PaidReactor &b) {
                         return a.stars > b.stars;
                     });
    return out;
}

int64_t paidReactionTotal(const std::vector<PaidReactor> &r) {
    int64_t t = 0;
    for (const auto &p : r) t += p.stars;
    return t;
}

const std::vector<int64_t> &paidReactionPresets() {
    static const std::vector<int64_t> p = {1, 10, 50, 100, 500, 1000, 2500};
    return p;
}

int64_t clampPaidReaction(int64_t stars) {
    if (stars < 1) return 1;
    if (stars > kPaidReactionMax) return kPaidReactionMax;
    return stars;
}

std::string paidReactionError(int64_t stars, int64_t balance) {
    if (stars < 1) return "Choose at least 1 Star.";
    if (stars > kPaidReactionMax)
        return "At most " + formatStars(kPaidReactionMax) + " per message.";
    if (stars > balance) return "Not enough Stars. Buy Stars to continue.";
    return "";
}

// ---------------------------------------------------------------- boosts
BoostStatus parseBoostStatus(const Json &j) {
    BoostStatus s;
    if (j.tdType() != "chatBoostStatus") return s;
    s.loaded = true;
    s.url = fStr(j, "boost_url");
    if (const Json *a = fArr(j, "applied_slot_ids"))
        for (const Json &v : a->arr) s.appliedSlots.push_back((int32_t)v.asInt());
    s.level = (int32_t)fInt(j, "level");
    s.giftCodeBoosts = (int32_t)fInt(j, "gift_code_boost_count");
    s.boostCount = (int32_t)fInt(j, "boost_count");
    s.currentLevelBoosts = (int32_t)fInt(j, "current_level_boost_count");
    s.nextLevelBoosts = (int32_t)fInt(j, "next_level_boost_count");
    s.premiumMembers = (int32_t)fInt(j, "premium_member_count");
    if (const Json *p = j.find("premium_member_percentage")) s.premiumPercent = p->asDouble();
    if (const Json *pg = fArr(j, "prepaid_giveaways")) {
        for (const Json &g : pg->arr) {
            PrepaidGiveaway p;
            p.id = fInt(g, "id");
            p.winnerCount = (int32_t)fInt(g, "winner_count");
            p.boostCount = (int32_t)fInt(g, "boost_count");
            p.paymentDate = fInt(g, "payment_date");
            if (const Json *pr = g.find("prize"); pr && pr->isObject()) {
                p.months = (int32_t)fInt(*pr, "month_count");
                p.stars = fInt(*pr, "star_count");
            }
            s.prepaid.push_back(p);
        }
    }
    return s;
}

float boostProgress(const BoostStatus &s) {
    if (s.nextLevelBoosts <= 0) return 1.0f;
    int32_t span = s.nextLevelBoosts - s.currentLevelBoosts;
    if (span <= 0) return 1.0f;
    float p = (float)(s.boostCount - s.currentLevelBoosts) / (float)span;
    return p < 0 ? 0 : (p > 1 ? 1 : p);
}

int32_t boostsToNextLevel(const BoostStatus &s) {
    if (s.nextLevelBoosts <= 0) return 0;
    int32_t left = s.nextLevelBoosts - s.boostCount;
    return left > 0 ? left : 0;
}

BoostList parseChatBoosts(const Json &j) {
    BoostList out;
    out.total = (int32_t)fInt(j, "total_count");
    out.nextOffset = fStr(j, "next_offset");
    const Json *arr = fArr(j, "boosts");
    if (!arr) return out;
    for (const Json &b : arr->arr) {
        ChatBoost c;
        c.id = fStr(b, "id");
        c.count = (int32_t)fInt(b, "count");
        c.startDate = fInt(b, "start_date");
        c.expirationDate = fInt(b, "expiration_date");
        if (const Json *src = b.find("source"); src && src->isObject()) {
            std::string t = src->tdType();
            c.source = t == "chatBoostSourceGiftCode"   ? "giftCode"
                       : t == "chatBoostSourceGiveaway" ? "giveaway"
                                                        : "premium";
            c.userId = fInt(*src, "user_id");
            c.giftCode = fStr(*src, "gift_code");
            c.stars = fInt(*src, "star_count");
            c.isUnclaimed = fBool(*src, "is_unclaimed");
        }
        out.items.push_back(c);
    }
    return out;
}

std::vector<BoostSlot> parseBoostSlots(const Json &j) {
    std::vector<BoostSlot> out;
    const Json *arr = fArr(j, "slots");
    if (!arr) return out;
    for (const Json &s : arr->arr) {
        BoostSlot b;
        b.id = (int32_t)fInt(s, "slot_id");
        b.boostedChatId = fInt(s, "currently_boosted_chat_id");
        b.expirationDate = fInt(s, "expiration_date");
        b.cooldownUntil = fInt(s, "cooldown_until_date");
        out.push_back(b);
    }
    return out;
}

std::vector<int32_t> pickBoostSlots(const std::vector<BoostSlot> &slots,
                                    int64_t chatId, int64_t now) {
    for (const auto &s : slots)
        if (s.boostedChatId == 0) return {s.id};
    const BoostSlot *best = nullptr;
    for (const auto &s : slots) {
        if (s.boostedChatId == chatId) continue;
        if (s.cooldownUntil > now) continue;
        if (!best || s.expirationDate < best->expirationDate) best = &s;
    }
    if (best) return {best->id};
    return {};
}

std::vector<std::string> parseLevelFeatures(const Json &j) {
    std::vector<std::string> out;
    auto count = [&](const char *k, const char *label) {
        int64_t n = fInt(j, k);
        if (n > 0) out.push_back(std::to_string(n) + " " + label);
    };
    auto flag = [&](const char *k, const char *label) {
        if (fBool(j, k)) out.push_back(label);
    };
    count("story_per_day_count", "stories per day");
    count("custom_emoji_reaction_count", "custom emoji reactions");
    count("title_color_count", "title colours");
    count("profile_accent_color_count", "profile colours");
    count("accent_color_count", "name colours");
    count("chat_theme_background_count", "chat wallpapers");
    flag("can_set_profile_background_custom_emoji", "Profile logo");
    flag("can_set_background_custom_emoji", "Reply logo");
    flag("can_set_emoji_status", "Emoji status");
    flag("can_set_custom_background", "Custom wallpaper");
    flag("can_set_custom_emoji_sticker_set", "Custom emoji pack");
    flag("can_enable_automatic_translation", "Automatic translation");
    flag("can_recognize_speech", "Voice-to-text for members");
    flag("can_disable_sponsored_messages", "Turn off sponsored messages");
    return out;
}

// ---------------------------------------------------------------- business
BusinessChatLink parseBusinessChatLink(const Json &j) {
    BusinessChatLink l;
    l.link = fStr(j, "link");
    l.title = fStr(j, "title");
    l.text = fText(j, "text");
    l.views = (int32_t)fInt(j, "view_count");
    return l;
}

std::vector<BusinessChatLink> parseBusinessChatLinks(const Json &j) {
    std::vector<BusinessChatLink> out;
    const Json *arr = fArr(j, "links");
    if (!arr) return out;
    for (const Json &l : arr->arr) out.push_back(parseBusinessChatLink(l));
    return out;
}

ConnectedBot parseConnectedBot(const Json &j) {
    ConnectedBot b;
    // getBusinessConnectedBot answers a businessConnectedBot
    // (td_api.tl:17012).
    if (j.tdType() != "businessConnectedBot") return b;
    b.present = true;
    b.botUserId = fInt(j, "bot_user_id");
    if (const Json *r = j.find("rights"); r && r->isObject())
        b.canReply = fBool(*r, "can_reply");
    if (const Json *rec = j.find("recipients"); rec && rec->isObject()) {
        const Json *ids = fArr(*rec, "chat_ids");
        b.allChats = fBool(*rec, "select_existing_chats") &&
                     fBool(*rec, "select_new_chats") &&
                     fBool(*rec, "select_contacts") &&
                     fBool(*rec, "select_non_contacts") &&
                     !fBool(*rec, "exclude_selected") &&
                     (!ids || ids->arr.empty());
    }
    return b;
}

QuickReply parseQuickReply(const Json &s) {
    QuickReply q;
    q.id = (int32_t)fInt(s, "id");
    q.name = fStr(s, "name");
    q.messageCount = (int32_t)fInt(s, "message_count");
    if (const Json *m = s.find("first_message"); m && m->isObject())
        if (const Json *c = m->find("content"); c && c->isObject()) {
            if (c->tdType() == "messageText") q.firstText = fText(*c, "text");
            else q.firstText = fText(*c, "caption");
            if (q.firstText.empty()) q.firstText = "[media]";
        }
    return q;
}

std::string validateShortcutName(const std::string &name) {
    if (name.empty()) return "Enter a shortcut name.";
    if (name.size() > 32) return "Shortcut names are up to 32 characters.";
    for (char c : name)
        if (!std::isalnum((unsigned char)c) && c != '_')
            return "Use letters, digits and underscores only.";
    return "";
}

std::vector<QuickReply> matchQuickReplies(const std::vector<QuickReply> &all,
                                          const std::string &text) {
    std::vector<QuickReply> out;
    if (text.empty() || text[0] != '/') return out;
    if (text.find_first_of(" \n\t") != std::string::npos) return out;
    std::string prefix = lower(text.substr(1));
    for (const auto &q : all)
        if (startsWith(lower(q.name), prefix)) out.push_back(q);
    return out;
}

OpeningHours parseOpeningHours(const Json *j) {
    OpeningHours h;
    if (!j || !j->isObject()) return h;
    h.timeZone = fStr(*j, "time_zone_id");
    if (const Json *arr = fArr(*j, "opening_hours"))
        for (const Json &i : arr->arr)
            h.intervals.push_back({(int32_t)fInt(i, "start_minute"),
                                   (int32_t)fInt(i, "end_minute")});
    return h;
}

std::vector<std::string> formatOpeningHours(const OpeningHours &h) {
    const int32_t kDay = 24 * 60, kWeek = 7 * kDay;
    std::vector<std::vector<std::pair<int32_t, int32_t>>> perDay(7);
    for (const auto &iv : h.intervals) {
        int32_t s = iv.start, e = iv.end;
        if (e <= s) continue;
        // Split at day boundaries (intervals may span midnight and wrap
        // past Sunday into the next week).
        while (s < e) {
            int32_t day = (s / kDay) % 7;
            int32_t dayEnd = (s / kDay + 1) * kDay;
            int32_t segEnd = std::min(e, dayEnd);
            perDay[day].push_back({s % kDay, segEnd - (s / kDay) * kDay});
            s = segEnd;
            if (s >= kWeek * 2) break;
        }
    }
    std::vector<std::string> out;
    for (int d = 0; d < 7; d++) {
        auto &v = perDay[d];
        std::sort(v.begin(), v.end());
        std::string line = std::string(kDayNames[d]) + " ";
        if (v.empty()) {
            line += "Closed";
        } else if (v.size() == 1 && v[0].first == 0 && v[0].second >= kDay) {
            line += "Open 24 hours";
        } else {
            for (size_t i = 0; i < v.size(); i++) {
                if (i) line += ", ";
                line += hhmm(v[i].first) + "\xE2\x80\x93" +
                        (v[i].second >= kDay ? std::string("24:00") : hhmm(v[i].second));
            }
        }
        out.push_back(line);
    }
    return out;
}

bool isOpenAt(const OpeningHours &h, int32_t m) {
    const int32_t kWeek = 7 * 24 * 60;
    for (const auto &iv : h.intervals) {
        if (m >= iv.start && m < iv.end) return true;
        if (m + kWeek >= iv.start && m + kWeek < iv.end) return true;  // wrap
    }
    return false;
}

int32_t minuteOfWeek(int64_t unixTime, int32_t utcOffsetSeconds) {
    int64_t t = unixTime + utcOffsetSeconds;
    // 1970-01-01 was a Thursday (day 3 when Monday = 0).
    int64_t days = t >= 0 ? t / 86400 : (t - 86399) / 86400;
    int64_t dow = ((days + 3) % 7 + 7) % 7;
    int64_t secOfDay = t - days * 86400;
    return (int32_t)(dow * 1440 + secOfDay / 60);
}

// ---------------------------------------------------------------- invoices
InvoiceMessage parseInvoiceMessage(const Json &c) {
    InvoiceMessage m;
    if (c.tdType() != "messageInvoice") return m;
    m.valid = true;
    if (const Json *pi = c.find("product_info"); pi && pi->isObject()) {
        m.title = fStr(*pi, "title");
        m.description = fText(*pi, "description");
    } else {
        m.title = fStr(c, "title");  // older schema
        m.description = fText(c, "description");
    }
    m.currency = fStr(c, "currency");
    m.totalAmount = fInt(c, "total_amount");
    m.isTest = fBool(c, "is_test");
    m.needShipping = fBool(c, "need_shipping_address");
    m.receiptMessageId = fInt(c, "receipt_message_id");
    const Json *pm = c.find("paid_media");
    m.hasPaidMedia = pm && pm->isObject();
    return m;
}

PaidMediaMessage parsePaidMedia(const Json &c) {
    PaidMediaMessage m;
    if (c.tdType() != "messagePaidMedia") return m;
    m.valid = true;
    m.stars = fInt(c, "star_count");
    m.caption = fText(c, "caption");
    if (const Json *arr = fArr(c, "media")) {
        m.count = (int32_t)arr->arr.size();
        m.locked = !arr->arr.empty();
        for (const Json &x : arr->arr)
            if (x.tdType() != "paidMediaPreview") m.locked = false;
    }
    return m;
}

// ---------------------------------------------------------------- requests
Json reqGetPremiumState() { return obj("getPremiumState"); }

Json reqGetPremiumFeatures() {
    Json r = obj("getPremiumFeatures");
    r.set("source", obj("premiumSourceSettings"));
    return r;
}

Json reqGetInternalLink(const Json &linkType, bool isHttp) {
    Json r = obj("getInternalLink");
    r.set("type", linkType);
    r.set("is_http", Json::makeBool(isHttp));
    return r;
}

Json reqCheckGiftCode(const std::string &code) {
    Json r = obj("checkPremiumGiftCode");
    r.set("code", Json::makeStr(code));
    return r;
}

Json reqApplyGiftCode(const std::string &code) {
    Json r = obj("applyPremiumGiftCode");
    r.set("code", Json::makeStr(code));
    return r;
}

Json reqGetGiveawayInfo(int64_t chatId, int64_t messageId) {
    Json r = obj("getGiveawayInfo");
    r.set("chat_id", Json::makeInt(chatId));
    r.set("message_id", Json::makeInt(messageId));
    return r;
}

Json reqLaunchPrepaidGiveaway(int64_t giveawayId, const GiveawayParams &p,
                              int32_t winners, int64_t stars) {
    Json r = obj("launchPrepaidGiveaway");
    // int64 travels as a string in TDLib JSON.
    r.set("giveaway_id", Json::makeStr(std::to_string(giveawayId)));
    r.set("parameters", giveawayParamsJson(p));
    r.set("winner_count", Json::makeInt(winners));
    r.set("star_count", Json::makeInt(stars));
    return r;
}

Json reqGiftPremiumWithStars(int64_t userId, int64_t stars, int32_t months,
                             const std::string &text) {
    Json r = obj("giftPremiumWithStars");
    r.set("user_id", Json::makeInt(userId));
    r.set("star_count", Json::makeInt(stars));
    r.set("month_count", Json::makeInt(months));
    r.set("text", formatted(text));
    return r;
}

Json reqGetPremiumGiftPaymentOptions() { return obj("getPremiumGiftPaymentOptions"); }

Json reqGetStarTransactions(int64_t ownerUserId, TxFilter f,
                            const std::string &offset, int32_t limit) {
    Json r = obj("getStarTransactions");
    Json owner = obj("messageSenderUser");
    owner.set("user_id", Json::makeInt(ownerUserId));
    r.set("owner_id", owner);
    r.set("subscription_id", Json::makeStr(""));
    if (f == TxFilter::Incoming) r.set("direction", obj("transactionDirectionIncoming"));
    else if (f == TxFilter::Outgoing) r.set("direction", obj("transactionDirectionOutgoing"));
    else r.set("direction", Json());  // null = both directions
    r.set("offset", Json::makeStr(offset));
    r.set("limit", Json::makeInt(limit));
    return r;
}

Json reqGetStarSubscriptions(bool onlyExpiring, const std::string &offset) {
    Json r = obj("getStarSubscriptions");
    r.set("only_expiring", Json::makeBool(onlyExpiring));
    r.set("offset", Json::makeStr(offset));
    return r;
}

Json reqEditStarSubscription(const std::string &id, bool cancel) {
    Json r = obj("editStarSubscription");
    r.set("subscription_id", Json::makeStr(id));
    r.set("is_canceled", Json::makeBool(cancel));
    return r;
}

Json reqReuseStarSubscription(const std::string &id) {
    Json r = obj("reuseStarSubscription");
    r.set("subscription_id", Json::makeStr(id));
    return r;
}

Json reqGetStarPaymentOptions() { return obj("getStarPaymentOptions"); }

Json reqAddPaidReaction(int64_t chatId, int64_t messageId, int64_t stars,
                        bool anonymous) {
    Json r = obj("addPendingPaidMessageReaction");
    r.set("chat_id", Json::makeInt(chatId));
    r.set("message_id", Json::makeInt(messageId));
    r.set("star_count", Json::makeInt(stars));
    r.set("type", obj(anonymous ? "paidReactionTypeAnonymous" : "paidReactionTypeRegular"));
    return r;
}

Json reqCommitPaidReaction(int64_t chatId, int64_t messageId) {
    Json r = obj("commitPendingPaidMessageReactions");
    r.set("chat_id", Json::makeInt(chatId));
    r.set("message_id", Json::makeInt(messageId));
    return r;
}

Json reqGetChatBoostStatus(int64_t chatId) {
    Json r = obj("getChatBoostStatus");
    r.set("chat_id", Json::makeInt(chatId));
    return r;
}

Json reqGetChatBoosts(int64_t chatId, bool onlyGiftCodes,
                      const std::string &offset, int32_t limit) {
    Json r = obj("getChatBoosts");
    r.set("chat_id", Json::makeInt(chatId));
    r.set("only_gift_codes", Json::makeBool(onlyGiftCodes));
    r.set("offset", Json::makeStr(offset));
    r.set("limit", Json::makeInt(limit));
    return r;
}

Json reqGetChatBoostLink(int64_t chatId) {
    Json r = obj("getChatBoostLink");
    r.set("chat_id", Json::makeInt(chatId));
    return r;
}

Json reqGetAvailableBoostSlots() { return obj("getAvailableChatBoostSlots"); }

Json reqBoostChat(int64_t chatId, const std::vector<int32_t> &slots) {
    Json r = obj("boostChat");
    r.set("chat_id", Json::makeInt(chatId));
    Json a = Json::makeArr();
    for (int32_t s : slots) a.push(Json::makeInt(s));
    r.set("slot_ids", a);
    return r;
}

Json reqGetBoostLevelFeatures(bool isChannel, int32_t level) {
    Json r = obj("getChatBoostLevelFeatures");
    r.set("is_channel", Json::makeBool(isChannel));
    r.set("level", Json::makeInt(level));
    return r;
}

Json reqGetBusinessChatLinks() { return obj("getBusinessChatLinks"); }

static Json inputLink(const std::string &title, const std::string &text) {
    Json l = obj("inputBusinessChatLink");
    l.set("text", formatted(text));
    l.set("title", Json::makeStr(title));
    return l;
}

Json reqCreateBusinessChatLink(const std::string &title,
                               const std::string &text) {
    Json r = obj("createBusinessChatLink");
    r.set("link_info", inputLink(title, text));
    return r;
}

Json reqEditBusinessChatLink(const std::string &link, const std::string &title,
                             const std::string &text) {
    Json r = obj("editBusinessChatLink");
    r.set("link", Json::makeStr(link));
    r.set("link_info", inputLink(title, text));
    return r;
}

Json reqDeleteBusinessChatLink(const std::string &link) {
    Json r = obj("deleteBusinessChatLink");
    r.set("link", Json::makeStr(link));
    return r;
}

Json reqGetConnectedBot() { return obj("getBusinessConnectedBot"); }

Json reqSetConnectedBot(int64_t botUserId, bool canReply) {
    Json bot = obj("businessConnectedBot");
    bot.set("bot_user_id", Json::makeInt(botUserId));
    bot.set("recipients", allPrivateChats());
    Json rights = obj("businessBotRights");
    rights.set("can_reply", Json::makeBool(canReply));
    rights.set("can_read_messages", Json::makeBool(true));
    for (const char *k : {"can_delete_sent_messages", "can_delete_all_messages",
                          "can_edit_name", "can_edit_bio", "can_edit_profile_photo",
                          "can_edit_username", "can_view_gifts_and_stars",
                          "can_sell_gifts", "can_change_gift_settings",
                          "can_transfer_and_upgrade_gifts", "can_transfer_stars",
                          "can_manage_stories"})
        rights.set(k, Json::makeBool(false));
    bot.set("rights", rights);
    Json r = obj("setBusinessConnectedBot");
    r.set("bot", bot);
    return r;
}

Json reqDeleteConnectedBot(int64_t botUserId) {
    Json r = obj("deleteBusinessConnectedBot");
    r.set("bot_user_id", Json::makeInt(botUserId));
    return r;
}

Json reqLoadQuickReplies() { return obj("loadQuickReplyShortcuts"); }

Json reqLoadQuickReplyMessages(int32_t shortcutId) {
    Json r = obj("loadQuickReplyShortcutMessages");
    r.set("shortcut_id", Json::makeInt(shortcutId));
    return r;
}

Json reqRenameQuickReply(int32_t shortcutId, const std::string &name) {
    Json r = obj("setQuickReplyShortcutName");
    r.set("shortcut_id", Json::makeInt(shortcutId));
    r.set("name", Json::makeStr(name));
    return r;
}

Json reqDeleteQuickReply(int32_t shortcutId) {
    Json r = obj("deleteQuickReplyShortcut");
    r.set("shortcut_id", Json::makeInt(shortcutId));
    return r;
}

Json reqAddQuickReplyMessage(const std::string &name, const std::string &text) {
    Json r = obj("addQuickReplyShortcutMessage");
    r.set("shortcut_name", Json::makeStr(name));
    r.set("reply_to_message_id", Json::makeInt(0));
    Json c = obj("inputMessageText");
    c.set("text", formatted(text));
    c.set("link_preview_options", Json());
    c.set("clear_draft", Json::makeBool(false));
    r.set("input_message_content", c);
    return r;
}

Json reqSendQuickReply(int64_t chatId, int32_t shortcutId, int32_t sendingId) {
    Json r = obj("sendQuickReplyShortcutMessages");
    r.set("chat_id", Json::makeInt(chatId));
    r.set("shortcut_id", Json::makeInt(shortcutId));
    r.set("sending_id", Json::makeInt(sendingId));
    return r;
}

Json reqSetGreeting(int32_t shortcutId, int32_t inactivityDays) {
    Json s = obj("businessGreetingMessageSettings");
    s.set("shortcut_id", Json::makeInt(shortcutId));
    s.set("recipients", allPrivateChats());
    int32_t d = inactivityDays < 7 ? 7 : (inactivityDays > 365 ? 365 : inactivityDays);
    s.set("inactivity_days", Json::makeInt(d));
    Json r = obj("setBusinessGreetingMessageSettings");
    r.set("greeting_message_settings", s);
    return r;
}

Json reqClearGreeting() {
    Json r = obj("setBusinessGreetingMessageSettings");
    r.set("greeting_message_settings", Json());
    return r;
}

Json reqSetAway(int32_t shortcutId, bool outsideHoursOnly, bool offlineOnly) {
    Json s = obj("businessAwayMessageSettings");
    s.set("shortcut_id", Json::makeInt(shortcutId));
    s.set("recipients", allPrivateChats());
    s.set("schedule", obj(outsideHoursOnly
                              ? "businessAwayMessageScheduleOutsideOfOpeningHours"
                              : "businessAwayMessageScheduleAlways"));
    s.set("offline_only", Json::makeBool(offlineOnly));
    Json r = obj("setBusinessAwayMessageSettings");
    r.set("away_message_settings", s);
    return r;
}

Json reqClearAway() {
    Json r = obj("setBusinessAwayMessageSettings");
    r.set("away_message_settings", Json());
    return r;
}

Json reqGetPaymentReceipt(int64_t chatId, int64_t messageId) {
    Json r = obj("getPaymentReceipt");
    r.set("chat_id", Json::makeInt(chatId));
    r.set("message_id", Json::makeInt(messageId));
    return r;
}

}  // namespace telim::premium
