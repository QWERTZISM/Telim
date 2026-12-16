// Telim — Boxes group C implementation. See boxes_c.h for the behaviour
// reference, the TDLib verification register, and the mock-mode rules.
// Fresh code only; tdesktop is a behaviour reference (GPLv3).

#include "boxes_c.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>

#include <sys/stat.h>

namespace telim::boxes_c {
namespace {

Json req(const char *type) {
    Json j = Json::makeObj();
    j.set("@type", Json::makeStr(type));
    return j;
}

Json formattedText(const std::string &text) {
    Json j = req("formattedText");
    j.set("text", Json::makeStr(text));
    j.set("entities", Json::makeArr());
    return j;
}

Json int64Array(const std::vector<int64_t> &values) {
    Json a = Json::makeArr();
    for (int64_t v : values) a.push(Json::makeInt(v));
    return a;
}

Json int32Array(const std::vector<int32_t> &values) {
    Json a = Json::makeArr();
    for (int32_t v : values) a.push(Json::makeInt(v));
    return a;
}

Json inputFileLocal(const std::string &path) {
    Json j = req("inputFileLocal");
    j.set("path", Json::makeStr(path));
    return j;
}

Json messageSenderUser(int64_t userId) {
    Json j = req("messageSenderUser");
    j.set("user_id", Json::makeInt(userId));
    return j;
}

std::string jsonStr(const Json &o, const char *key) {
    const Json *v = o.find(key);
    return v ? v->asString() : std::string();
}
int64_t jsonInt(const Json &o, const char *key, int64_t fallback = 0) {
    const Json *v = o.find(key);
    return v ? v->asInt(fallback) : fallback;
}
bool jsonBool(const Json &o, const char *key) {
    const Json *v = o.find(key);
    return v ? v->asBool(false) : false;
}

// --- CUI helpers (same shapes as src/ui/calls.cpp) -----------------------
void text(cui_ctx *ui, const std::string &s) {
    cui_text_opts o{};
    cui_text_ex(ui, s.c_str(), &o);
}
void note(cui_ctx *ui, const char *s) { cui_muted(ui, s); }

bool fullButton(cui_ctx *ui, const char *label, bool primary = false,
                bool disabled = false) {
    cui_button_opts o{};
    o.full_width = true;
    o.variant = primary ? CUI_BUTTON_PRIMARY : CUI_BUTTON_DEFAULT;
    o.disabled = disabled;
    return cui_button_ex(ui, label, &o);
}
bool dangerButton(cui_ctx *ui, const char *label, bool disabled = false) {
    cui_button_opts o{};
    o.full_width = true;
    o.variant = CUI_BUTTON_DANGER;
    o.disabled = disabled;
    return cui_button_ex(ui, label, &o);
}
void inputRow(cui_ctx *ui, const char *id, char *buf, size_t cap,
              const char *label, const char *placeholder) {
    cui_input_opts o{};
    o.label = label;
    o.placeholder = placeholder;
    (void)cui_input_ex(ui, id, buf, cap, &o);
}

bool dialogBegin(cui_ctx *ui, const char *title, bool &open, int width) {
    cui_dialog_opts dopts{};
    dopts.width = width;
    if (!cui_dialog_begin(ui, title, &open, &dopts)) return false;
    return true;
}

}  // namespace

// ---------------------------------------------------------------- builders
Json buildStoryPrivacySettingsJson(const std::string &kind,
                                   const std::vector<int64_t> &userIds) {
    Json j;
    if (kind == "contacts") {
        j = req("storyPrivacySettingsContacts");
        j.set("except_user_ids", int64Array(userIds));
    } else if (kind == "closeFriends") {
        j = req("storyPrivacySettingsCloseFriends");
    } else if (kind == "selected") {
        j = req("storyPrivacySettingsSelectedUsers");
        j.set("user_ids", int64Array(userIds));
    } else {  // "everyone" (default)
        j = req("storyPrivacySettingsEveryone");
        j.set("except_user_ids", int64Array(userIds));
    }
    return j;
}

Json buildSetStoryPrivacySettingsRequest(int32_t storyId, const Json &privacy) {
    Json r = req("setStoryPrivacySettings");
    r.set("story_id", Json::makeInt(storyId));
    r.set("privacy_settings", privacy);
    return r;
}

Json buildSetCloseFriendsRequest(const std::vector<int64_t> &userIds) {
    Json r = req("setCloseFriends");
    r.set("user_ids", int64Array(userIds));
    return r;
}

Json buildCreateStoryAlbumRequest(int64_t chatId, const std::string &name,
                                  const std::vector<int32_t> &storyIds) {
    Json r = req("createStoryAlbum");
    r.set("story_poster_chat_id", Json::makeInt(chatId));
    r.set("name", Json::makeStr(name));
    r.set("story_ids", int32Array(storyIds));
    return r;
}

Json buildSetDefaultReactionTypeRequest(const std::string &emoji) {
    Json r = req("setDefaultReactionType");
    if (emoji.empty()) {
        r.set("reaction_type", Json());  // null clears the default
    } else {
        Json t = req("reactionTypeEmoji");
        t.set("emoji", Json::makeStr(emoji));
        r.set("reaction_type", t);
    }
    return r;
}

Json buildReactionNotificationSettingsJson(const std::string &messageSource,
                                           const std::string &storySource,
                                           const std::string &pollSource,
                                           int64_t soundId, bool showPreview) {
    Json s = req("reactionNotificationSettings");
    s.set("message_reaction_source",
          req(reactionNotificationSourceType(messageSource).c_str()));
    s.set("story_reaction_source",
          req(reactionNotificationSourceType(storySource).c_str()));
    s.set("poll_vote_source",
          req(reactionNotificationSourceType(pollSource).c_str()));
    s.set("sound_id", Json::makeInt(soundId));
    s.set("show_preview", Json::makeBool(showPreview));
    return s;
}

Json buildGetMessageAvailableReactionsRequest(int64_t chatId, int64_t messageId,
                                              int32_t rowSize) {
    Json r = req("getMessageAvailableReactions");
    r.set("chat_id", Json::makeInt(chatId));
    r.set("message_id", Json::makeInt(messageId));
    r.set("row_size", Json::makeInt(rowSize));
    return r;
}

Json buildGetAvailableGiftsRequest() { return req("getAvailableGifts"); }

Json buildCanSendGiftRequest(int64_t giftId) {
    Json r = req("canSendGift");
    r.set("gift_id", Json::makeInt(giftId));
    return r;
}

Json buildSendGiftRequest(int64_t giftId, int64_t ownerId,
                          const std::string &text, bool isPrivate,
                          bool payForUpgrade) {
    Json r = req("sendGift");
    r.set("gift_id", Json::makeInt(giftId));
    r.set("owner_id", messageSenderUser(ownerId));
    r.set("text", formattedText(text));
    r.set("is_private", Json::makeBool(isPrivate));
    r.set("pay_for_upgrade", Json::makeBool(payForUpgrade));
    return r;
}

Json buildTransferGiftRequest(const std::string &receivedGiftId,
                              int64_t newOwnerId, int64_t starCount) {
    Json r = req("transferGift");
    r.set("business_connection_id", Json::makeStr(""));
    r.set("received_gift_id", Json::makeStr(receivedGiftId));
    r.set("new_owner_id", messageSenderUser(newOwnerId));
    r.set("star_count", Json::makeInt(starCount));
    return r;
}

Json buildUploadStickerFileRequest(int64_t userId, const std::string &format,
                                   const std::string &localPath) {
    Json r = req("uploadStickerFile");
    r.set("user_id", Json::makeInt(userId));
    r.set("sticker_format", req(stickerFormatType(format).c_str()));
    r.set("sticker", inputFileLocal(localPath));
    return r;
}

Json buildNewStickerJson(const std::string &localPath,
                         const std::string &format, const std::string &emojis) {
    Json j = req("newSticker");
    j.set("sticker", inputFileLocal(localPath));
    j.set("format", req(stickerFormatType(format).c_str()));
    j.set("emojis", Json::makeStr(emojis));
    j.set("mask_position", Json());  // null: no mask position
    j.set("keywords", Json::makeArr());
    return j;
}

Json buildCreateNewStickerSetRequest(int64_t userId, const std::string &title,
                                     const std::string &name,
                                     const std::string &stickerType,
                                     bool needsRepainting,
                                     const std::vector<Json> &stickers) {
    Json r = req("createNewStickerSet");
    r.set("user_id", Json::makeInt(userId));
    r.set("title", Json::makeStr(title));
    r.set("name", Json::makeStr(name));
    r.set("sticker_type", req(stickerType.c_str()));
    r.set("needs_repainting", Json::makeBool(needsRepainting));
    Json a = Json::makeArr();
    for (const Json &s : stickers) a.push(s);
    r.set("stickers", a);
    r.set("source", Json::makeStr(""));
    return r;
}

Json buildAddStickerToSetRequest(int64_t userId, const std::string &name,
                                 const Json &sticker) {
    Json r = req("addStickerToSet");
    r.set("user_id", Json::makeInt(userId));
    r.set("name", Json::makeStr(name));
    r.set("sticker", sticker);
    return r;
}

Json buildSetStickerSetThumbnailRequest(int64_t userId, const std::string &name,
                                       const std::string &localPath,
                                       const std::string &format) {
    Json r = req("setStickerSetThumbnail");
    r.set("user_id", Json::makeInt(userId));
    r.set("name", Json::makeStr(name));
    r.set("thumbnail", inputFileLocal(localPath));
    r.set("format", req(stickerFormatType(format).c_str()));
    return r;
}

Json buildCanTransferOwnershipRequest() { return req("canTransferOwnership"); }

Json buildTransferChatOwnershipRequest(int64_t chatId, int64_t userId,
                                       const std::string &password) {
    Json r = req("transferChatOwnership");
    r.set("chat_id", Json::makeInt(chatId));
    r.set("user_id", Json::makeInt(userId));
    r.set("password", Json::makeStr(password));
    return r;
}

Json buildGetChatOwnerAfterLeavingRequest(int64_t chatId) {
    Json r = req("getChatOwnerAfterLeaving");
    r.set("chat_id", Json::makeInt(chatId));
    return r;
}

Json buildGetGiftAuctionStateRequest(const std::string &auctionId) {
    Json r = req("getGiftAuctionState");
    r.set("auction_id", Json::makeStr(auctionId));
    return r;
}

Json buildPlaceGiftAuctionBidRequest(int64_t giftId, int64_t starCount,
                                     int64_t userId,
                                     const std::string &text,
                                     bool isPrivate) {
    Json r = req("placeGiftAuctionBid");
    r.set("gift_id", Json::makeInt(giftId));
    r.set("star_count", Json::makeInt(starCount));
    r.set("user_id", Json::makeInt(userId));
    r.set("text", formattedText(text));
    r.set("is_private", Json::makeBool(isPrivate));
    return r;
}

Json buildGetGiftsForCraftingRequest(int64_t regularGiftId,
                                     const std::string &offset,
                                     int32_t limit) {
    Json r = req("getGiftsForCrafting");
    r.set("regular_gift_id", Json::makeInt(regularGiftId));
    r.set("offset", Json::makeStr(offset));
    r.set("limit", Json::makeInt(limit));
    return r;
}

Json buildCraftGiftRequest(
    const std::vector<std::string> &receivedGiftIds) {
    Json r = req("craftGift");
    Json ids = Json::makeArr();
    for (const std::string &id : receivedGiftIds)
        ids.push(Json::makeStr(id));
    r.set("received_gift_ids", ids);
    return r;
}

namespace {
Json messageSender(int64_t ownerId, bool ownerIsChat) {
    Json j = req(ownerIsChat ? "messageSenderChat" : "messageSenderUser");
    j.set(ownerIsChat ? "chat_id" : "user_id", Json::makeInt(ownerId));
    return j;
}
}  // namespace

Json buildGetReceivedGiftsRequest(int64_t ownerId, bool ownerIsChat,
                                  int32_t collectionId, bool excludeUnsaved,
                                  const std::string &offset, int32_t limit) {
    Json r = req("getReceivedGifts");
    r.set("business_connection_id", Json::makeStr(""));
    r.set("owner_id", messageSender(ownerId, ownerIsChat));
    r.set("collection_id", Json::makeInt(collectionId));
    r.set("exclude_unsaved", Json::makeBool(excludeUnsaved));
    r.set("exclude_saved", Json::makeBool(false));
    r.set("exclude_unlimited", Json::makeBool(false));
    r.set("exclude_upgradable", Json::makeBool(false));
    r.set("exclude_non_upgradable", Json::makeBool(false));
    r.set("exclude_upgraded", Json::makeBool(false));
    r.set("exclude_without_colors", Json::makeBool(false));
    r.set("exclude_hosted", Json::makeBool(false));
    r.set("sort_by_price", Json::makeBool(false));
    r.set("offset", Json::makeStr(offset));
    r.set("limit", Json::makeInt(limit));
    return r;
}

Json buildGetGiftCollectionsRequest(int64_t ownerId, bool ownerIsChat) {
    Json r = req("getGiftCollections");
    r.set("owner_id", messageSender(ownerId, ownerIsChat));
    return r;
}

// ---------------------------------------------------------------- stories
std::string StoryPrivacy::label() const {
    switch (kind) {
        case StoryPrivacyKind::Everyone: return "Everyone";
        case StoryPrivacyKind::Contacts: return "My contacts";
        case StoryPrivacyKind::CloseFriends: return "Close friends";
        case StoryPrivacyKind::SelectedUsers: return "Selected users";
    }
    return "Everyone";
}

bool storyCaptionTooLong(const std::string &caption) {
    return (int)caption.size() > kStoryCaptionMaxChars;
}

bool isValidStoryPeriod(int hours) {
    for (int h : kStoryPeriodHours)
        if (h == hours) return true;
    return false;
}

int storyPeriodIndex(int hours) {
    for (int i = 0; i < 4; i++)
        if (kStoryPeriodHours[i] == hours) return i;
    return 2;  // 24 h default
}

std::string validateStoryDraft(const StoryDraft &d) {
    if (d.mediaKind != "photo" && d.mediaKind != "video")
        return "Pick a photo or a video for the story.";
    if (d.mediaPath.empty()) return "No story media chosen yet.";
    if (storyCaptionTooLong(d.caption)) return "Caption is too long.";
    if (!isValidStoryPeriod(d.activePeriodHours))
        return "Story period must be 6, 12, 24 or 48 hours.";
    return "";
}

// ---------------------------------------------------- draft persistence
std::string defaultStoryDraftsPath(const std::string &accountId) {
    const char *home = std::getenv("HOME");
    std::string base = home ? home : "";
    std::string id;
    for (char c : accountId) {
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == '-' || c == '_';
        id += ok ? c : '_';
    }
    if (id.empty()) id = "default";
    return base + "/.config/telim/story-drafts-" + id + ".json";
}

namespace {
const char *privacyKindName(StoryPrivacyKind k) {
    switch (k) {
        case StoryPrivacyKind::Contacts: return "contacts";
        case StoryPrivacyKind::CloseFriends: return "closeFriends";
        case StoryPrivacyKind::SelectedUsers: return "selected";
        case StoryPrivacyKind::Everyone: return "everyone";
    }
    return "everyone";
}
bool privacyKindFromName(const std::string &name, StoryPrivacyKind &out) {
    if (name == "everyone") out = StoryPrivacyKind::Everyone;
    else if (name == "contacts") out = StoryPrivacyKind::Contacts;
    else if (name == "closeFriends") out = StoryPrivacyKind::CloseFriends;
    else if (name == "selected") out = StoryPrivacyKind::SelectedUsers;
    else return false;
    return true;
}
}  // namespace

Json storyDraftsToJson(const std::vector<StoryDraft> &drafts) {
    Json root = Json::makeObj();
    root.set("version", Json::makeInt(1));
    Json arr = Json::makeArr();
    for (const StoryDraft &d : drafts) {
        Json j = Json::makeObj();
        j.set("id", Json::makeInt(d.id));
        j.set("media_kind", Json::makeStr(d.mediaKind));
        j.set("media_path", Json::makeStr(d.mediaPath));
        j.set("caption", Json::makeStr(d.caption));
        j.set("privacy", Json::makeStr(privacyKindName(d.privacy.kind)));
        j.set("except_user_ids", int64Array(d.privacy.exceptUserIds));
        j.set("user_ids", int64Array(d.privacy.userIds));
        j.set("active_period_hours", Json::makeInt(d.activePeriodHours));
        j.set("protect_content", Json::makeBool(d.protectContent));
        j.set("is_posted_to_chat_page",
              Json::makeBool(d.isPostedToChatPage));
        arr.push(j);
    }
    root.set("drafts", arr);
    return root;
}

bool storyDraftsFromJson(const Json &root, std::vector<StoryDraft> &out,
                         std::string &error) {
    out.clear();
    if (!root.isObject()) {
        error = "Story drafts file is corrupt (not an object).";
        return false;
    }
    const Json *arr = root.find("drafts");
    if (!arr || !arr->isArray()) {
        error = "Story drafts file is corrupt (no drafts list).";
        return false;
    }
    std::vector<StoryDraft> parsed;
    for (const Json &j : arr->arr) {
        if (!j.isObject()) {
            error = "Story drafts file is corrupt (bad draft entry).";
            out.clear();
            return false;
        }
        StoryDraft d;
        d.id = (int)jsonInt(j, "id");
        d.mediaKind = jsonStr(j, "media_kind");
        d.mediaPath = jsonStr(j, "media_path");
        d.caption = jsonStr(j, "caption");
        if (!privacyKindFromName(jsonStr(j, "privacy"), d.privacy.kind)) {
            error = "Story drafts file is corrupt (bad privacy).";
            out.clear();
            return false;
        }
        auto readIds = [&j](const char *key, std::vector<int64_t> &dst) {
            const Json *a = j.find(key);
            if (a && a->isArray())
                for (const Json &v : a->arr) dst.push_back(v.asInt());
        };
        readIds("except_user_ids", d.privacy.exceptUserIds);
        readIds("user_ids", d.privacy.userIds);
        d.activePeriodHours = (int)jsonInt(j, "active_period_hours", 24);
        d.protectContent = jsonBool(j, "protect_content");
        d.isPostedToChatPage = jsonBool(j, "is_posted_to_chat_page");
        std::string err = validateStoryDraft(d);
        if (!err.empty()) {
            error = "Story drafts file is corrupt (" + err + ")";
            out.clear();
            return false;
        }
        parsed.push_back(d);
    }
    out = parsed;
    error.clear();
    return true;
}

bool saveStoryDrafts(const std::string &path,
                     const std::vector<StoryDraft> &drafts,
                     std::string &error) {
    if (path.empty()) {
        error = "No story drafts path configured.";
        return false;
    }
    std::filesystem::path p(path);
    std::error_code ec;
    if (p.has_parent_path())
        std::filesystem::create_directories(p.parent_path(), ec);
    std::string tmp = path + ".tmp";
    {
        std::ofstream out(tmp, std::ios::trunc);
        if (!out) {
            error = "Could not write story drafts file.";
            return false;
        }
        out << storyDraftsToJson(drafts).dump() << "\n";
        out.flush();
        if (!out) {
            error = "Could not write story drafts file.";
            std::filesystem::remove(tmp, ec);
            return false;
        }
    }
    ::chmod(tmp.c_str(), 0600);
    std::filesystem::rename(tmp, p, ec);
    if (ec) {
        error = "Could not replace story drafts file.";
        std::filesystem::remove(tmp, ec);
        return false;
    }
    ::chmod(path.c_str(), 0600);
    error.clear();
    return true;
}

bool loadStoryDrafts(const std::string &path,
                     std::vector<StoryDraft> &out, std::string &error) {
    out.clear();
    std::ifstream in(path);
    if (!in) {  // missing file = no drafts yet, not corruption
        error.clear();
        return true;
    }
    std::string text((std::istreambuf_iterator<char>(in)),
                     std::istreambuf_iterator<char>());
    Json root;
    JsonParser parser(text);
    if (!parser.parse(root)) {
        error = "Story drafts file is corrupt (invalid JSON); "
                "no drafts were loaded.";
        out.clear();
        return false;
    }
    return storyDraftsFromJson(root, out, error);
}

bool deleteStoryDraftsFile(const std::string &path, std::string &error) {
    std::error_code ec;
    std::filesystem::remove(path, ec);
    if (ec) {
        error = "Could not delete story drafts file.";
        return false;
    }
    error.clear();
    return true;
}

// ---------------------------------------------------------------- reactions
std::string reactionNotificationSourceType(const std::string &source) {
    if (source == "contacts") return "reactionNotificationSourceContacts";
    if (source == "all") return "reactionNotificationSourceAll";
    return "reactionNotificationSourceNone";
}

bool isValidReactionSource(const std::string &source) {
    return source == "none" || source == "contacts" || source == "all";
}

QuickToggleResult toggleQuickReaction(QuickReactions &qr, const std::string &emoji,
                                      bool isPaid, bool isCustomEmoji,
                                      bool isPremium) {
    if (emoji.empty()) return QuickToggleResult::NoChange;
    if (isPaid) return QuickToggleResult::RejectedPaid;
    if (isCustomEmoji && !isPremium)
        return QuickToggleResult::RejectedCustomEmoji;
    // Clicking the current favourite promotes the next extra.
    if (qr.favourite == emoji) {
        qr.favourite.clear();
        if (!qr.extras.empty()) {
            qr.favourite = qr.extras.front();
            qr.extras.erase(qr.extras.begin());
            return QuickToggleResult::PromotedToFavourite;
        }
        return QuickToggleResult::Removed;
    }
    // Clicking a selected extra removes it.
    auto it = std::find(qr.extras.begin(), qr.extras.end(), emoji);
    if (it != qr.extras.end()) {
        qr.extras.erase(it);
        return QuickToggleResult::Removed;
    }
    // New reaction: favourite first, then extras; full strip refuses.
    if (qr.favourite.empty()) {
        qr.favourite = emoji;
        return QuickToggleResult::AddedAsFavourite;
    }
    if (qr.total() >= kMaxQuickReactions)
        return QuickToggleResult::RejectedFull;
    qr.extras.push_back(emoji);
    return QuickToggleResult::AddedAsExtra;
}

bool isQuickReactionSelected(const QuickReactions &qr, const std::string &emoji) {
    if (qr.favourite == emoji) return true;
    return std::find(qr.extras.begin(), qr.extras.end(), emoji) != qr.extras.end();
}

// ---------------------------------------------------------------- star gifts
std::string validateSendGift(int64_t giftId, int64_t ownerId,
                             const std::string &text) {
    if (giftId <= 0) return "Pick a gift first.";
    if (ownerId == 0) return "Pick a recipient first.";
    if ((int)text.size() > kGiftTextMaxChars)
        return "Gift message is too long.";
    return "";
}

std::vector<GiftOption> parseAvailableGifts(const Json &availableGifts) {
    std::vector<GiftOption> out;
    const Json *gifts = availableGifts.find("gifts");
    if (!gifts || !gifts->isArray()) return out;
    for (const Json &entry : gifts->arr) {
        const Json *gift = entry.find("gift");
        if (!gift) continue;
        GiftOption o;
        o.id = jsonInt(*gift, "id");
        o.starCount = jsonInt(*gift, "star_count");
        const Json *limits = gift->find("overall_limits");
        if (limits && limits->isObject()) {
            // A limited gift carries overall purchase limits; remaining
            // 0 with a total > 0 means sold out.
            int32_t total = (int32_t)jsonInt(*limits, "total_count");
            o.remainingCount = (int32_t)jsonInt(*limits, "remaining_count");
            o.isLimited = total > 0;
        }
        o.resaleCount = (int32_t)jsonInt(entry, "resale_count");
        // Title comes from the gift's sticker alt text in real data;
        // the AvailableGifts entry carries a plain title field.
        o.name = jsonStr(entry, "title");
        if (o.name.empty()) o.name = "Gift #" + std::to_string(o.id);
        out.push_back(o);
    }
    return out;
}


// ------------------------------------------------- received / saved gifts
ReceivedGiftInfo parseReceivedGift(const Json &rg) {
    ReceivedGiftInfo out;
    if (!rg.isObject()) return out;
    out.receivedGiftId = jsonStr(rg, "received_gift_id");
    out.number = (int32_t)jsonInt(rg, "unique_gift_number");
    out.isPrivate = jsonBool(rg, "is_private");
    out.isSaved = jsonBool(rg, "is_saved");
    out.isPinned = jsonBool(rg, "is_pinned");
    out.canBeUpgraded = jsonBool(rg, "can_be_upgraded");
    out.canBeTransferred = jsonBool(rg, "can_be_transferred");
    out.sellStarCount = jsonInt(rg, "sell_star_count");
    out.transferStarCount = jsonInt(rg, "transfer_star_count");
    out.nextResaleDate = (int32_t)jsonInt(rg, "next_resale_date");
    out.craftDate = (int32_t)jsonInt(rg, "craft_date");
    if (const Json *ids = rg.find("collection_ids"))
        if (ids->isArray())
            for (const Json &v : ids->arr)
                out.collectionIds.push_back((int32_t)v.asInt());
    const Json *sent = rg.find("gift");
    if (!sent || !sent->isObject()) return out;
    const Json *gift = sent->find("gift");
    if (!gift || !gift->isObject()) return out;
    if (sent->tdType() == "sentGiftUpgraded") {
        out.isUpgraded = true;
        out.giftId = jsonInt(*gift, "regular_gift_id");
        out.title = jsonStr(*gift, "title");
        out.name = jsonStr(*gift, "name");
        if (out.number == 0) out.number = (int32_t)jsonInt(*gift, "number");
        out.usesOnChainResale = jsonBool(*gift, "uses_on_chain_resale");
        out.canSendPurchaseOffer = jsonBool(*gift, "can_send_purchase_offer");
        out.minOnChainOfferGramAmount =
            jsonInt(*gift, "min_on_chain_purchase_offer_gram_amount");
        out.ownerAddress = jsonStr(*gift, "owner_address");
        out.giftAddress = jsonStr(*gift, "gift_address");
        out.craftProbabilityPerMille =
            (int32_t)jsonInt(*gift, "craft_probability_per_mille");
        if (const Json *rp = gift->find("resale_parameters")) {
            if (rp->isObject()) {
                out.hasResale = true;
                out.resaleStarCount = jsonInt(*rp, "star_count");
                out.resaleGramCentCount = jsonInt(*rp, "gram_cent_count");
                out.resaleGramAmount = jsonInt(*rp, "gram_amount");
                out.resaleGramOnly = jsonBool(*rp, "gram_only");
                out.resaleFixedOnChain = jsonBool(*rp, "is_fixed_on_chain");
                out.resaleCanBeManaged = jsonBool(*rp, "can_be_managed");
            }
        }
    } else {
        out.giftId = jsonInt(*gift, "id");
    }
    if (out.title.empty())
        out.title = out.name.empty()
                        ? "Gift #" + std::to_string(out.giftId)
                        : out.name;
    return out;
}

namespace {
ReceivedGiftsPage parseGiftPage(const Json &page) {
    ReceivedGiftsPage out;
    if (!page.isObject()) return out;
    out.totalCount = (int32_t)jsonInt(page, "total_count");
    out.areNotificationsEnabled =
        jsonBool(page, "are_notifications_enabled");
    out.nextOffset = jsonStr(page, "next_offset");
    if (const Json *gifts = page.find("gifts"))
        if (gifts->isArray())
            for (const Json &g : gifts->arr)
                out.gifts.push_back(parseReceivedGift(g));
    return out;
}
}  // namespace

ReceivedGiftsPage parseReceivedGifts(const Json &receivedGifts) {
    return parseGiftPage(receivedGifts);
}

ReceivedGiftsPage parseGiftsForCrafting(const Json &giftsForCrafting) {
    return parseGiftPage(giftsForCrafting);
}

std::vector<GiftCollectionInfo> parseGiftCollections(const Json &collections) {
    std::vector<GiftCollectionInfo> out;
    if (!collections.isObject()) return out;
    const Json *arr = collections.find("collections");
    if (!arr || !arr->isArray()) return out;
    for (const Json &c : arr->arr) {
        GiftCollectionInfo info;
        info.id = (int32_t)jsonInt(c, "id");
        info.name = jsonStr(c, "name");
        info.giftCount = (int32_t)jsonInt(c, "gift_count");
        out.push_back(info);
    }
    return out;
}

std::string giftResaleLabel(const ReceivedGiftInfo &g) {
    if (!g.hasResale) {
        if (g.usesOnChainResale)
            return "On-chain gift; not listed for resale.";
        return "Not listed for resale.";
    }
    std::string s = g.usesOnChainResale ? "On-chain resale: " : "Resale: ";
    if (g.resaleStarCount > 0 && !g.resaleGramOnly)
        s += std::to_string(g.resaleStarCount) + " Stars";
    if (g.resaleGramCentCount > 0) {
        if (g.resaleStarCount > 0 && !g.resaleGramOnly) s += " / ";
        s += std::to_string(g.resaleGramCentCount / 100) + "." +
             (g.resaleGramCentCount % 100 < 10 ? "0" : "") +
             std::to_string(g.resaleGramCentCount % 100) + " TON";
    }
    if (g.resaleFixedOnChain) s += " (fixed on-chain price)";
    if (g.resaleCanBeManaged) s += " — managed by you";
    s += ". Display only — no TON transaction is signed or sent here.";
    return s;
}

// ------------------------------------------------------------ gift auction
GiftAuctionInfo parseGiftAuctionState(const Json &gas) {
    GiftAuctionInfo out;
    if (!gas.isObject() || gas.tdType() != "giftAuctionState") return out;
    out.known = true;
    if (const Json *gift = gas.find("gift")) {
        out.giftId = jsonInt(*gift, "id");
        out.starCount = jsonInt(*gift, "star_count");
        out.giftTitle = "Gift #" + std::to_string(out.giftId);
    }
    const Json *state = gas.find("state");
    if (!state || !state->isObject()) return out;
    out.startDate = (int32_t)jsonInt(*state, "start_date");
    out.endDate = (int32_t)jsonInt(*state, "end_date");
    out.acquiredCount = (int32_t)jsonInt(*state, "acquired_item_count");
    if (state->tdType() == "auctionStateFinished") {
        out.finished = true;
        out.averagePrice = jsonInt(*state, "average_price");
        out.fragmentUrl = jsonStr(*state, "fragment_url");
        return out;
    }
    out.minBid = jsonInt(*state, "min_bid");
    out.currentRound = (int32_t)jsonInt(*state, "current_round_number");
    out.totalRounds = (int32_t)jsonInt(*state, "total_round_count");
    out.distributedCount =
        (int32_t)jsonInt(*state, "distributed_item_count");
    out.leftCount = (int32_t)jsonInt(*state, "left_item_count");
    if (const Json *top = state->find("top_bidder_user_ids"))
        if (top->isArray()) out.topBidderCount = (int)top->arr.size();
    if (const Json *bid = state->find("user_bid")) {
        if (bid->isObject()) {
            out.userBidStars = jsonInt(*bid, "star_count");
            out.nextBidStars = jsonInt(*bid, "next_bid_star_count");
            out.userBidReturned = jsonBool(*bid, "was_returned");
        }
    }
    return out;
}

int64_t giftAuctionMinNextBid(const GiftAuctionInfo &info) {
    if (info.userBidStars > 0 && info.nextBidStars > 0)
        return info.nextBidStars;
    return info.minBid;
}

// ------------------------------------------------------------- gift crafting
CraftResult parseCraftGiftResult(const Json &result) {
    CraftResult out;
    std::string t = result.tdType();
    if (t == "craftGiftResultSuccess") {
        out.kind = CraftResultKind::Success;
        out.receivedGiftId = jsonStr(result, "received_gift_id");
        if (const Json *gift = result.find("gift")) {
            out.giftName = jsonStr(*gift, "name");
            if (out.giftName.empty()) out.giftName = jsonStr(*gift, "title");
            out.giftNumber = (int32_t)jsonInt(*gift, "number");
        }
    } else if (t == "craftGiftResultTooEarly") {
        out.kind = CraftResultKind::TooEarly;
        out.retryAfterSeconds = (int32_t)jsonInt(result, "retry_after");
    } else if (t == "craftGiftResultInvalidGift") {
        out.kind = CraftResultKind::InvalidGift;
    } else if (t == "craftGiftResultFail") {
        out.kind = CraftResultKind::Fail;
    }
    return out;
}

std::string craftResultLabel(const CraftResult &r) {
    switch (r.kind) {
        case CraftResultKind::Success:
            return "Crafted " +
                   (r.giftName.empty() ? std::string("a new gift")
                                       : r.giftName) +
                   (r.giftNumber > 0
                        ? " #" + std::to_string(r.giftNumber)
                        : "") +
                   ".";
        case CraftResultKind::TooEarly:
            return "Too early to craft — retry in " +
                   std::to_string(r.retryAfterSeconds) + " seconds.";
        case CraftResultKind::InvalidGift:
            return "One of the selected gifts cannot be used for crafting.";
        case CraftResultKind::Fail:
            return "Crafting failed; the selected gifts were not crafted.";
        case CraftResultKind::Unknown:
            return "Unknown crafting result.";
    }
    return "Unknown crafting result.";
}

bool craftToggleSelected(std::vector<std::string> &selected,
                         const std::string &receivedGiftId) {
    if (receivedGiftId.empty()) return false;
    auto it = std::find(selected.begin(), selected.end(), receivedGiftId);
    if (it != selected.end()) {
        selected.erase(it);
        return true;
    }
    selected.push_back(receivedGiftId);
    return true;
}

bool craftSelectionValid(const std::vector<std::string> &selected) {
    return selected.size() >= 2;
}

// ------------------------------------------------- on-chain purchase offers
OnChainOfferInfo parseOnChainPurchaseOffer(const Json &content) {
    OnChainOfferInfo out;
    if (!content.isObject() ||
        content.tdType() != "messageUpgradedGiftOnChainPurchaseOffer")
        return out;
    out.known = true;
    out.isBuyer = jsonBool(content, "is_buyer");
    out.gramAmount = jsonInt(content, "gram_amount");
    out.feeBasisPoints = (int32_t)jsonInt(content, "fee_basis_points");
    out.expirationDate = (int32_t)jsonInt(content, "expiration_date");
    out.offerAddress = jsonStr(content, "offer_address");
    if (const Json *gift = content.find("gift"))
        out.giftName = jsonStr(*gift, "name");
    const Json *state = content.find("state");
    if (state && state->isObject()) {
        std::string t = state->tdType();
        if (t == "giftOnChainPurchaseOfferStatePending")
            out.kind = OnChainOfferKind::Pending;
        else if (t == "giftOnChainPurchaseOfferStateSettled")
            out.kind = OnChainOfferKind::Settled;
        else if (t == "giftOnChainPurchaseOfferStateAccepted")
            out.kind = OnChainOfferKind::Accepted;
        else if (t == "giftOnChainPurchaseOfferStateCanceling")
            out.kind = OnChainOfferKind::Canceling;
        else if (t == "giftOnChainPurchaseOfferStateDeclined") {
            out.kind = OnChainOfferKind::Declined;
            out.refundAmount = jsonInt(*state, "refund_amount", -1);
        } else if (t == "giftOnChainPurchaseOfferStateCanceled") {
            out.kind = OnChainOfferKind::Canceled;
            out.refundAmount = jsonInt(*state, "refund_amount", -1);
            out.fineAmount = jsonInt(*state, "fine_amount", -1);
        } else if (t == "giftOnChainPurchaseOfferStateExpired") {
            out.kind = OnChainOfferKind::Expired;
            out.refundAmount = jsonInt(*state, "refund_amount", -1);
        }
    }
    return out;
}

std::string onChainOfferLabel(const OnChainOfferInfo &info) {
    if (!info.known) return "No on-chain offer.";
    std::string state;
    switch (info.kind) {
        case OnChainOfferKind::Pending: state = "pending owner response"; break;
        case OnChainOfferKind::Settled: state = "settled on TON"; break;
        case OnChainOfferKind::Accepted: state = "accepted (in TON wallet)"; break;
        case OnChainOfferKind::Canceling: state = "canceling, refunding"; break;
        case OnChainOfferKind::Declined: state = "declined, refunded"; break;
        case OnChainOfferKind::Canceled: state = "canceled"; break;
        case OnChainOfferKind::Expired: state = "expired, refunded"; break;
        case OnChainOfferKind::Unknown: state = "unknown state"; break;
    }
    std::string s = "On-chain offer" +
                    (info.giftName.empty() ? "" : " for " + info.giftName) +
                    ": " + state + ". Display only — no TON transaction "
                    "is signed or sent here.";
    return s;
}

// ---------------------------------------------------------------- stickers
std::string stickerFormatType(const std::string &format) {
    if (format == "tgs") return "stickerFormatTgs";
    if (format == "webm") return "stickerFormatWebm";
    return "stickerFormatWebp";
}

std::string stickerTypeRegular() { return "stickerTypeRegular"; }
std::string stickerTypeCustomEmoji() { return "stickerTypeCustomEmoji"; }

std::string validateStickerSetName(const std::string &name) {
    if (name.empty()) return "";  // empty = server suggests a name
    if (name.size() > 64) return "Set name must be at most 64 characters.";
    for (char c : name) {
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == '_';
        if (!ok) return "Set name may only use letters, digits and _.";
    }
    return "";
}

std::string validateStickerDraft(const StickerDraft &d) {
    if (d.title.empty()) return "Give the sticker set a title.";
    if (d.title.size() > 64) return "Set title must be at most 64 characters.";
    std::string nameErr = validateStickerSetName(d.name);
    if (!nameErr.empty()) return nameErr;
    if (d.emoji.empty()) return "A sticker needs at least one emoji.";
    if (d.filePath.empty()) return "Choose an image or video file first.";
    if (d.format != "webp" && d.format != "tgs" && d.format != "webm")
        return "Unknown sticker format.";
    return "";
}

// ---------------------------------------------------------------- future owner
std::vector<OwnerCandidate> filterOwnerCandidates(
    const std::vector<OwnerCandidate> &members, int64_t selfUserId) {
    std::vector<OwnerCandidate> admins, regular;
    for (const OwnerCandidate &m : members) {
        if (m.isBot || m.isCreator || m.userId == selfUserId) continue;
        if (m.isSelf) continue;
        if (m.isAdmin) admins.push_back(m);
        else regular.push_back(m);
    }
    admins.insert(admins.end(), regular.begin(), regular.end());
    return admins;
}

CanTransferParsed parseCanTransferOwnership(const Json &result) {
    CanTransferParsed p;
    std::string t = result.tdType();
    if (t == "canTransferOwnershipResultOk") {
        p.result = CanTransferResult::Ok;
    } else if (t == "canTransferOwnershipResultPasswordNeeded") {
        p.result = CanTransferResult::PasswordNeeded;
    } else if (t == "canTransferOwnershipResultPasswordTooFresh") {
        p.result = CanTransferResult::PasswordTooFresh;
        p.retryAfterSeconds = (int32_t)jsonInt(result, "retry_after");
    } else if (t == "canTransferOwnershipResultSessionTooFresh") {
        p.result = CanTransferResult::SessionTooFresh;
        p.retryAfterSeconds = (int32_t)jsonInt(result, "retry_after");
    }
    return p;
}

void ownerTransferBegin(OwnerTransfer &t, int64_t chatId,
                        const std::string &chatTitle, bool isChannel) {
    t.state = OwnerTransferState::Picking;
    t.chatId = chatId;
    t.chatTitle = chatTitle;
    t.isChannel = isChannel;
    t.selectedUserId = 0;
    t.selectedUserName.clear();
    t.error.clear();
    t.passwordNeeded = false;
    t.retryAfterSeconds = 0;
}

void ownerTransferSelect(OwnerTransfer &t, int64_t userId,
                         const std::string &userName) {
    t.selectedUserId = userId;
    t.selectedUserName = userName;
    t.state = OwnerTransferState::Confirming;
}

bool ownerTransferCanSubmit(const OwnerTransfer &t, bool passwordProvided) {
    if (t.state != OwnerTransferState::Confirming) return false;
    if (t.selectedUserId == 0) return false;
    if (t.passwordNeeded && !passwordProvided) return false;
    return true;
}

void ownerTransferSubmit(OwnerTransfer &t) {
    if (t.state == OwnerTransferState::Confirming)
        t.state = OwnerTransferState::Submitting;
}

void ownerTransferFinish(OwnerTransfer &t, bool ok, const std::string &error) {
    if (t.state != OwnerTransferState::Submitting) return;
    if (ok) {
        t.state = OwnerTransferState::Done;
        t.error.clear();
    } else {
        t.state = OwnerTransferState::Failed;
        t.error = error;
    }
}

// ---------------------------------------------------------------- mock seeds
void seedMockStoryDrafts(StoryDraftBoxState &st) {
    st.open = true;
    st.drafts.clear();
    StoryDraft a;
    a.id = 1; a.mediaKind = "photo"; a.mediaPath = "/tmp/shot-photo.jpg";
    a.caption = "Morning walk";
    a.privacy.kind = StoryPrivacyKind::Everyone;
    a.activePeriodHours = 24;
    StoryDraft b;
    b.id = 2; b.mediaKind = "video"; b.mediaPath = "/tmp/shot-video.mp4";
    b.caption = "";
    b.privacy.kind = StoryPrivacyKind::CloseFriends;
    b.activePeriodHours = 12;
    st.drafts.push_back(a);
    st.drafts.push_back(b);
    st.selected = 0;
    st.editing = a;
    std::strncpy(st.captionBuf, a.caption.c_str(), sizeof st.captionBuf - 1);
    std::strncpy(st.mediaPathBuf, a.mediaPath.c_str(), sizeof st.mediaPathBuf - 1);
    st.privacyIdx = 0;
    st.deleteConfirm = false;
    st.notice = "Mock drafts — saved to the per-account drafts file, never posted here.";
}

void seedMockStoryPrivacy(StoryPrivacyBoxState &st) {
    st.open = true;
    st.privacy.kind = StoryPrivacyKind::Contacts;
    st.privacy.exceptUserIds = {-3};
    st.storyId = 42;
    st.peers.open = false;
    st.peers.title = "Close friends";
    st.peers.selected = {-2};
    st.peers.names = {"Alice"};
    st.notice = "Story #42 — privacy applies to your own story only.";
}

void seedMockReactionsSettings(ReactionsSettingsBoxState &st) {
    st.open = true;
    st.quick.favourite = "❤️";
    st.quick.extras = {"👍", "🔥", "🎉"};
    st.notify.messageSource = "all";
    st.notify.storySource = "contacts";
    st.notify.pollSource = "all";
    st.notify.soundId = 0;
    st.notify.showPreview = true;
    st.isPremium = false;
    // No seed notice: the notice row only appears after an action, so
    // the dialog fits the window with Save + Close visible.
    st.notice.clear();
}

const char *ReactionsSettingsBoxState::kPalette[6] = {
    "❤️", "👍", "🔥", "🎉", "😢", "😡",
};

const char *ReactionsSettingsBoxState::kPaletteNames[6] = {
    "Heart", "Thumbs up", "Fire", "Party", "Sad", "Angry",
};

void seedMockStarGifts(StarGiftBoxState &st) {
    st.open = true;
    st.gifts.clear();
    st.gifts.push_back(GiftOption{101, "Plush Bear", 500, false, 0, 0});
    st.gifts.push_back(GiftOption{102, "Golden Rose", 1500, true, 37, 0});
    st.gifts.push_back(GiftOption{103, "Diamond Ring", 5000, true, 0, 0});
    st.gifts.push_back(GiftOption{104, "Birthday Cake", 250, false, 0, 0});
    st.selected = 0;
    st.recipientName = "Alice";
    st.recipientId = -2;
    st.messageBuf[0] = '\0';
    st.isPrivate = false;
    st.payForUpgrade = false;
    st.catalogueLoaded = true;  // mock catalogue, labelled as such
    st.notice = "Mock catalogue — no gift is sent in mock mode.";
    // Auction mock (labelled): active, round 2/5, own bid returned.
    st.auction = GiftAuctionInfo{};
    st.auction.known = true;
    st.auction.giftId = 102;
    st.auction.giftTitle = "Golden Rose (mock auction)";
    st.auction.starCount = 1500;
    st.auction.minBid = 1600;
    st.auction.currentRound = 2;
    st.auction.totalRounds = 5;
    st.auction.leftCount = 37;
    st.auction.distributedCount = 13;
    st.auction.topBidderCount = 4;
    st.auction.userBidStars = 1550;
    st.auction.nextBidStars = 1600;
    st.auctionLoaded = true;
    std::strncpy(st.auctionIdBuf, "mock-auction-102",
                 sizeof st.auctionIdBuf - 1);
    std::strncpy(st.bidBuf, "1600", sizeof st.bidBuf - 1);
    st.bidConfirm = false;
    // Crafting mock candidates.
    st.craftCandidates.clear();
    for (int i = 0; i < 4; i++) {
        ReceivedGiftInfo g;
        g.receivedGiftId = "mock-recv-" + std::to_string(i + 1);
        g.title = "Plush Bear";
        g.name = "PlushBear-" + std::to_string(100 + i);
        g.giftId = 101;
        g.number = 100 + i;
        g.isUpgraded = true;
        g.isSaved = true;
        g.craftProbabilityPerMille = 120 + i * 30;
        st.craftCandidates.push_back(g);
    }
    st.craftSelected = {"mock-recv-1", "mock-recv-2"};
    st.craftLoaded = true;
    st.craftConfirm = false;
    st.craftResultKnown = false;
    // On-chain mock display state.
    st.onChainGift = ReceivedGiftInfo{};
    st.onChainGift.title = "Diamond Ring";
    st.onChainGift.name = "DiamondRing-7";
    st.onChainGift.number = 7;
    st.onChainGift.isUpgraded = true;
    st.onChainGift.usesOnChainResale = true;
    st.onChainGift.hasResale = true;
    st.onChainGift.resaleGramCentCount = 1250;
    st.onChainGift.resaleGramAmount = 12500000000LL;
    st.onChainGift.resaleGramOnly = true;
    st.onChainGift.resaleFixedOnChain = true;
    st.onChainGift.canSendPurchaseOffer = true;
    st.onChainOffer = OnChainOfferInfo{};
    st.onChainOffer.known = true;
    st.onChainOffer.kind = OnChainOfferKind::Pending;
    st.onChainOffer.isBuyer = true;
    st.onChainOffer.giftName = "DiamondRing-7";
    st.onChainOffer.gramAmount = 11000000000LL;
}

void seedMockStickerCreator(StickerCreatorBoxState &st) {
    st.open = true;
    st.draft = StickerDraft{};
    st.draft.title = "My Stickers";
    st.draft.name = "my_stickers_by_telim";
    st.draft.emoji = "😀";
    st.draft.filePath = "/tmp/shot-photo.jpg";
    st.draft.format = "webp";
    std::strncpy(st.titleBuf, st.draft.title.c_str(), sizeof st.titleBuf - 1);
    std::strncpy(st.nameBuf, st.draft.name.c_str(), sizeof st.nameBuf - 1);
    std::strncpy(st.emojiBuf, st.draft.emoji.c_str(), sizeof st.emojiBuf - 1);
    std::strncpy(st.pathBuf, st.draft.filePath.c_str(), sizeof st.pathBuf - 1);
    st.formatIdx = 0;
    st.targetIdx = 0;
    st.uploadStarted = false;
    st.notice = "Mock draft — no file is uploaded and no set is created here.";
}

void seedMockFutureOwner(FutureOwnerBoxState &st) {
    st.open = true;
    ownerTransferBegin(st.transfer, -4, "Weekend Group", false);
    st.candidates.clear();
    st.candidates.push_back(OwnerCandidate{-2, "Alice", true, false, false, false, "promoted 12 Mar"});
    st.candidates.push_back(OwnerCandidate{-3, "Bob", true, false, false, false, "promoted 2 Apr"});
    st.candidates.push_back(OwnerCandidate{-5, "Carol", false, false, false, false, "joined 9 Jan"});
    st.candidates.push_back(OwnerCandidate{-6, "Dave", false, false, false, false, "joined 21 Feb"});
    st.selectedIdx = -1;
    st.passwordBuf[0] = '\0';
    st.showConfirm = false;
    st.notice = "Mock members — ownership is never transferred in mock mode.";
}

// ---------------------------------------------------------------- draw
namespace {

const char *kPrivacyNames[4] = {"Everyone", "My contacts", "Close friends",
                                "Selected users"};
const char *kNotifyNames[3] = {"Nobody", "Contacts", "Everyone"};
const char *kSourceValues[3] = {"none", "contacts", "all"};

int notifyIdx(const std::string &source) {
    if (source == "contacts") return 1;
    if (source == "all") return 2;
    return 0;
}

void drawStoryDraftBox(cui_ctx *ui, StoryDraftBoxState &st, ApiWrap *api,
                       bool mock) {
    if (!st.open) return;
    bool open = st.open;
    if (!dialogBegin(ui, "Story drafts", open, 460)) return;
    st.open = open;
    if (!open) { cui_dialog_end(ui); return; }
    text(ui, "Unfinished stories — tap one to re-open it, or start a new one.");
    cui_separator(ui);
    for (size_t i = 0; i < st.drafts.size(); i++) {
        const StoryDraft &d = st.drafts[i];
        std::string row = (d.mediaKind == "video" ? "Video" : "Photo");
        row += " — " + d.privacy.label();
        if (!d.caption.empty()) row += " — \"" + d.caption + "\"";
        if (st.selected == (int)i) row = "> " + row;
        if (fullButton(ui, row.c_str())) {
            st.selected = (int)i;
            st.editing = d;
            std::strncpy(st.captionBuf, d.caption.c_str(), sizeof st.captionBuf - 1);
            std::strncpy(st.mediaPathBuf, d.mediaPath.c_str(), sizeof st.mediaPathBuf - 1);
            st.privacyIdx = (int)d.privacy.kind;
        }
    }
    if (st.drafts.empty()) text(ui, "No story drafts yet.");
    cui_separator(ui);
    text(ui, "Compose draft");
    inputRow(ui, "boxes-c-draft-media", st.mediaPathBuf, sizeof st.mediaPathBuf,
             "Media file", "/tmp/photo.jpg");
    inputRow(ui, "boxes-c-draft-caption", st.captionBuf, sizeof st.captionBuf,
             "Caption", "Add a caption…");
    int privacyIdx = st.privacyIdx;
    if (cui_radio_group(ui, "boxes-c-draft-privacy", kPrivacyNames, 4, &privacyIdx))
        st.privacyIdx = privacyIdx;
    text(ui, "Active period");
    const char *kPeriods[4] = {"6h", "12h", "24h", "48h"};
    int periodIdx = storyPeriodIndex(st.editing.activePeriodHours);
    cui_box periodRow{};
    periodRow.dir = CUI_ROW;
    periodRow.gap = 12;
    periodRow.width = CUI_FILL;
    cui_row_begin(ui, &periodRow);
    for (int i = 0; i < 4; i++) {
        if (cui_radio_ex(ui, kPeriods[i], &periodIdx, i, nullptr))
            st.editing.activePeriodHours = kStoryPeriodHours[periodIdx];
    }
    cui_box_end(ui);
    (void)cui_checkbox_ex(ui, "Keep on my page after expiry",
                          &st.editing.isPostedToChatPage, nullptr);
    (void)cui_checkbox_ex(ui, "Protect content (no screenshots / forwards)",
                          &st.editing.protectContent, nullptr);
    if (!st.notice.empty()) note(ui, st.notice.c_str());
    if (fullButton(ui, "Save draft", true)) {
        st.editing.mediaPath = st.mediaPathBuf;
        st.editing.caption = st.captionBuf;
        st.editing.privacy.kind = (StoryPrivacyKind)st.privacyIdx;
        if (st.editing.mediaKind.empty()) {
            std::string p = st.editing.mediaPath;
            st.editing.mediaKind =
                (p.size() >= 4 && p.compare(p.size() - 4, 4, ".mp4") == 0)
                    ? "video"
                    : "photo";
        }
        std::string err = validateStoryDraft(st.editing);
        if (!err.empty()) {
            st.notice = err;
        } else {
            if (st.selected < 0) {
                int maxId = 0;
                for (const StoryDraft &d : st.drafts)
                    if (d.id > maxId) maxId = d.id;
                st.editing.id = maxId + 1;
                st.drafts.push_back(st.editing);
                st.selected = (int)st.drafts.size() - 1;
            } else {
                st.drafts[st.selected] = st.editing;
            }
            if (!st.draftsPath.empty()) {
                std::string saveErr;
                if (saveStoryDrafts(st.draftsPath, st.drafts, saveErr))
                    st.notice = std::string("Draft saved to disk") +
                                (mock ? " (mock) — nothing posted."
                                      : " — nothing posted yet.");
                else
                    st.notice = "Draft kept in memory only: " + saveErr;
            } else {
                st.notice = mock
                    ? "Draft saved locally (mock) — nothing posted."
                    : "Draft saved locally only — nothing posted yet.";
            }
            (void)api;
        }
    }
    if (st.selected >= 0) {
        if (!st.deleteConfirm) {
            if (fullButton(ui, "Delete draft")) st.deleteConfirm = true;
        } else {
            text(ui, "Delete this draft for good?");
            if (dangerButton(ui, "Yes, delete draft")) {
                st.drafts.erase(st.drafts.begin() + st.selected);
                st.selected = -1;
                st.deleteConfirm = false;
                if (!st.draftsPath.empty()) {
                    std::string saveErr;
                    st.notice = saveStoryDrafts(st.draftsPath, st.drafts,
                                                 saveErr)
                                    ? "Draft deleted (saved to disk)."
                                    : "Draft deleted in memory only: " +
                                          saveErr;
                } else {
                    st.notice = "Draft deleted.";
                }
            }
            if (fullButton(ui, "Keep draft")) st.deleteConfirm = false;
        }
    }
    if (fullButton(ui, "Close")) st.open = false;
    cui_dialog_end(ui);
}

void drawStoryPrivacyBox(cui_ctx *ui, StoryPrivacyBoxState &st, ApiWrap *api,
                         bool mock) {
    if (!st.open) return;
    bool open = st.open;
    std::string title = "Story privacy";
    if (st.storyId != 0) title += " — story #" + std::to_string(st.storyId);
    if (!dialogBegin(ui, title.c_str(), open, 440)) return;
    st.open = open;
    if (!open) { cui_dialog_end(ui); return; }
    text(ui, "Who can see this story?");
    int privacyIdx = (int)st.privacy.kind;
    if (cui_radio_group(ui, "boxes-c-privacy-kind", kPrivacyNames, 4, &privacyIdx))
        st.privacy.kind = (StoryPrivacyKind)privacyIdx;
    if (st.privacy.kind == StoryPrivacyKind::Everyone ||
        st.privacy.kind == StoryPrivacyKind::Contacts) {
        text(ui, "Except: 1 user hidden (mock). Use the blocklist to edit.");
        if (fullButton(ui, "Edit blocklist…")) {
            st.peers.open = true;
            st.peers.title = "Story blocklist";
        }
    } else if (st.privacy.kind == StoryPrivacyKind::CloseFriends) {
        text(ui, "Only your close friends can see it.");
        if (fullButton(ui, "Edit close friends…")) {
            st.peers.open = true;
            st.peers.title = "Close friends";
        }
    } else {
        text(ui, "Only the users you pick can see it.");
        if (fullButton(ui, "Choose users…")) {
            st.peers.open = true;
            st.peers.title = "Choose who can see it";
        }
    }
    if (st.peers.open) {
        cui_separator(ui);
        text(ui, st.peers.title + " (mock list)");
        for (size_t i = 0; i < st.peers.names.size(); i++) {
            bool sel = std::find(st.peers.selected.begin(), st.peers.selected.end(),
                                 -(int64_t)(i + 2)) != st.peers.selected.end();
            std::string row = (sel ? "[x] " : "[ ] ") + st.peers.names[i];
            if (fullButton(ui, row.c_str())) {
                int64_t id = -(int64_t)(i + 2);
                auto it = std::find(st.peers.selected.begin(), st.peers.selected.end(), id);
                if (it != st.peers.selected.end()) st.peers.selected.erase(it);
                else st.peers.selected.push_back(id);
                st.peers.dirty = true;
            }
        }
        if (fullButton(ui, "Done", true)) st.peers.open = false;
    }
    if (!st.notice.empty()) note(ui, st.notice.c_str());
    if (fullButton(ui, "Save privacy", true)) {
        if (mock) {
            st.notice = "Privacy saved locally (mock) — setStoryPrivacySettings "
                        "needs a live story and is not sent here.";
        } else if (api && st.storyId != 0) {
            Json privacy = buildStoryPrivacySettingsJson(
                st.privacy.kind == StoryPrivacyKind::Contacts ? "contacts"
                : st.privacy.kind == StoryPrivacyKind::CloseFriends ? "closeFriends"
                : st.privacy.kind == StoryPrivacyKind::SelectedUsers ? "selected"
                : "everyone",
                st.privacy.kind == StoryPrivacyKind::SelectedUsers
                    ? st.privacy.userIds : st.privacy.exceptUserIds);
            (void)api->stories().setStoryPrivacySettings(st.storyId, privacy);
            st.notice = "Privacy update sent.";
        } else {
            st.notice = "Saved for the next story you post.";
        }
    }
    if (fullButton(ui, "Close")) st.open = false;
    cui_dialog_end(ui);
}

void drawReactionsSettingsBox(cui_ctx *ui, ReactionsSettingsBoxState &st,
                              ApiWrap *api, bool mock) {
    if (!st.open) return;
    bool open = st.open;
    if (!dialogBegin(ui, "Reactions settings", open, 460)) return;
    st.open = open;
    if (!open) { cui_dialog_end(ui); return; }
    text(ui, "Tap a reaction to add it to the strip; tap again to remove it.");
    // Strip preview: favourite first, then extras (names, not glyphs —
    // the CUI font has no colour-emoji glyphs).
    std::string strip = "Strip: ";
    auto emojiName = [](const std::string &emoji) -> std::string {
        for (int i = 0; i < 6; i++)
            if (emoji == ReactionsSettingsBoxState::kPalette[i])
                return ReactionsSettingsBoxState::kPaletteNames[i];
        return emoji;
    };
    if (st.quick.favourite.empty() && st.quick.extras.empty())
        strip += "(empty)";
    else {
        if (!st.quick.favourite.empty())
            strip += "[" + emojiName(st.quick.favourite) + "] ";
        for (const std::string &e : st.quick.extras) strip += emojiName(e) + " ";
    }
    text(ui, strip);
    cui_separator(ui);
    for (int i = 0; i < 6; i++) {
        const char *emoji = ReactionsSettingsBoxState::kPalette[i];
        bool sel = isQuickReactionSelected(st.quick, emoji);
        std::string label = (sel ? "[x] " : "[ ] ");
        label += ReactionsSettingsBoxState::kPaletteNames[i];
        if (fullButton(ui, label.c_str())) {
            QuickToggleResult r = toggleQuickReaction(st.quick, emoji, false,
                                                      false, st.isPremium);
            switch (r) {
                case QuickToggleResult::RejectedFull:
                    st.notice = "The quick-reaction strip is full.";
                    break;
                case QuickToggleResult::RejectedPaid:
                    st.notice = "Paid reactions cannot be quick reactions.";
                    break;
                case QuickToggleResult::RejectedCustomEmoji:
                    st.notice = "Custom-emoji reactions need Telegram Premium.";
                    break;
                default: st.notice.clear(); break;
            }
            if (!mock && api && !st.quick.favourite.empty()) {
                (void)api->reactions().setDefaultReactionType(
                    st.quick.favourite);
            }
        }
    }
    // (No separator here: the dialog is exactly window-height; the
    // heading below doubles as the section break.)
    text(ui, "Reaction notifications");
    int msgIdx = notifyIdx(st.notify.messageSource);
    if (cui_radio_group(ui, "boxes-c-notify-msg", kNotifyNames, 3, &msgIdx))
        st.notify.messageSource = kSourceValues[msgIdx];
    text(ui, "Story reactions:");
    int storyIdx = notifyIdx(st.notify.storySource);
    if (cui_radio_group(ui, "boxes-c-notify-story", kNotifyNames, 3, &storyIdx))
        st.notify.storySource = kSourceValues[storyIdx];
    (void)cui_checkbox_ex(ui, "Show sender and emoji in the notification",
                          &st.notify.showPreview, nullptr);
    if (!st.notice.empty()) note(ui, st.notice.c_str());
    if (fullButton(ui, "Save notification settings", true)) {
        if (mock) {
            st.notice = "Saved locally (mock) — setReactionNotificationSettings "
                        "is not sent without a live session.";
        } else if (api) {
            Json s = buildReactionNotificationSettingsJson(
                st.notify.messageSource, st.notify.storySource,
                st.notify.pollSource, st.notify.soundId, st.notify.showPreview);
            (void)api->settings().setReactionNotificationSettings(s);
            st.notice = "Notification settings sent.";
        }
    }
    if (fullButton(ui, "Close")) st.open = false;
    cui_dialog_end(ui);
}

void drawStarGiftBox(cui_ctx *ui, StarGiftBoxState &st, ApiWrap *api, bool mock) {
    if (!st.open) return;
    bool open = st.open;
    if (!dialogBegin(ui, "Star gifts", open, 460)) return;
    st.open = open;
    if (!open) { cui_dialog_end(ui); return; }
    const char *kModes[4] = {"Send gift", "Auction", "Crafting",
                             "On-chain / resale"};
    if (cui_radio_group(ui, "boxes-c-gift-mode", kModes, 4, &st.mode))
        st.bidConfirm = st.craftConfirm = false;
    cui_separator(ui);
    if (st.mode == 1) {
        // ---- auction state + bid (Stars spend, explicit confirm)
        inputRow(ui, "boxes-c-auction-id", st.auctionIdBuf,
                 sizeof st.auctionIdBuf, "Auction id", "auction id");
        if (fullButton(ui, "Load auction state")) {
            if (mock) {
                st.notice = "Mock auction shown — no request sent.";
            } else if (api) {
                st.auctionPendingExtra =
                    api->gifts().getGiftAuctionState(st.auctionIdBuf);
                st.notice = "Loading auction state…";
            }
        }
        if (!st.auctionLoaded) {
            text(ui, "No auction loaded yet.");
        } else if (st.auction.finished) {
            text(ui, st.auction.giftTitle + " — auction finished.");
            text(ui, "Average price: " +
                     std::to_string(st.auction.averagePrice) + " Stars, " +
                     std::to_string(st.auction.acquiredCount) +
                     " acquired.");
            if (!st.auction.fragmentUrl.empty())
                note(ui, st.auction.fragmentUrl.c_str());
        } else {
            text(ui, st.auction.giftTitle + " — round " +
                     std::to_string(st.auction.currentRound) + "/" +
                     std::to_string(st.auction.totalRounds) + ", " +
                     std::to_string(st.auction.leftCount) + " left, " +
                     std::to_string(st.auction.topBidderCount) +
                     " top bidders.");
            text(ui, "Minimum next bid: " +
                     std::to_string(giftAuctionMinNextBid(st.auction)) +
                     " Stars" +
                     (st.auction.userBidStars > 0
                          ? " (your bid: " +
                                std::to_string(st.auction.userBidStars) +
                                (st.auction.userBidReturned ? ", returned)"
                                                            : ")")
                          : " (no bid yet)"));
            inputRow(ui, "boxes-c-auction-bid", st.bidBuf,
                     sizeof st.bidBuf, "Your bid (Stars)", "1600");
            int64_t bid = std::atoll(st.bidBuf);
            if (!st.bidConfirm) {
                if (fullButton(ui, "Place bid…", true,
                               bid < giftAuctionMinNextBid(st.auction)))
                    st.bidConfirm = true;
                if (bid < giftAuctionMinNextBid(st.auction))
                    note(ui, "Bid is below the minimum next bid.");
            } else {
                text(ui, "Place a bid of " + std::to_string(bid) +
                         " Stars for " + st.recipientName +
                         "? Stars are spent if you win.");
                if (fullButton(ui, "Confirm bid — spend Stars", true)) {
                    if (mock) {
                        st.notice =
                            "Not sent — mock mode. No Stars spent, "
                            "no bid placed.";
                        st.bidConfirm = false;
                    } else if (api) {
                        st.bidPendingExtra =
                            st.auction.userBidStars > 0 &&
                                    !st.auction.userBidReturned
                                ? api->gifts().increaseGiftAuctionBid(
                                      st.auction.giftId, bid)
                                : api->gifts().placeGiftAuctionBid(
                                      st.auction.giftId, bid,
                                      st.recipientId, st.messageBuf,
                                      st.isPrivate);
                        st.notice = "Bid request sent…";
                    }
                }
                if (fullButton(ui, "Cancel bid")) st.bidConfirm = false;
            }
        }
        if (!st.notice.empty()) note(ui, st.notice.c_str());
        if (fullButton(ui, "Close")) st.open = false;
        cui_dialog_end(ui);
        return;
    }
    if (st.mode == 2) {
        // ---- crafting selection + result states
        text(ui, "Pick gifts to craft into a new gift. Selected gifts "
                 "are permanently consumed on success.");
        if (fullButton(ui, "Load crafting candidates")) {
            if (mock) {
                st.notice = "Mock candidates shown — no request sent.";
            } else if (api && st.selected >= 0) {
                st.craftListPendingExtra = api->gifts().getGiftsForCrafting(
                    st.gifts[(size_t)st.selected].id, "", 50);
                st.notice = "Loading crafting candidates…";
            } else {
                st.notice = "Pick a gift in Send mode first.";
            }
        }
        if (!st.craftLoaded || st.craftCandidates.empty())
            text(ui, "No crafting candidates loaded.");
        for (const ReceivedGiftInfo &g : st.craftCandidates) {
            bool sel = std::find(st.craftSelected.begin(),
                                 st.craftSelected.end(),
                                 g.receivedGiftId) !=
                       st.craftSelected.end();
            std::string row = (sel ? "[x] " : "[ ] ") + g.title + " #" +
                              std::to_string(g.number);
            if (g.craftProbabilityPerMille > 0)
                row += " (" +
                       std::to_string(g.craftProbabilityPerMille / 10) +
                       "." +
                       std::to_string(g.craftProbabilityPerMille % 10) +
                       "% craft chance)";
            if (fullButton(ui, row.c_str()))
                (void)craftToggleSelected(st.craftSelected,
                                          g.receivedGiftId);
        }
        text(ui, std::to_string(st.craftSelected.size()) +
                 " selected (at least 2 needed).");
        if (st.craftResultKnown)
            text(ui, craftResultLabel(st.craftResult));
        if (!st.craftConfirm) {
            if (fullButton(ui, "Craft gift…", true,
                           !craftSelectionValid(st.craftSelected)))
                st.craftConfirm = true;
        } else {
            text(ui, "Craft from " +
                     std::to_string(st.craftSelected.size()) +
                     " gifts? They will be permanently lost on success.");
            if (fullButton(ui, "Confirm craft", true)) {
                if (mock) {
                    st.notice = "Not crafted — mock mode. No gift was "
                                "consumed or created.";
                    st.craftConfirm = false;
                } else if (api) {
                    st.craftPendingExtra =
                        api->gifts().craftGift(st.craftSelected);
                    st.notice = "Crafting request sent…";
                }
            }
            if (fullButton(ui, "Cancel craft")) st.craftConfirm = false;
        }
        if (!st.notice.empty()) note(ui, st.notice.c_str());
        if (fullButton(ui, "Close")) st.open = false;
        cui_dialog_end(ui);
        return;
    }
    if (st.mode == 3) {
        // ---- on-chain resale / offer states: display only
        text(ui, st.onChainGift.title + " #" +
                 std::to_string(st.onChainGift.number) +
                 (st.onChainGift.name.empty()
                      ? ""
                      : " (" + st.onChainGift.name + ")"));
        text(ui, giftResaleLabel(st.onChainGift));
        if (st.onChainGift.canSendPurchaseOffer)
            note(ui, "Purchase offers are possible for this gift; "
                     "sending one needs a TON transaction, which this "
                     "box does not sign or send.");
        text(ui, onChainOfferLabel(st.onChainOffer));
        note(ui, "On-chain buy / list / delist / offer actions need "
                 "TON wallet signing and are not performed here.");
        if (!st.notice.empty()) note(ui, st.notice.c_str());
        if (fullButton(ui, "Close")) st.open = false;
        cui_dialog_end(ui);
        return;
    }
    // ---- mode 0: regular send (existing flow)
    text(ui, "To: " + st.recipientName +
             (mock ? "  (mock recipient)" : ""));
    cui_separator(ui);
    if (!st.catalogueLoaded) {
        text(ui, "Gift catalogue not loaded yet.");
    } else {
        for (size_t i = 0; i < st.gifts.size(); i++) {
            const GiftOption &g = st.gifts[i];
            std::string row = (st.selected == (int)i ? "> " : "");
            row += g.name + " — " + std::to_string(g.starCount) + " Stars";
            if (g.isLimited) {
                row += g.isSoldOut() ? " (sold out)"
                      : " (" + std::to_string(g.remainingCount) + " left)";
            }
            bool disabled = g.isSoldOut();
            cui_button_opts o{};
            o.full_width = true;
            o.disabled = disabled;
            if (cui_button_ex(ui, row.c_str(), &o)) st.selected = (int)i;
        }
    }
    cui_separator(ui);
    inputRow(ui, "boxes-c-gift-msg", st.messageBuf, sizeof st.messageBuf,
             "Gift message", "Add a message…");
    (void)cui_checkbox_ex(ui, "Send privately (only the recipient sees it)",
                          &st.isPrivate, nullptr);
    (void)cui_checkbox_ex(ui, "Pay for upgrade (receiver upgrades free)",
                          &st.payForUpgrade, nullptr);
    if (!st.notice.empty()) note(ui, st.notice.c_str());
    bool canSend = st.selected >= 0 &&
                   st.selected < (int)st.gifts.size() &&
                   !st.gifts[(size_t)st.selected].isSoldOut();
    if (fullButton(ui, "Send gift", true, !canSend)) {
        const GiftOption &g = st.gifts[(size_t)st.selected];
        std::string err = validateSendGift(g.id, st.recipientId, st.messageBuf);
        if (!err.empty()) {
            st.notice = err;
        } else if (mock) {
            st.notice = "Not sent — mock mode. No Stars spent, no gift sent.";
        } else if (api) {
            (void)api->gifts().sendGift(g.id, st.recipientId, false, st.messageBuf,
                                        st.isPrivate, st.payForUpgrade);
            st.notice = "Gift request sent.";
        }
    }
    if (fullButton(ui, "Close")) st.open = false;
    cui_dialog_end(ui);
}

void drawStickerCreatorBox(cui_ctx *ui, StickerCreatorBoxState &st, ApiWrap *api,
                           bool mock) {
    if (!st.open) return;
    bool open = st.open;
    if (!dialogBegin(ui, "Create a sticker", open, 460)) return;
    st.open = open;
    if (!open) { cui_dialog_end(ui); return; }
    text(ui, "Make a sticker from an image or video, then add it to a "
             "new or existing set.");
    const char *kTargets[2] = {"New sticker set", "Existing set"};
    if (cui_radio_group(ui, "boxes-c-sticker-target", kTargets, 2, &st.targetIdx))
        (void)0;
    inputRow(ui, "boxes-c-sticker-title", st.titleBuf, sizeof st.titleBuf,
             "Set title", "My Stickers");
    inputRow(ui, "boxes-c-sticker-name", st.nameBuf, sizeof st.nameBuf,
             "Set name (letters, digits, _)", "my_stickers_by_telim");
    inputRow(ui, "boxes-c-sticker-emoji", st.emojiBuf, sizeof st.emojiBuf,
             "Emoji for this sticker", "😀");
    inputRow(ui, "boxes-c-sticker-path", st.pathBuf, sizeof st.pathBuf,
             "Image / video file", "/tmp/sticker.png");
    const char *kFormats[3] = {"WEBP (static)", "TGS (animated)", "WEBM (video)"};
    if (cui_radio_group(ui, "boxes-c-sticker-format", kFormats, 3, &st.formatIdx))
        (void)0;
    (void)cui_checkbox_ex(ui, "Custom emoji set (needs repainting off)",
                          &st.draft.isCustomEmoji, nullptr);
    note(ui, "The file is scaled to fit 512x512 by the editor before "
             "upload (uploadStickerFile). TGS/WEBM sources need the "
             "video editor — not in this box.");
    if (!st.notice.empty()) note(ui, st.notice.c_str());
    if (fullButton(ui, "Create sticker", true)) {
        st.draft.title = st.titleBuf;
        st.draft.name = st.nameBuf;
        st.draft.emoji = st.emojiBuf;
        st.draft.filePath = st.pathBuf;
        static const char *kFmt[3] = {"webp", "tgs", "webm"};
        st.draft.format = kFmt[st.formatIdx];
        std::string err = validateStickerDraft(st.draft);
        if (!err.empty()) {
            st.notice = err;
            st.draft.error = err;
        } else if (mock) {
            st.uploadStarted = true;
            st.notice = "Validated (mock) — no file uploaded, no set created.";
        } else if (api) {
            Json sticker = buildNewStickerJson(st.draft.filePath, st.draft.format,
                                               st.draft.emoji);
            if (st.targetIdx == 0) {
                (void)api->stickers().createNewStickerSet(
                    0, st.draft.title, st.draft.name,
                    st.draft.isCustomEmoji ? stickerTypeCustomEmoji()
                                           : stickerTypeRegular(),
                    st.draft.needsRepainting, {sticker});
            } else {
                (void)api->stickers().addStickerToSet(0, st.draft.name, sticker);
            }
            st.notice = "Sticker request sent.";
        }
    }
    if (fullButton(ui, "Close")) st.open = false;
    cui_dialog_end(ui);
}

void drawFutureOwnerBox(cui_ctx *ui, FutureOwnerBoxState &st, ApiWrap *api,
                        bool mock) {
    if (!st.open) return;
    bool open = st.open;
    std::string title = "Select next owner — " + st.transfer.chatTitle;
    if (!dialogBegin(ui, title.c_str(), open, 460)) return;
    st.open = open;
    if (!open) { cui_dialog_end(ui); return; }
    OwnerTransfer &t = st.transfer;
    if (t.state == OwnerTransferState::Done) {
        text(ui, "Ownership transferred to " + t.selectedUserName + ".");
        if (fullButton(ui, "Close", true)) st.open = false;
        cui_dialog_end(ui);
        return;
    }
    if (t.state == OwnerTransferState::Failed) {
        text(ui, "Transfer failed: " + t.error);
        if (fullButton(ui, "Try again")) t.state = OwnerTransferState::Picking;
        if (fullButton(ui, "Close")) st.open = false;
        cui_dialog_end(ui);
        return;
    }
    if (t.state == OwnerTransferState::LeftWithoutTransfer) {
        text(ui, "You left without choosing a successor.");
        if (fullButton(ui, "Close", true)) st.open = false;
        cui_dialog_end(ui);
        return;
    }
    text(ui, "You are the owner. Pick the member who will own this "
             + std::string(t.isChannel ? "channel" : "group") +
             " after you leave. Admins first, then members.");
    cui_separator(ui);
    for (size_t i = 0; i < st.candidates.size(); i++) {
        const OwnerCandidate &c = st.candidates[i];
        std::string row = (st.selectedIdx == (int)i ? "> " : "");
        row += c.name + (c.isAdmin ? " (admin)" : "") + " — " + c.status;
        if (fullButton(ui, row.c_str())) {
            st.selectedIdx = (int)i;
            ownerTransferSelect(t, c.userId, c.name);
            st.showConfirm = true;
        }
    }
    if (st.candidates.empty()) text(ui, "No eligible members found.");
    if (st.showConfirm && t.state == OwnerTransferState::Confirming) {
        cui_separator(ui);
        text(ui, "Transfer ownership of \"" + t.chatTitle + "\" to " +
                 t.selectedUserName + "? This cannot be undone.");
        if (t.passwordNeeded) {
            inputRow(ui, "boxes-c-owner-password", st.passwordBuf,
                     sizeof st.passwordBuf, "2FA password",
                     "Cloud password");
            note(ui, "Your password is sent only to Telegram for this "
                     "transfer and is never stored.");
        } else {
            note(ui, "TDLib will ask for your 2FA password if the session "
                     "requires it (canTransferOwnership).");
        }
        if (!st.notice.empty()) note(ui, st.notice.c_str());
        if (fullButton(ui, "Transfer ownership", true,
                       !ownerTransferCanSubmit(t, st.passwordBuf[0] != '\0'))) {
            ownerTransferSubmit(t);
            if (mock) {
                // Honest end state: never fake a transfer.
                t.state = OwnerTransferState::Failed;
                t.error = "Not transferred — mock mode has no live session.";
            } else if (api) {
                (void)api->ownership().transferChatOwnership(
                    t.chatId, t.selectedUserId, st.passwordBuf);
                // Response routing is async; Done/Failed is set by the
                // caller when the Ok/error arrives. Until then show the
                // submitting state honestly.
                st.notice = "Transfer request sent — waiting for Telegram.";
            }
        }
        if (fullButton(ui, "Back to members")) {
            st.showConfirm = false;
            t.state = OwnerTransferState::Picking;
        }
    }
    cui_separator(ui);
    if (dangerButton(ui, t.isChannel ? "Leave channel" : "Leave group")) {
        t.state = OwnerTransferState::LeftWithoutTransfer;
    }
    if (fullButton(ui, "Cancel")) st.open = false;
    cui_dialog_end(ui);
}

}  // namespace

bool applyStarGiftResponse(StarGiftBoxState &st, const Json &frame) {
    const Json *extra = frame.find("@extra");
    int64_t ex = extra ? extra->asInt() : 0;
    auto frameError = [&frame]() {
        const Json *m = frame.find("message");
        return m ? m->asString() : std::string("Unknown error");
    };
    if (st.auctionPendingExtra != 0 && ex == st.auctionPendingExtra) {
        st.auctionPendingExtra = 0;
        if (frame.tdType() == "giftAuctionState") {
            st.auction = parseGiftAuctionState(frame);
            st.auctionLoaded = st.auction.known;
            st.notice = st.auctionLoaded ? "Auction state loaded."
                                         : "Auction state not recognised.";
        } else if (frame.tdType() == "error") {
            st.notice = "Auction load failed: " + frameError();
        }
        return true;
    }
    if (st.bidPendingExtra != 0 && ex == st.bidPendingExtra) {
        st.bidPendingExtra = 0;
        st.bidConfirm = false;
        st.notice = frame.tdType() == "error"
                        ? "Bid failed: " + frameError()
                        : "Bid placed.";
        return true;
    }
    if (st.craftListPendingExtra != 0 && ex == st.craftListPendingExtra) {
        st.craftListPendingExtra = 0;
        if (frame.tdType() == "giftsForCrafting") {
            ReceivedGiftsPage page = parseGiftsForCrafting(frame);
            st.craftCandidates = page.gifts;
            st.craftNextOffset = page.nextOffset;
            st.craftLoaded = true;
            st.notice = "Crafting candidates loaded.";
        } else if (frame.tdType() == "error") {
            st.notice = "Crafting list failed: " + frameError();
        }
        return true;
    }
    if (st.craftPendingExtra != 0 && ex == st.craftPendingExtra) {
        st.craftPendingExtra = 0;
        st.craftConfirm = false;
        if (frame.tdType() == "error") {
            st.notice = "Crafting failed: " + frameError();
        } else {
            st.craftResult = parseCraftGiftResult(frame);
            st.craftResultKnown = true;
            st.notice = craftResultLabel(st.craftResult);
            if (st.craftResult.kind == CraftResultKind::Success)
                st.craftSelected.clear();
        }
        return true;
    }
    // Live auction updates carry no @extra.
    if (frame.tdType() == "updateGiftAuctionState") {
        if (const Json *state = frame.find("state")) {
            GiftAuctionInfo info = parseGiftAuctionState(*state);
            if (info.known && info.giftId == st.auction.giftId) {
                st.auction = info;
                st.auctionLoaded = true;
                return true;
            }
        }
    }
    return false;
}

bool drawBoxesC(cui_ctx *ui, BoxesCState &st, telim::ApiWrap *api, bool mock) {
    bool closed = false;
    bool wasOpen = st.storyDraft.open;
    drawStoryDraftBox(ui, st.storyDraft, api, mock);
    if (wasOpen && !st.storyDraft.open) closed = true;
    wasOpen = st.storyPrivacy.open;
    drawStoryPrivacyBox(ui, st.storyPrivacy, api, mock);
    if (wasOpen && !st.storyPrivacy.open) closed = true;
    wasOpen = st.reactions.open;
    drawReactionsSettingsBox(ui, st.reactions, api, mock);
    if (wasOpen && !st.reactions.open) closed = true;
    wasOpen = st.starGift.open;
    drawStarGiftBox(ui, st.starGift, api, mock);
    if (wasOpen && !st.starGift.open) closed = true;
    wasOpen = st.stickerCreator.open;
    drawStickerCreatorBox(ui, st.stickerCreator, api, mock);
    if (wasOpen && !st.stickerCreator.open) closed = true;
    wasOpen = st.futureOwner.open;
    drawFutureOwnerBox(ui, st.futureOwner, api, mock);
    if (wasOpen && !st.futureOwner.open) closed = true;
    return closed;
}

}  // namespace telim::boxes_c
