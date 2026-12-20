// Telim — Premium, Stars, boosts, business and paid-content logic
// (batch 13).
//
// Behaviour reference: tdesktop `settings/settings_premium`,
// `settings/settings_credits`, `boxes/gift_premium_box`,
// `info/channel_statistics/boosts`, `settings/business/*`,
// `history/view/reactions/history_view_reactions_paid` — behaviour only
// (tdesktop is GPLv3, no code copied).
//
// This file is the pure part: parsed models, TDLib request builders,
// formatting (Star amounts, opening hours, boost progress) and the
// external-browser hand-off URLs. It depends on json.h only, so the
// premium_stars ctest suite links it without CUI. The dialogs live in
// premium_view.cpp (namespace telim::premium as well).
//
// Purchases are NOT made in-app: Premium and Stars purchases open the
// payment link TDLib returns (getInternalLink is_http=true on the
// payment option's InternalLinkType) in the system browser, falling
// back to the public pages below. No webview is involved.
//
// TDLib names verified against td_api.tl (tdlib/td master, 1.8.72):
// getPremiumState :18586, getPremiumFeatures :18571,
// checkPremiumGiftCode :18596, applyPremiumGiftCode :18599,
// giftPremiumWithStars :18607, launchPrepaidGiveaway :18614,
// getGiveawayInfo :18619, getStarPaymentOptions :18622,
// getStarTransactions :18637, getStarSubscriptions :18642,
// editStarSubscription :18653, reuseStarSubscription :18662,
// addPendingPaidMessageReaction :14733,
// commitPendingPaidMessageReactions :14736, getChatBoostStatus :15969,
// getChatBoosts :15987, getChatBoostLink :15977, boostChat :15974,
// getAvailableChatBoostSlots :15966, getChatBoostLevelFeatures :15959,
// get/create/edit/deleteBusinessChatLink :17033-17046,
// get/set/deleteBusinessConnectedBot :17012-17021,
// loadQuickReplyShortcuts :14468, setQuickReplyShortcutName :14473,
// deleteQuickReplyShortcut :14476, loadQuickReplyShortcutMessages
// :14483, addQuickReplyShortcutMessage :14495,
// sendQuickReplyShortcutMessages :14099, getPaymentReceipt :17460,
// getInternalLink :15229.

#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "json.h"

