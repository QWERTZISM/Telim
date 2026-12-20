// Telim — batch 13 dialogs: Premium, gift codes, giveaways, Stars
// (balance, history, subscriptions, buying, gifting), paid reactions,
// paid media, boosts, business (chat links, chatbot, quick replies,
// greeting/away) and invoice messages. Pure logic is in premium.h.
//
// Purchases are external hand-offs: the dialog sets State::handOffUrl
// and the host opens it in the system browser (xdg-open). Invoice
// payment and paid-media unlock go through the existing checkout
// (payments.h): the dialog sets payChatId/payMessageId (or
// receiptMessageId) and the host opens the checkout.

#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include <cui/cui.h>

#include "ui/premium.h"

namespace telim::premium {

enum class Screen {
    None,
    Premium,
    GiftCode,
    Giveaway,
    LaunchGiveaway,
    GiftPremium,
    Stars,
    Subscriptions,
    BuyStars,
    PaidReaction,
    PaidMedia,
    Boosts,
    BusinessLinks,
    BusinessBot,
    QuickReplies,
    Greeting,
    Away,
    Invoice,
};

enum class Req {
    PremiumState, Features, InternalLink, CheckCode, ApplyCode, Giveaway,
    Launch, GiftStars, GiftOptions, Tx, Subs, EditSub, ReuseSub, StarOptions,
    AddPaid, CommitPaid, BoostStatus, Boosts, BoostLink, Slots, BoostChat,
    LevelFeatures, Links, CreateLink, EditLink, DeleteLink, Bot, SetBot,
    DeleteBot, LoadQR, RenameQR, DeleteQR, AddQR, Greeting, Away,
};

struct GiftOption {
    int32_t months = 0;
    int64_t stars = 0;
};

struct State {
    bool open = false;
    Screen screen = Screen::None;
    bool mock = false;
    int64_t myUserId = 0;
    bool isPremium = false;
    // Premium
    PremiumStatus premium;
    std::vector<PremiumFeature> features;
    bool premiumRequested = false;
    // Gift code
    char codeBuf[64] = "";
    GiftCodeInfo code;
    std::string codeChecked;   // the code `code` describes
    std::string codeError;
    bool codeApplied = false;
    // Giveaway (message)
    int64_t chatId = 0, messageId = 0;
    std::string chatTitle;
    GiveawayInfo giveaway;
    std::string giveawayPrize;  // "3 months of Premium" / "5,000 Stars"
    int32_t giveawayWinners = 0;
    // Launch prepaid giveaway (admins)
    PrepaidGiveaway prepaid;
    float launchDays = 7;
    bool launchOnlyNew = false;
    bool launchPublicWinners = true;
    char launchPrize[128] = "";
    bool launched = false;
    // Gift Premium with Stars
    int64_t giftUserId = 0;
    std::string giftUserName;
    std::vector<GiftOption> giftOptions;
    int giftChoice = 0;
    char giftText[256] = "";
    bool gifted = false;
    // Stars
    StarAmount balance;
    std::vector<StarTransaction> tx;
    int txFilter = 0;  // TxFilter
    std::string txOffset;
    bool txRequested = false;
    std::vector<StarSubscription> subs;
    bool subsRequested = false;
    std::vector<StarOption> starOptions;
    int64_t neededStars = 0;  // shown on Buy Stars when a spend fell short
    // Paid reaction
    int64_t prStars = 50;
    float prSlider = 50;
    bool prAnonymous = false;
    std::vector<PaidReactor> reactors;
    std::map<int64_t, std::string> names;  // sender id -> display name
    bool prSent = false;
    // Paid media / invoice
    PaidMediaMessage paidMedia;
    InvoiceMessage invoice;
    // Boosts
    int64_t boostChatId = 0;
    bool boostIsChannel = true;
    std::string boostUsername;
    bool canManageBoosts = false;
    BoostStatus boost;
    BoostList boosts;
    std::vector<std::string> levelFeatures;
    std::vector<BoostSlot> slots;
    int boostTab = 0;  // 0 overview, 1 boosters, 2 gift codes
    bool boosted = false;
    // Business
    std::vector<BusinessChatLink> links;
    int editingLink = -2;  // -2 none, -1 new, else index
    char linkTitle[64] = "";
    char linkText[512] = "";
    ConnectedBot bot;
    char botBuf[64] = "";
    bool botCanReply = true;
    std::vector<QuickReply> quickReplies;
    int editingQR = -2;
    char qrName[40] = "";
    char qrText[512] = "";
    std::string qrError;
    bool greetingOn = false;
    float greetingDays = 7;
    int greetingShortcut = 0;  // index into quickReplies
    bool awayOn = false;
    bool awayOutsideHours = true;
    bool awayOfflineOnly = true;
    int awayShortcut = 0;
    // Requests in flight: @extra -> kind.
    std::map<int64_t, Req> pending;
    // Host hand-offs (consumed and cleared by main.cpp).
    std::string toast;
    std::string handOffUrl;
    int64_t payChatId = 0, payMessageId = 0;   // open checkout
    int64_t receiptChatId = 0, receiptMessageId = 0;
    std::string sendText;  // a quick reply picked for the composer
};

// Mock data (TELIM_ENABLE_TDLIB=OFF / mock sessions).
void seedMock(State &s);

void openScreen(State &s, Screen screen, bool mock, const Sender &send);
void openGiftCode(State &s, const std::string &code, bool mock,
                  const Sender &send);
void openGiveaway(State &s, int64_t chatId, int64_t messageId,
                  const std::string &chatTitle, const std::string &prize,
                  int32_t winners, bool mock, const Sender &send);
void openPaidReaction(State &s, int64_t chatId, int64_t messageId,
                      const std::string &chatTitle,
                      const std::vector<PaidReactor> &reactors, bool mock,
                      const Sender &send);
void openPaidMedia(State &s, int64_t chatId, int64_t messageId,
                   const PaidMediaMessage &m, bool mock);
void openInvoice(State &s, int64_t chatId, int64_t messageId,
                 const InvoiceMessage &m, bool mock);
void openBoosts(State &s, int64_t chatId, const std::string &title,
                bool isChannel, const std::string &username, bool canManage,
                bool mock, const Sender &send);
void openGiftPremium(State &s, int64_t userId, const std::string &name,
                     bool mock, const Sender &send);

// TDLib answers matched by @extra (consumed) and updateOwnedStarCount /
// quick-reply updates (observed). Returns true when consumed.
bool applyFrame(State &s, const Json &frame);

// Other screens (Settings) ask for a dialog; the host takes the request
// on its next frame.
void requestScreen(Screen screen);
Screen takeRequestedScreen();

// Per-frame dialog host. Returns true while a dialog is shown.
bool draw(cui_ctx *ui, State &s, const Sender &send, bool mock);

// TELIM_DEBUG_PREMIUM=<premium|giftcode|giveaway|stars|subscriptions|
// paidreaction|paidmedia|boosts|business|quickreplies|invoice|receipt>.
// Returns false for an unknown value. "receipt" sets receiptMessageId.
bool openDebug(State &s, const std::string &value, const Sender &send);

}  // namespace telim::premium