namespace telim::premium {

using Sender = std::function<int64_t(const Json &request)>;

// ---------------------------------------------------------------- Stars
// starAmount (td_api.tl:1395): whole Stars plus nanostars (1e-9).
struct StarAmount {
    int64_t stars = 0;
    int32_t nanostars = 0;
};
StarAmount parseStarAmount(const Json *j);
// "1,250" — thousands grouped with commas.
std::string groupThousands(int64_t value);
// "1 Star" / "1,250 Stars".
std::string formatStars(int64_t stars);
// Amount with up to two fractional digits from nanostars, no unit:
// "12", "12.5", "-0.25". `withSign` adds "+" for positives.
std::string formatStarAmount(const StarAmount &a, bool withSign = false);
// Minor-unit money: "4.99 USD", "500 JPY". XTR (Stars) prints "500 Stars".
std::string formatPrice(int64_t minorAmount, const std::string &currency);
bool isStarsCurrency(const std::string &currency);  // "XTR"

// ---------------------------------------------------------------- hand-off URLs
// Public fallbacks used when TDLib gives no link (and in mock mode).
std::string premiumPageUrl(const std::string &referrer = "");
std::string starsPurchaseUrl();
std::string giftCodeUrl(const std::string &code);
// t.me/giftcode/<code>, telegram.me/giftcode/<code>,
// tg://giftcode?slug=<code>; "" when the url is not a gift-code link.
std::string parseGiftCodeLink(const std::string &url);
// Boost link for a chat: public username -> t.me/boost/<username>,
// else t.me/boost?c=<channel id without -100>.
std::string boostUrl(const std::string &username, int64_t chatId);
// Business chat link slug from "https://t.me/m/<slug>" ("" otherwise).
std::string businessLinkSlug(const std::string &url);
// Only http(s) URLs are handed to the system browser.
bool isHandOffUrl(const std::string &url);

// ---------------------------------------------------------------- Premium
struct PremiumOption {
    int32_t months = 0;
    std::string currency;
    int64_t amount = 0;       // minor units
    int32_t discount = 0;     // percent
    bool isCurrent = false;
    bool isUpgrade = false;
    Json paymentLink;         // InternalLinkType (may be null)
};
struct PremiumStatus {
    bool loaded = false;
    std::string stateText;    // premiumState.state (formatted text)
    std::vector<PremiumOption> options;
};
PremiumStatus parsePremiumState(const Json &j);
// "1 month" / "12 months"; per-month price "4.99 USD/month".
std::string monthsLabel(int32_t months);
std::string perMonthPrice(const PremiumOption &o);

struct PremiumFeature {
    std::string type;  // premiumFeature* @type
    std::string title, description;
};
// Title + one-line description for a premiumFeature* type ("" title for
// unknown types).
PremiumFeature premiumFeatureInfo(const std::string &type);
std::vector<PremiumFeature> parsePremiumFeatures(const Json &j);
// The fixed list shown before getPremiumFeatures answers (and in mock).
std::vector<PremiumFeature> defaultPremiumFeatures();

// premiumGiftCodeInfo (td_api.tl:1566).
struct GiftCodeInfo {
    bool valid = false;
    int64_t creatorId = 0;    // user or chat id of MessageSender
    bool creatorIsChat = false;
    int64_t creationDate = 0;
    bool isFromGiveaway = false;
    int64_t giveawayMessageId = 0;
    int32_t monthCount = 0;
    int32_t dayCount = 0;
    int64_t userId = 0;       // recipient, 0 = anyone may claim
    int64_t useDate = 0;      // 0 = not used yet
};
GiftCodeInfo parseGiftCodeInfo(const Json &j);
enum class GiftCodeState { Unused, UsedByMe, Used, ForSomeoneElse };
GiftCodeState giftCodeState(const GiftCodeInfo &g, int64_t myUserId);
bool giftCodeCanApply(const GiftCodeInfo &g, int64_t myUserId);
std::string giftCodeDuration(const GiftCodeInfo &g);  // "3 months" / "7 days"

// giveawayInfoOngoing / giveawayInfoCompleted (td_api.tl:2905/2916).
struct GiveawayInfo {
    bool valid = false;
    bool completed = false;
    int64_t creationDate = 0;
    std::string status;       // giveawayParticipantStatus* (ongoing)
    std::string disallowedCountry;
    bool isEnded = false;
    int64_t selectionDate = 0;
    bool wasRefunded = false;
    bool isWinner = false;
    int32_t winnerCount = 0;
    int32_t activationCount = 0;
    std::string giftCode;
    int64_t wonStars = 0;
};
GiveawayInfo parseGiveawayInfo(const Json &j);
std::string giveawayStatusText(const GiveawayInfo &g);

// giveawayParameters (td_api.tl:5832).
struct GiveawayParams {
    int64_t boostedChatId = 0;
    std::vector<int64_t> additionalChatIds;
    int32_t selectionDate = 0;
    bool onlyNewMembers = false;
    bool hasPublicWinners = false;
    std::vector<std::string> countryCodes;
    std::string prizeDescription;
};
Json giveawayParamsJson(const GiveawayParams &p);
// "" when valid, else the reason.
std::string validateGiveaway(const GiveawayParams &p, int32_t winners,
                             int64_t now);

// prepaidGiveaway (td_api.tl:8077), listed in chatBoostStatus.
struct PrepaidGiveaway {
    int64_t id = 0;
    int32_t winnerCount = 0;
    int32_t months = 0;       // giveawayPrizePremium
    int64_t stars = 0;        // giveawayPrizeStars
    int32_t boostCount = 0;
    int64_t paymentDate = 0;
};

// ---------------------------------------------------------------- Stars models
struct StarTransaction {
    std::string id;
    StarAmount amount;        // signed: negative = outgoing
    bool isRefund = false;
    int64_t date = 0;
    std::string type;         // starTransactionType* @type
    int64_t peerId = 0;       // user_id / chat_id carried by the type
    std::string productTitle; // productInfo.title / gift / bot title
    bool incoming() const { return amount.stars > 0 || (amount.stars == 0 && amount.nanostars > 0); }
};
struct StarTransactionPage {
    StarAmount balance;
    std::vector<StarTransaction> items;
    std::string nextOffset;
};
StarTransactionPage parseStarTransactions(const Json &j);
// Human title for a transaction type ("Paid reaction", "Premium gift"…).
std::string starTransactionTitle(const StarTransaction &t);
enum class TxFilter { All = 0, Incoming = 1, Outgoing = 2 };
std::vector<StarTransaction> filterTransactions(
    const std::vector<StarTransaction> &all, TxFilter f);

struct StarSubscription {
    std::string id;
    int64_t chatId = 0;
    int64_t expirationDate = 0;
    bool isCanceled = false;
    bool isExpiring = false;
    int32_t period = 0;       // seconds
    int64_t stars = 0;        // per period
    bool isBot = false;
    bool canReuse = false;    // channel subscription that can be re-joined
    bool canceledByBot = false;
    std::string title;        // bot subscription title
    std::string link;         // invite_link / invoice_link
};
struct StarSubscriptionPage {
    StarAmount balance;
    std::vector<StarSubscription> items;
    int64_t requiredStars = 0;
    std::string nextOffset;
};
StarSubscriptionPage parseStarSubscriptions(const Json &j);
// "Renews on <date>" / "Expires on <date>" / "Expired" / "Cancelled".
std::string subscriptionStatusText(const StarSubscription &s, int64_t now);
// "250 Stars / month" (period 2592000 = month).
std::string subscriptionPriceText(const StarSubscription &s);
// Which action the row offers: Cancel / Renew (un-cancel) / Rejoin.
enum class SubAction { None, Cancel, Renew, Rejoin };
SubAction subscriptionAction(const StarSubscription &s, int64_t now);

struct StarOption {
    int64_t stars = 0;
    std::string currency;
    int64_t amount = 0;
    bool isAdditional = false;
};
std::vector<StarOption> parseStarPaymentOptions(const Json &j);

// ---------------------------------------------------------------- paid reactions / media
struct PaidReactor {
    int64_t senderId = 0;
    int64_t stars = 0;
    bool isTop = false, isMe = false, isAnonymous = false;
};
// messageReactions.paid_reactors, top senders first (by Stars).
std::vector<PaidReactor> parsePaidReactors(const Json *reactions);
int64_t paidReactionTotal(const std::vector<PaidReactor> &r);
// Picker presets and limits. Max per message per user (unverified
// server value; the server rejects more with an error we show).
const std::vector<int64_t> &paidReactionPresets();
constexpr int64_t kPaidReactionMax = 10000;
int64_t clampPaidReaction(int64_t stars);
// "" when sendable; else why not ("Not enough Stars" …).
std::string paidReactionError(int64_t stars, int64_t balance);

// ---------------------------------------------------------------- boosts
struct BoostStatus {
    bool loaded = false;
    std::string url;
    std::vector<int32_t> appliedSlots;
    int32_t level = 0;
    int32_t giftCodeBoosts = 0;
    int32_t boostCount = 0;
    int32_t currentLevelBoosts = 0;
    int32_t nextLevelBoosts = 0;   // 0 = max level
    int32_t premiumMembers = 0;
    double premiumPercent = 0;
    std::vector<PrepaidGiveaway> prepaid;
};
BoostStatus parseBoostStatus(const Json &j);
// 0..1 progress within the current level; 1 at max level.
float boostProgress(const BoostStatus &s);
int32_t boostsToNextLevel(const BoostStatus &s);

struct ChatBoost {
    std::string id;
    int32_t count = 0;
    std::string source;     // "premium" | "giftCode" | "giveaway"
    int64_t userId = 0;
    std::string giftCode;
    int64_t stars = 0;
    bool isUnclaimed = false;
    int64_t startDate = 0, expirationDate = 0;
};
struct BoostList {
    int32_t total = 0;
    std::vector<ChatBoost> items;
    std::string nextOffset;
};
BoostList parseChatBoosts(const Json &j);

struct BoostSlot {
    int32_t id = 0;
    int64_t boostedChatId = 0;
    int64_t expirationDate = 0;
    int64_t cooldownUntil = 0;
};
std::vector<BoostSlot> parseBoostSlots(const Json &j);
// The slots to use for boostChat: a free slot first, else the one whose
// boost expires soonest and is not on cooldown and not already this chat.
std::vector<int32_t> pickBoostSlots(const std::vector<BoostSlot> &slots,
                                    int64_t chatId, int64_t now);

// chatBoostLevelFeatures (td_api.tl:8035) as display lines.
std::vector<std::string> parseLevelFeatures(const Json &j);

// ---------------------------------------------------------------- business
struct BusinessChatLink {
    std::string link, title, text;
    int32_t views = 0;
};
std::vector<BusinessChatLink> parseBusinessChatLinks(const Json &j);
BusinessChatLink parseBusinessChatLink(const Json &j);

struct ConnectedBot {
    bool present = false;
    int64_t botUserId = 0;
    bool canReply = false;
    bool allChats = true;   // recipients cover every private chat
};
ConnectedBot parseConnectedBot(const Json &j);

struct QuickReply {
    int32_t id = 0;
    std::string name;
    std::string firstText;
    int32_t messageCount = 0;
};
QuickReply parseQuickReply(const Json &shortcut);
// 1..32 chars of [A-Za-z0-9_]; "" when valid.
std::string validateShortcutName(const std::string &name);
// "/" completion in the composer: shortcuts whose name starts with the
// text after the slash (case-insensitive). Empty when `text` does not
// start with "/" or contains a space.
std::vector<QuickReply> matchQuickReplies(const std::vector<QuickReply> &all,
                                          const std::string &text);

// businessOpeningHours (td_api.tl:1084). Interval minutes count from
// Monday 00:00 of the week (0 .. 7*24*60, may wrap past the end).
struct OpeningInterval {
    int32_t start = 0, end = 0;
};
struct OpeningHours {
    std::string timeZone;
    std::vector<OpeningInterval> intervals;
};
OpeningHours parseOpeningHours(const Json *j);
// One line per day, Monday first: "Mon 09:00–18:00", "Sat Closed",
// "Sun Open 24 hours".
std::vector<std::string> formatOpeningHours(const OpeningHours &h);
bool isOpenAt(const OpeningHours &h, int32_t minuteOfWeek);
// Minute of the week (Monday 00:00 = 0) for a unix time shifted by a
// UTC offset in seconds.
int32_t minuteOfWeek(int64_t unixTime, int32_t utcOffsetSeconds);

// ---------------------------------------------------------------- invoices
struct InvoiceMessage {
    bool valid = false;
    std::string title, description;
    std::string currency;
    int64_t totalAmount = 0;
    bool isTest = false;
    bool needShipping = false;
    int64_t receiptMessageId = 0;  // non-zero once paid
    bool hasPaidMedia = false;
};
InvoiceMessage parseInvoiceMessage(const Json &content);
struct PaidMediaMessage {
    bool valid = false;
    int64_t stars = 0;
    int32_t count = 0;
    bool locked = true;      // all media are previews
    std::string caption;
};
PaidMediaMessage parsePaidMedia(const Json &content);

// ---------------------------------------------------------------- requests
Json reqGetPremiumState();
Json reqGetPremiumFeatures();
Json reqGetInternalLink(const Json &linkType, bool isHttp = true);
Json reqCheckGiftCode(const std::string &code);
Json reqApplyGiftCode(const std::string &code);
Json reqGetGiveawayInfo(int64_t chatId, int64_t messageId);
Json reqLaunchPrepaidGiveaway(int64_t giveawayId, const GiveawayParams &p,
                              int32_t winners, int64_t stars);
Json reqGiftPremiumWithStars(int64_t userId, int64_t stars, int32_t months,
                             const std::string &text);
Json reqGetPremiumGiftPaymentOptions();
Json reqGetStarTransactions(int64_t ownerUserId, TxFilter f,
                            const std::string &offset, int32_t limit);
Json reqGetStarSubscriptions(bool onlyExpiring, const std::string &offset);
Json reqEditStarSubscription(const std::string &id, bool cancel);
Json reqReuseStarSubscription(const std::string &id);
Json reqGetStarPaymentOptions();
Json reqAddPaidReaction(int64_t chatId, int64_t messageId, int64_t stars,
                        bool anonymous);
Json reqCommitPaidReaction(int64_t chatId, int64_t messageId);
Json reqGetChatBoostStatus(int64_t chatId);
Json reqGetChatBoosts(int64_t chatId, bool onlyGiftCodes,
                      const std::string &offset, int32_t limit);
Json reqGetChatBoostLink(int64_t chatId);
Json reqGetAvailableBoostSlots();
Json reqBoostChat(int64_t chatId, const std::vector<int32_t> &slots);
Json reqGetBoostLevelFeatures(bool isChannel, int32_t level);
Json reqGetBusinessChatLinks();
Json reqCreateBusinessChatLink(const std::string &title,
                               const std::string &text);
Json reqEditBusinessChatLink(const std::string &link,
                             const std::string &title,
                             const std::string &text);
Json reqDeleteBusinessChatLink(const std::string &link);
Json reqGetConnectedBot();
Json reqSetConnectedBot(int64_t botUserId, bool canReply);
Json reqDeleteConnectedBot(int64_t botUserId);
Json reqLoadQuickReplies();
Json reqLoadQuickReplyMessages(int32_t shortcutId);
Json reqRenameQuickReply(int32_t shortcutId, const std::string &name);
Json reqDeleteQuickReply(int32_t shortcutId);
Json reqAddQuickReplyMessage(const std::string &name,
                             const std::string &text);
Json reqSendQuickReply(int64_t chatId, int32_t shortcutId,
                       int32_t sendingId);
// Greeting (inactivity 7..365 days) / away (always or outside hours)
// with a quick-reply shortcut, every private chat as recipients.
Json reqSetGreeting(int32_t shortcutId, int32_t inactivityDays);
Json reqClearGreeting();
Json reqSetAway(int32_t shortcutId, bool outsideHoursOnly, bool offlineOnly);
Json reqClearAway();
Json reqGetPaymentReceipt(int64_t chatId, int64_t messageId);

// Shared helpers.
std::string formatDate(int64_t unixTime);       // "21 Dec 2026"
std::string senderIdOf(const Json *sender, int64_t &id);  // "user"/"chat"

}  // namespace telim::premium
