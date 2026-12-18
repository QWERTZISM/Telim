// Telim — ApiWrap implementation. See api_wrap.h for the design and the
// review citations. All request shapes follow td_api.tl v1.8.71.

#include "apiwrap/api_wrap.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <random>

#include "data/profile.h"

namespace telim {

namespace {

Json obj(const char *type) {
    Json j = Json::makeObj();
    j.set("@type", Json::makeStr(type));
    return j;
}

int64_t fieldInt(const Json &o, const char *key, int64_t fallback = 0) {
    const Json *v = o.find(key);
    return v ? v->asInt(fallback) : fallback;
}

std::string fieldStr(const Json &o, const char *key) {
    const Json *v = o.find(key);
    return v ? v->asString() : std::string();
}

int32_t randomSendingId() {
    static std::mt19937 rng{std::random_device{}()};
    static std::uniform_int_distribution<int32_t> dist{1, INT32_MAX};
    int32_t id = 0;
    while (id == 0) id = dist(rng);
    return id;
}

int64_t nowSeconds() {
    return (int64_t)std::chrono::system_clock::to_time_t(
        std::chrono::system_clock::now());
}

}  // namespace

// ---------------------------------------------------------------- AlbumSend
void AlbumSend::addItem(AlbumItemInput input) {
    items_.push_back(Item{std::move(input), false, Json()});
}

bool AlbumSend::prepareItem(size_t index, Json content) {
    if (index >= items_.size() || state_ != State::Preparing) return false;
    items_[index].ready = true;
    items_[index].content = std::move(content);
    if (allReady()) state_ = State::Ready;
    return true;
}

void AlbumSend::failItem(size_t /*index*/) {
    if (state_ == State::Preparing) state_ = State::Failed;
}

void AlbumSend::cancel() {
    if (state_ == State::Preparing || state_ == State::Ready)
        state_ = State::Cancelled;
}

void AlbumSend::markSent() {
    if (state_ == State::Ready) state_ = State::Sent;
}

bool AlbumSend::allReady() const {
    if (items_.empty()) return false;
    for (const Item &it : items_)
        if (!it.ready) return false;
    return true;
}

// ---------------------------------------------------------------- ApiWrap
ApiWrap::ApiWrap(TdClient &td, data::Session &session)
    : td_(td), session_(session) {
    polls_ = std::make_unique<api::PollsManager>(td_);
    stickers_ = std::make_unique<api::StickersManager>(td_);
    chatFilters_ = std::make_unique<api::ChatFiltersManager>(td_);
    invites_ = std::make_unique<api::InvitesManager>(td_);
    premium_ = std::make_unique<api::PremiumManager>(td_);
    stars_ = std::make_unique<api::StarsManager>(td_);
    stories_ = std::make_unique<api::StoriesManager>(td_);
    bots_ = std::make_unique<api::BotsManager>(td_);
    reactions_ = std::make_unique<api::ReactionsManager>(td_);
    gifts_ = std::make_unique<api::GiftsManager>(td_);
    ownership_ = std::make_unique<api::OwnershipManager>(td_);
    files_ = std::make_unique<api::FilesManager>(td_);
    info_ = std::make_unique<api::InfoManager>(td_);
    settings_ = std::make_unique<api::SettingsManager>(td_);
    ringtones_ = std::make_unique<api::RingtonesManager>(td_);
    usernames_ = std::make_unique<api::UsernameManager>(td_);
    translate_ = std::make_unique<api::TranslateManager>(td_);
    urlAuth_ = std::make_unique<api::UrlAuthManager>(td_);
    tonWallet_ = std::make_unique<api::TonWalletManager>(td_);
}

bool ApiWrap::hasInflightWork() const {
    return !pendingSends_.empty() || !albums_.empty() ||
           !modifyRequests_.empty();
}

void ApiWrap::registerModifyRequest(const std::string &key) {
    modifyRequests_[key] = true;
}

void ApiWrap::clearModifyRequest(const std::string &key) {
    modifyRequests_.erase(key);
}

// ---------------------------------------------------------------- helpers
Json ApiWrap::formattedText(const std::string &text) {
    Json f = obj("formattedText");
    f.set("text", Json::makeStr(text));
    f.set("entities", Json::makeArr());
    return f;
}

Json messageTopicJson(int64_t threadId) {
    if (threadId == 0) return Json();  // null: no topic
    Json t = obj("messageTopicThread");
    t.set("message_thread_id", Json::makeInt(threadId));
    return t;
}

Json forumTopicJson(int32_t forumTopicId) {
    if (forumTopicId == 0) return Json();
    Json t = obj("messageTopicForum");
    t.set("forum_topic_id", Json::makeInt(forumTopicId));
    return t;
}

Json ApiWrap::messageTopic(int64_t threadId) {
    return messageTopicJson(threadId);
}

Json loadChatsRequest(bool archive, int limit) {
    Json req = obj("loadChats");
    req.set("chat_list", obj(archive ? "chatListArchive" : "chatListMain"));
    req.set("limit", Json::makeInt(limit));
    return req;
}

Json addChatToListRequest(int64_t chatId, bool archive) {
    Json req = obj("addChatToList");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("chat_list", obj(archive ? "chatListArchive" : "chatListMain"));
    return req;
}

Json toggleChatIsMarkedAsUnreadRequest(int64_t chatId, bool markedUnread) {
    Json req = obj("toggleChatIsMarkedAsUnread");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("is_marked_as_unread", Json::makeBool(markedUnread));
    return req;
}

Json setPinnedChatsRequest(const std::vector<int64_t> &chatIds, bool archive) {
    Json ids = Json::makeArr();
    for (int64_t id : chatIds) ids.push(Json::makeInt(id));
    Json req = obj("setPinnedChats");
    req.set("chat_list", obj(archive ? "chatListArchive" : "chatListMain"));
    req.set("chat_ids", std::move(ids));
    return req;
}

Json deleteChatHistoryRequest(int64_t chatId, bool removeFromChatList,
                              bool revoke) {
    Json req = obj("deleteChatHistory");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("remove_from_chat_list", Json::makeBool(removeFromChatList));
    req.set("revoke", Json::makeBool(revoke));
    return req;
}

Json deleteChatRequest(int64_t chatId) {
    Json req = obj("deleteChat");
    req.set("chat_id", Json::makeInt(chatId));
    return req;
}

Json leaveChatRequest(int64_t chatId) {
    Json req = obj("leaveChat");
    req.set("chat_id", Json::makeInt(chatId));
    return req;
}

Json readAllChatReactionsRequest(int64_t chatId) {
    Json req = obj("readAllChatReactions");
    req.set("chat_id", Json::makeInt(chatId));
    return req;
}

Json readAllChatMentionsRequest(int64_t chatId) {
    Json req = obj("readAllChatMentions");
    req.set("chat_id", Json::makeInt(chatId));
    return req;
}

Json readAllChatPollVotesRequest(int64_t chatId) {
    Json req = obj("readAllChatPollVotes");
    req.set("chat_id", Json::makeInt(chatId));
    return req;
}

Json ApiWrap::inputReplyTo(int64_t messageId) {
    if (messageId == 0) return Json();  // null: no reply
    Json r = obj("inputMessageReplyToMessage");
    r.set("message_id", Json::makeInt(messageId));
    r.set("quote", Json());
    r.set("checklist_task_id", Json::makeInt(0));
    r.set("poll_option_id", Json::makeStr(""));
    return r;
}

Json ApiWrap::sendOptions(const SendOptions &opts, int32_t sendingId) {
    Json o = obj("messageSendOptions");
    o.set("suggested_post_info", Json());
    o.set("disable_notification", Json::makeBool(opts.disableNotification));
    o.set("from_background", Json::makeBool(false));
    o.set("protect_content", Json::makeBool(opts.protectContent));
    o.set("allow_paid_broadcast", Json::makeBool(false));
    o.set("paid_message_star_count", Json::makeInt(opts.paidStarCount));
    o.set("update_order_of_installed_sticker_sets", Json::makeBool(false));
    if (opts.sendWhenOnline) {
        o.set("scheduling_state", obj("messageSchedulingStateSendWhenOnline"));
    } else if (opts.scheduleDate != 0) {
        Json s = obj("messageSchedulingStateSendAtDate");
        s.set("send_date", Json::makeInt(opts.scheduleDate));
        s.set("repeat_period", Json::makeInt(opts.scheduleRepeatPeriod));
        o.set("scheduling_state", std::move(s));
    } else {
        o.set("scheduling_state", Json());
    }
    o.set("effect_id", Json::makeInt(opts.effectId));
    o.set("sending_id", Json::makeInt(sendingId));
    o.set("only_preview", Json::makeBool(false));
    return o;
}

Json ApiWrap::inputPhotoContent(const std::string &path,
                                const std::string &caption) {
    Json file = obj("inputFileLocal");
    file.set("path", Json::makeStr(path));
    Json photo = obj("inputPhoto");
    photo.set("photo", std::move(file));
    photo.set("thumbnail", Json());
    photo.set("video", Json());
    photo.set("added_sticker_file_ids", Json::makeArr());
    photo.set("width", Json::makeInt(0));
    photo.set("height", Json::makeInt(0));
    Json c = obj("inputMessagePhoto");
    c.set("photo", std::move(photo));
    c.set("caption", formattedText(caption));
    c.set("show_caption_above_media", Json::makeBool(false));
    c.set("self_destruct_type", Json());
    c.set("has_spoiler", Json::makeBool(false));
    return c;
}

Json ApiWrap::inputDocumentContent(const std::string &path,
                                   const std::string &caption) {
    Json file = obj("inputFileLocal");
    file.set("path", Json::makeStr(path));
    Json doc = obj("inputDocument");
    doc.set("document", std::move(file));
    doc.set("thumbnail", Json());
    doc.set("disable_content_type_detection", Json::makeBool(false));
    Json c = obj("inputMessageDocument");
    c.set("document", std::move(doc));
    c.set("caption", formattedText(caption));
    return c;
}

int64_t ApiWrap::trackSend(const Json &request, int32_t sendingId) {
    int64_t extra = td_.send(request);
    pendingSends_[extra] = std::to_string(sendingId);
    return extra;
}

void ApiWrap::forgetSend(int32_t sendingId) {
    std::string want = std::to_string(sendingId);
    for (auto it = pendingSends_.begin(); it != pendingSends_.end();) {
        if (it->second == want)
            it = pendingSends_.erase(it);
        else
            ++it;
    }
}

// ---------------------------------------------------------------- dialogs
int64_t ApiWrap::loadChatsPage(bool archive, int limit) {
    bool &inFlight =
        archive ? loadChatsInFlightArchive_ : loadChatsInFlightMain_;
    bool done = archive ? chatsLoadedArchive_ : chatsLoadedMain_;
    if (done || inFlight) return 0;
    inFlight = true;
    int64_t extra = td_.send(loadChatsRequest(archive, limit));
    pending_[extra] = archive ? "loadchats:archive" : "loadchats:main";
    return extra;
}

void ApiWrap::resetChatLoading() {
    loadChatsInFlightMain_ = loadChatsInFlightArchive_ = false;
    chatsLoadedMain_ = chatsLoadedArchive_ = false;
}

int64_t ApiWrap::requestChats() {
    // Page in the full main + archive lists; each Ok response chains
    // the next page (handleUpdates) until TDLib's 404 marks the list
    // complete. getChats surfaces the already-local subset at once.
    loadChatsPage(false, 100);
    loadChatsPage(true, 100);
    return requestMoreChats(100);
}

int64_t ApiWrap::requestMoreChats(int limit) {
    loadChatsPage(false, 100);
    Json list = obj("chatListMain");
    Json req = obj("getChats");
    req.set("chat_list", std::move(list));
    req.set("limit", Json::makeInt(limit));
    int64_t extra = td_.send(req);
    pending_[extra] = "chats";
    return extra;
}

int64_t ApiWrap::requestChat(int64_t chatId) {
    Json req = obj("getChat");
    req.set("chat_id", Json::makeInt(chatId));
    int64_t extra = td_.send(req);
    pending_[extra] = "chat";
    return extra;
}

int64_t ApiWrap::toggleChatIsPinned(int64_t chatId, bool isPinned,
                                    bool archive) {
    Json list = obj(archive ? "chatListArchive" : "chatListMain");
    Json req = obj("toggleChatIsPinned");
    req.set("chat_list", std::move(list));
    req.set("chat_id", Json::makeInt(chatId));
    req.set("is_pinned", Json::makeBool(isPinned));
    return trackChatAction(td_.send(req));
}

int64_t ApiWrap::setChatMute(int64_t chatId, int64_t muteForSeconds) {
    // "Forever" has no TDLib constant; clients use the largest int32.
    int32_t muteFor = 0;
    if (muteForSeconds < 0)
        muteFor = INT32_MAX;
    else if (muteForSeconds > INT32_MAX)
        muteFor = INT32_MAX;
    else
        muteFor = (int32_t)muteForSeconds;
    Json settings = obj("chatNotificationSettings");
    settings.set("use_default_mute_for", Json::makeBool(false));
    settings.set("mute_for", Json::makeInt(muteFor));
    settings.set("use_default_sound", Json::makeBool(true));
    settings.set("sound_id", Json::makeInt(0));
    settings.set("use_default_show_preview", Json::makeBool(true));
    settings.set("show_preview", Json::makeBool(true));
    settings.set("use_default_mute_stories", Json::makeBool(true));
    settings.set("mute_stories", Json::makeBool(false));
    settings.set("use_default_story_sound", Json::makeBool(true));
    settings.set("story_sound_id", Json::makeInt(0));
    settings.set("use_default_show_story_poster", Json::makeBool(true));
    settings.set("show_story_poster", Json::makeBool(true));
    settings.set("use_default_disable_pinned_message_notifications",
                 Json::makeBool(true));
    settings.set("disable_pinned_message_notifications",
                 Json::makeBool(false));
    settings.set("use_default_disable_mention_notifications",
                 Json::makeBool(true));
    settings.set("disable_mention_notifications", Json::makeBool(false));
    Json req = obj("setChatNotificationSettings");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("notification_settings", std::move(settings));
    return td_.send(req);
}

int64_t ApiWrap::setChatNotificationSound(int64_t chatId, int64_t soundId) {
    Json settings = api::buildChatSoundSettings(soundId);
    Json req = obj("setChatNotificationSettings");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("notification_settings", std::move(settings));
    return td_.send(req);
}

int64_t ApiWrap::setPinnedChats(const std::vector<int64_t> &chatIds,
                                bool archive) {
    return trackChatAction(td_.send(setPinnedChatsRequest(chatIds, archive)));
}

int64_t ApiWrap::trackChatAction(int64_t extra, const std::string &modifyKey) {
    if (!modifyKey.empty()) registerModifyRequest(modifyKey);
    chatActionExtras_[extra] = modifyKey;
    return extra;
}

int64_t ApiWrap::setChatArchived(int64_t chatId, bool archived) {
    return trackChatAction(td_.send(addChatToListRequest(chatId, archived)));
}

int64_t ApiWrap::toggleChatIsMarkedAsUnread(int64_t chatId,
                                            bool markedUnread) {
    return trackChatAction(
        td_.send(toggleChatIsMarkedAsUnreadRequest(chatId, markedUnread)));
}

int64_t ApiWrap::readAllChatReactions(int64_t chatId) {
    return td_.send(readAllChatReactionsRequest(chatId));
}

int64_t ApiWrap::readAllChatPollVotes(int64_t chatId) {
    return td_.send(readAllChatPollVotesRequest(chatId));
}

int64_t ApiWrap::deleteChat(int64_t chatId) {
    return trackChatAction(td_.send(deleteChatRequest(chatId)),
                           "delete-chat:" + std::to_string(chatId));
}

// ---------------------------------------------------------------- peers
int64_t ApiWrap::requestFullInfo(int64_t chatId) {
    // getChat returns the chat object; the caller then picks
    // requestSupergroupFullInfo / requestBasicGroupFullInfo from its kind.
    return requestChat(chatId);
}

int64_t ApiWrap::requestSupergroupFullInfo(int64_t supergroupId) {
    Json req = obj("getSupergroupFullInfo");
    req.set("supergroup_id", Json::makeInt(supergroupId));
    int64_t extra = td_.send(req);
    pending_[extra] = "fullinfo:sg:" + std::to_string(supergroupId);
    return extra;
}

int64_t ApiWrap::requestBasicGroupFullInfo(int64_t basicGroupId) {
    Json req = obj("getBasicGroupFullInfo");
    req.set("basic_group_id", Json::makeInt(basicGroupId));
    int64_t extra = td_.send(req);
    pending_[extra] = "fullinfo:bg:" + std::to_string(basicGroupId);
    return extra;
}

// ------------------------------------------------- profiles + settings (info/)
int64_t ApiWrap::requestUserFullInfo(int64_t userId) {
    int64_t extra = info().getUserFullInfo(userId);
    pending_[extra] = "fullinfo:user:" + std::to_string(userId);
    return extra;
}

int64_t ApiWrap::requestSupergroupMembers(int64_t chatId, int32_t offset,
                                          int32_t limit) {
    Json filter = obj("supergroupMembersFilterRecent");
    int64_t extra = info().getSupergroupMembers(chatId, filter, offset, limit);
    pending_[extra] = "members:" + std::to_string(chatId);
    return extra;
}

int64_t ApiWrap::requestChatMembersSearch(int64_t chatId,
                                          const std::string &query,
                                          int32_t limit) {
    Json filter = obj("chatMembersFilterMembers");
    int64_t extra = info().searchChatMembers(chatId, query, limit, filter);
    pending_[extra] = "members:" + std::to_string(chatId);
    return extra;
}

int64_t ApiWrap::requestChatStatistics(int64_t chatId, bool isDark) {
    int64_t extra = info().getChatStatistics(chatId, isDark);
    pending_[extra] = "stats:" + std::to_string(chatId);
    return extra;
}

int64_t ApiWrap::requestMessageStatistics(int64_t chatId, int64_t messageId) {
    int64_t extra = info().getMessageStatistics(chatId, messageId, false);
    pending_[extra] = "msgstats:" + std::to_string(chatId) + ":" +
                      std::to_string(messageId);
    return extra;
}

int64_t ApiWrap::requestChatJoinRequests(int64_t chatId) {
    int64_t extra = invites().getChatJoinRequests(chatId, "", "", Json(), 100);
    pending_[extra] = "joinreq:" + std::to_string(chatId);
    return extra;
}

int64_t ApiWrap::requestSessions() {
    int64_t extra = settings().getActiveSessions();
    pending_[extra] = "sessions";
    return extra;
}

int64_t ApiWrap::requestBlockedSenders() {
    int64_t extra = getBlockedMessageSenders("blockListMain", 0, 100);
    pending_[extra] = "blocked";
    return extra;
}

int64_t ApiWrap::requestWebsites() {
    int64_t extra = settings().getConnectedWebsites();
    pending_[extra] = "websites";
    return extra;
}

int64_t ApiWrap::requestPasswordState() {
    int64_t extra = settings().getPasswordState();
    pending_[extra] = "password";
    return extra;
}

int64_t ApiWrap::requestPrivacyRules(const std::string &settingType) {
    Json setting = obj(settingType.c_str());
    int64_t extra = settings().getUserPrivacySettingRules(setting);
    pending_[extra] = "privacy:" + settingType;
    return extra;
}

int64_t ApiWrap::requestScopeNotificationSettings(
    const std::string &scopeType) {
    Json scope = obj(scopeType.c_str());
    int64_t extra = settings().getScopeNotificationSettings(scope);
    pending_[extra] = "notif:" + scopeType;
    return extra;
}

int64_t ApiWrap::requestArchiveSettings() {
    int64_t extra = settings().getArchiveChatListSettings();
    pending_[extra] = "archive";
    return extra;
}

int64_t ApiWrap::requestDefaultTtl() {
    int64_t extra = settings().getDefaultMessageAutoDeleteTime();
    pending_[extra] = "ttl";
    return extra;
}

int64_t ApiWrap::requestAccountTtl() {
    int64_t extra = settings().getAccountTtl();
    pending_[extra] = "accountttl";
    return extra;
}

int64_t ApiWrap::requestPremiumState() {
    int64_t extra = settings().getPremiumState();
    pending_[extra] = "premium";
    return extra;
}

int64_t ApiWrap::requestPasskeys() {
    int64_t extra = settings().getLoginPasskeys();
    pending_[extra] = "passkeys";
    return extra;
}

int64_t ApiWrap::requestBusinessChatLinks() {
    int64_t extra = settings().getBusinessChatLinks();
    pending_[extra] = "bizlinks";
    return extra;
}

int64_t ApiWrap::requestBusinessBot() {
    int64_t extra = settings().getBusinessConnectedBot();
    pending_[extra] = "bizbot";
    return extra;
}

int64_t ApiWrap::requestGroupsInCommon(int64_t userId) {
    int64_t extra = info().getGroupsInCommon(userId, 0, 40);
    pending_[extra] = "common:" + std::to_string(userId);
    return extra;
}

int64_t ApiWrap::requestSimilarChats(int64_t chatId) {
    int64_t extra = info().getChatSimilarChats(chatId);
    pending_[extra] = "similar:" + std::to_string(chatId);
    return extra;
}

int64_t ApiWrap::requestChatBoostStatus(int64_t chatId) {
    int64_t extra = info().getChatBoostStatus(chatId);
    pending_[extra] = "booststatus:" + std::to_string(chatId);
    return extra;
}

int64_t ApiWrap::requestStoryAlbums(int64_t chatId) {
    int64_t extra = info().getChatStoryAlbums(chatId);
    pending_[extra] = "albums:" + std::to_string(chatId);
    return extra;
}

int64_t ApiWrap::requestSavedTopics() {
    int64_t extra = info().loadSavedMessagesTopics(100);
    pending_[extra] = "savedtopics";
    return extra;
}

int64_t ApiWrap::requestStarTransactions(const std::string &direction) {
    // Owner = the current user (messageSenderUser with my id).
    Json owner = obj("messageSenderUser");
    owner.set("user_id", Json::makeInt(session_.myUserId()));
    int64_t extra =
        stars().getStarTransactions(owner, "", direction, "", 20);
    pending_[extra] = "startransactions:" + direction;
    return extra;
}

int64_t ApiWrap::requestPollVoters(int64_t chatId, int64_t messageId,
                                   int32_t optionId, int32_t offset,
                                   int32_t limit) {
    int64_t extra = polls().getPollVoters(chatId, messageId, optionId, offset,
                                          limit);
    pending_[extra] = "pollvoters:" + std::to_string(chatId) + ":" +
                      std::to_string(messageId) + ":" +
                      std::to_string(optionId);
    return extra;
}

// ---------------------------------------------------------------- history
int64_t ApiWrap::requestHistory(int64_t chatId, int64_t fromMessageId,
                                int limit) {
    Json req = obj("getChatHistory");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("from_message_id", Json::makeInt(fromMessageId));
    req.set("offset", Json::makeInt(0));
    req.set("limit", Json::makeInt(limit));
    req.set("only_local", Json::makeBool(false));
    int64_t extra = td_.send(req);
    pending_[extra] = "history:" + std::to_string(chatId);
    return extra;
}

int64_t ApiWrap::requestHistoryPage(int64_t chatId, int64_t fromMessageId,
                                    int32_t offset, int32_t limit,
                                    int direction) {
    Json req = obj("getChatHistory");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("from_message_id", Json::makeInt(fromMessageId));
    req.set("offset", Json::makeInt(offset));
    req.set("limit", Json::makeInt(limit));
    req.set("only_local", Json::makeBool(false));
    int64_t extra = td_.send(req);
    pending_[extra] = "historypage:" + std::to_string(direction) + ":" +
                      std::to_string(chatId);
    return extra;
}

ApiWrap::MessageLinkResult ApiWrap::takeMessageLink() {
    MessageLinkResult r = messageLinkResult_;
    messageLinkResult_ = MessageLinkResult{};
    return r;
}

int64_t ApiWrap::requestMessage(int64_t chatId, int64_t messageId) {
    Json req = obj("getMessage");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("message_id", Json::makeInt(messageId));
    return td_.send(req);
}

int64_t ApiWrap::getChatMessageByDate(int64_t chatId, int32_t date) {
    Json req = obj("getChatMessageByDate");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("date", Json::makeInt(date));
    return td_.send(req);
}

int64_t ApiWrap::searchChatMessages(int64_t chatId, const std::string &query,
                                    const std::string &filterType,
                                    int64_t fromMessageId, int limit) {
    Json req = obj("searchChatMessages");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("topic_id", messageTopic(0));
    req.set("query", Json::makeStr(query));
    req.set("sender_id", Json());
    req.set("from_message_id", Json::makeInt(fromMessageId));
    req.set("offset", Json::makeInt(0));
    req.set("limit", Json::makeInt(limit));
    req.set("filter", obj(filterType.c_str()));
    return td_.send(req);
}

int64_t ApiWrap::requestSharedMedia(int64_t chatId, int tab, int limit) {
    // Inspector tab -> SearchMessagesFilter @type (td_api.tl:7277-7310).
    const char *filter = "searchMessagesFilterPhotoAndVideo";
    switch (tab) {
        case 1: filter = "searchMessagesFilterDocument"; break;
        case 2: filter = "searchMessagesFilterUrl"; break;
        case 3: filter = "searchMessagesFilterVoiceAndVideoNote"; break;
        default: break;
    }
    int64_t extra = searchChatMessages(chatId, "", filter, 0, limit);
    pending_[extra] = "shared:" + std::to_string(chatId) + ":" +
                      std::to_string(tab);
    return extra;
}

int64_t ApiWrap::requestStory(int64_t chatId, int32_t storyId) {
    int64_t extra = stories().getStory(chatId, storyId, false);
    pending_[extra] = "story:" + std::to_string(chatId) + ":" +
                      std::to_string(storyId);
    return extra;
}

int64_t ApiWrap::getChatPinnedMessage(int64_t chatId) {
    Json req = obj("getChatPinnedMessage");
    req.set("chat_id", Json::makeInt(chatId));
    return td_.send(req);
}

int64_t ApiWrap::getChatMessageCalendar(int64_t chatId,
                                        const std::string &filterType,
                                        int64_t fromMessageId) {
    Json req = obj("getChatMessageCalendar");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("topic_id", messageTopic(0));
    req.set("filter", obj(filterType.c_str()));
    req.set("from_message_id", Json::makeInt(fromMessageId));
    return td_.send(req);
}

// Boxes-A: reportChat (td_api.tl:17706). The ReportChatResult comes
// back on this request's @extra; the caller (completion::ReportBoxState
// via main.cpp's applyUpdates) parses it — ApiWrap does not interpret
// the result here, it only sends.
int64_t ApiWrap::reportChat(int64_t chatId, const std::string &optionId,
                            const std::vector<int64_t> &messageIds,
                            const std::string &text) {
    Json req = obj("reportChat");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("option_id", Json::makeStr(optionId));
    Json ids = Json::makeArr();
    for (int64_t id : messageIds) ids.arr.push_back(Json::makeInt(id));
    req.set("message_ids", std::move(ids));
    req.set("text", Json::makeStr(text));
    return td_.send(req);
}

int64_t ApiWrap::reportChatPhoto(int64_t chatId, int32_t fileId,
                                 const std::string &reasonType,
                                 const std::string &text) {
    Json req = obj("reportChatPhoto");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("file_id", Json::makeInt(fileId));
    req.set("reason", obj(reasonType.c_str()));
    req.set("text", Json::makeStr(text));
    return td_.send(req);
}

int64_t ApiWrap::requestSavedAnimations() {
    int64_t extra = td_.send(obj("getSavedAnimations"));
    pending_[extra] = "savedAnimations";
    return extra;
}

int64_t ApiWrap::getSavedMessagesTopicHistory(int64_t topicId,
                                             int64_t fromMessageId,
                                             int limit) {
    Json req = obj("getSavedMessagesTopicHistory");
    req.set("saved_messages_topic_id", Json::makeInt(topicId));
    req.set("from_message_id", Json::makeInt(fromMessageId));
    req.set("offset", Json::makeInt(0));
    req.set("limit", Json::makeInt(limit));
    return td_.send(req);
}

int64_t ApiWrap::getForumTopic(int64_t chatId, int32_t forumTopicId) {
    Json req = obj("getForumTopic");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("forum_topic_id", Json::makeInt(forumTopicId));
    return td_.send(req);
}

int64_t ApiWrap::getChatEventLog(int64_t chatId, int64_t fromEventId,
                                 int limit) {
    Json filters = obj("chatEventLogFilters");
    filters.set("message_edits", Json::makeBool(true));
    filters.set("message_deletions", Json::makeBool(true));
    filters.set("message_pins", Json::makeBool(true));
    filters.set("member_joins", Json::makeBool(true));
    filters.set("member_leaves", Json::makeBool(true));
    filters.set("member_invites", Json::makeBool(true));
    filters.set("member_promotions", Json::makeBool(true));
    filters.set("member_restrictions", Json::makeBool(true));
    filters.set("member_tag_changes", Json::makeBool(true));
    filters.set("info_changes", Json::makeBool(true));
    filters.set("setting_changes", Json::makeBool(true));
    filters.set("invite_link_changes", Json::makeBool(true));
    filters.set("video_chat_changes", Json::makeBool(true));
    filters.set("forum_changes", Json::makeBool(true));
    filters.set("subscription_extensions", Json::makeBool(true));
    Json req = obj("getChatEventLog");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("query", Json::makeStr(""));
    req.set("from_event_id", Json::makeInt(fromEventId));
    req.set("limit", Json::makeInt(limit));
    req.set("filters", std::move(filters));
    req.set("user_ids", Json::makeArr());
    return td_.send(req);
}

// ---------------------------------------------------------------- sending
int64_t ApiWrap::sendText(int64_t chatId, const std::string &text,
                          const SendOptions &opts) {
    // Batch 5: scheduled and thread sends have no history echo (the
    // message lands in the scheduled list / the thread view from its
    // update), so they go out untracked.
    const bool noEcho = opts.scheduleDate != 0 || opts.sendWhenOnline ||
                        opts.threadId != 0 || opts.forumTopicId != 0;
    data::Session::LocalEcho echo;
    if (!noEcho) {
        echo = session_.insertLocalMessage(chatId, text, "Text");
        if (echo.tempId == 0) return 0;
    }
    Json preview = obj("linkPreviewOptions");
    preview.set("is_disabled", Json::makeBool(true));
    preview.set("url", Json::makeStr(""));
    preview.set("force_small_media", Json::makeBool(false));
    preview.set("force_large_media", Json::makeBool(false));
    preview.set("show_above_text", Json::makeBool(false));
    Json content = obj("inputMessageText");
    content.set("text", formattedText(text));
    content.set("link_preview_options", std::move(preview));
    content.set("clear_draft", Json::makeBool(opts.clearDraft));
    Json req = obj("sendMessage");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("topic_id", opts.forumTopicId != 0 ? forumTopicJson(opts.forumTopicId)
                                             : messageTopic(opts.threadId));
    req.set("reply_to", inputReplyTo(opts.replyToMessageId));
    req.set("options", sendOptions(opts, echo.sendingId));
    req.set("reply_markup", Json());
    req.set("input_message_content", std::move(content));
    if (noEcho) return td_.send(req);
    return trackSend(req, echo.sendingId);
}

int64_t ApiWrap::sendFormattedText(int64_t chatId, const std::string &plain,
                                   const Json &formatted,
                                   const SendOptions &opts) {
    const bool noEcho = opts.scheduleDate != 0 || opts.sendWhenOnline ||
                        opts.threadId != 0 || opts.forumTopicId != 0;
    data::Session::LocalEcho echo;
    if (!noEcho) {
        echo = session_.insertLocalMessage(chatId, plain, "Text");
        if (echo.tempId == 0) return 0;
    }
    Json preview = obj("linkPreviewOptions");
    preview.set("is_disabled", Json::makeBool(true));
    preview.set("url", Json::makeStr(""));
    preview.set("force_small_media", Json::makeBool(false));
    preview.set("force_large_media", Json::makeBool(false));
    preview.set("show_above_text", Json::makeBool(false));
    Json content = obj("inputMessageText");
    content.set("text", formatted);
    content.set("link_preview_options", std::move(preview));
    content.set("clear_draft", Json::makeBool(opts.clearDraft));
    Json req = obj("sendMessage");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("topic_id", opts.forumTopicId != 0 ? forumTopicJson(opts.forumTopicId)
                                             : messageTopic(opts.threadId));
    req.set("reply_to", inputReplyTo(opts.replyToMessageId));
    req.set("options", sendOptions(opts, echo.sendingId));
    req.set("reply_markup", Json());
    req.set("input_message_content", std::move(content));
    if (noEcho) return td_.send(req);
    return trackSend(req, echo.sendingId);
}

static std::string base64Of(const std::vector<uint8_t> &in) {
    static const char *t =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    size_t i = 0;
    for (; i + 2 < in.size(); i += 3) {
        uint32_t v = (uint32_t)in[i] << 16 | (uint32_t)in[i + 1] << 8 | in[i + 2];
        out += t[(v >> 18) & 63]; out += t[(v >> 12) & 63];
        out += t[(v >> 6) & 63]; out += t[v & 63];
    }
    if (i + 1 == in.size()) {
        uint32_t v = (uint32_t)in[i] << 16;
        out += t[(v >> 18) & 63]; out += t[(v >> 12) & 63]; out += "==";
    } else if (i + 2 == in.size()) {
        uint32_t v = (uint32_t)in[i] << 16 | (uint32_t)in[i + 1] << 8;
        out += t[(v >> 18) & 63]; out += t[(v >> 12) & 63];
        out += t[(v >> 6) & 63]; out += '=';
    }
    return out;
}

int64_t ApiWrap::sendVoiceNote(int64_t chatId, const std::string &path,
                               int durationSeconds,
                               const std::vector<uint8_t> &packedWaveform,
                               const SendOptions &opts) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) return 0;
    data::Session::LocalEcho echo =
        session_.insertLocalMessage(chatId, "[Voice message]", "Voice");
    if (echo.tempId == 0) return 0;
    Json file = obj("inputFileLocal");
    file.set("path", Json::makeStr(path));
    Json content = obj("inputMessageVoiceNote");
    content.set("voice_note", std::move(file));
    content.set("duration", Json::makeInt(durationSeconds));
    content.set("waveform", Json::makeStr(base64Of(packedWaveform)));
    content.set("caption", formattedText(""));
    content.set("self_destruct_type", Json());
    Json req = obj("sendMessage");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("topic_id", messageTopic(0));
    req.set("reply_to", inputReplyTo(opts.replyToMessageId));
    req.set("options", sendOptions(opts, echo.sendingId));
    req.set("reply_markup", Json());
    req.set("input_message_content", std::move(content));
    return trackSend(req, echo.sendingId);
}

int64_t ApiWrap::getChatAvailableMessageSenders(int64_t chatId) {
    Json req = obj("getChatAvailableMessageSenders");
    req.set("chat_id", Json::makeInt(chatId));
    int64_t extra = td_.send(req);
    pending_[extra] = "senders:" + std::to_string(chatId);
    return extra;
}

int64_t ApiWrap::setChatMessageSender(int64_t chatId, int64_t senderId,
                                      bool senderIsChat) {
    Json sender = obj(senderIsChat ? "messageSenderChat" : "messageSenderUser");
    sender.set(senderIsChat ? "chat_id" : "user_id", Json::makeInt(senderId));
    Json req = obj("setChatMessageSender");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("message_sender_id", std::move(sender));
    return td_.send(req);
}

int64_t ApiWrap::searchChatMessagesFrom(int64_t chatId,
                                        const std::string &query,
                                        int64_t senderUserId,
                                        int64_t fromMessageId, int limit) {
    Json req = obj("searchChatMessages");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("topic_id", messageTopic(0));
    req.set("query", Json::makeStr(query));
    if (senderUserId != 0) {
        Json sender = obj("messageSenderUser");
        sender.set("user_id", Json::makeInt(senderUserId));
        req.set("sender_id", std::move(sender));
    } else {
        req.set("sender_id", Json());
    }
    req.set("from_message_id", Json::makeInt(fromMessageId));
    req.set("offset", Json::makeInt(0));
    req.set("limit", Json::makeInt(limit));
    req.set("filter", obj("searchMessagesFilterEmpty"));
    return td_.send(req);
}

int64_t ApiWrap::sendFile(int64_t chatId, const std::string &path,
                          const std::string &caption, bool isPhoto,
                          const SendOptions &opts) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) return 0;
    data::Session::LocalEcho echo = session_.insertLocalMessage(
        chatId, caption.empty() ? (isPhoto ? "[Photo]" : "[File]") : caption,
        isPhoto ? "Photo" : "Document");
    if (echo.tempId == 0) return 0;
    Json content = isPhoto ? inputPhotoContent(path, caption)
                           : inputDocumentContent(path, caption);
    Json req = obj("sendMessage");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("topic_id", messageTopic(0));
    req.set("reply_to", inputReplyTo(opts.replyToMessageId));
    req.set("options", sendOptions(opts, echo.sendingId));
    req.set("reply_markup", Json());
    req.set("input_message_content", std::move(content));
    return trackSend(req, echo.sendingId);
}

int64_t ApiWrap::sendAlbum(int64_t chatId,
                           const std::vector<AlbumItemInput> &items,
                           const SendOptions &opts) {
    if (items.empty()) return 0;
    // Phase 1 — prepare: one local echo per item, then build every
    // input content. Any failure fails the whole album before any
    // network call (cancel-one-cancels-the-album).
    AlbumSend pipeline;
    std::vector<int64_t> tempIds;
    for (const AlbumItemInput &item : items) {
        pipeline.addItem(item);
        data::Session::LocalEcho echo = session_.insertLocalMessage(
            chatId,
            item.caption.empty()
                ? (item.isPhoto ? "[Photo]" : "[File]")
                : item.caption,
            item.isPhoto ? "Photo" : "Document");
        if (echo.tempId == 0) {
            pipeline.failItem(tempIds.size());
            break;
        }
        tempIds.push_back(echo.tempId);
    }
    for (size_t i = 0; i < items.size(); i++) {
        if (pipeline.state() != AlbumSend::State::Preparing) break;
        std::error_code ec;
        if (!std::filesystem::exists(items[i].path, ec)) {
            pipeline.failItem(i);
            break;
        }
        Json content = items[i].isPhoto
                           ? inputPhotoContent(items[i].path, items[i].caption)
                           : inputDocumentContent(items[i].path,
                                                  items[i].caption);
        pipeline.prepareItem(i, std::move(content));
    }
    if (pipeline.state() != AlbumSend::State::Ready) {
        for (int64_t tempId : tempIds)
            session_.failLocalMessage(tempId, "album preparation failed");
        return 0;
    }
    // Phase 2 — ONE sendMessageAlbum with all items. TDLib uploads the
    // inputFileLocal files internally as part of this single call (there
    // is no uploadFile in td_api.tl v1.8.71); if one upload fails, the
    // whole album fails and updateMessageSendFailed marks the echoes.
    Json contents = Json::makeArr();
    for (const AlbumSend::Item &it : pipeline.items())
        contents.push(it.content);
    Json req = obj("sendMessageAlbum");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("topic_id", messageTopic(0));
    req.set("reply_to", inputReplyTo(opts.replyToMessageId));
    req.set("options", sendOptions(opts, randomSendingId()));
    req.set("input_message_contents", std::move(contents));
    int64_t extra = td_.send(req);
    int64_t albumId = nextAlbumId_++;
    albums_[albumId] = AlbumRecord{chatId, tempIds};
    pending_[extra] = "album:" + std::to_string(albumId);
    pipeline.markSent();
    return extra;
}

int64_t ApiWrap::forwardMessages(int64_t chatId, int64_t fromChatId,
                                 const std::vector<int64_t> &messageIds,
                                 const SendOptions &opts, bool sendCopy,
                                 bool removeCaption) {
    if (messageIds.empty()) return 0;
    // Forwarded copies appear as new local echoes first (apiwrap.md
    // §3.9) — for messages already in the local window.
    const data::Chat *from = session_.chat(fromChatId);
    if (from) {
        for (int64_t id : messageIds) {
            for (const data::Message &m : from->messages) {
                if (m.id == id) {
                    session_.insertLocalMessage(chatId, m.text, m.kind);
                    break;
                }
            }
        }
    }
    Json ids = Json::makeArr();
    for (int64_t id : messageIds) ids.push(Json::makeInt(id));
    Json req = obj("forwardMessages");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("topic_id", messageTopic(0));
    req.set("from_chat_id", Json::makeInt(fromChatId));
    req.set("message_ids", std::move(ids));
    req.set("options", sendOptions(opts, randomSendingId()));
    req.set("send_copy", Json::makeBool(sendCopy));
    req.set("remove_caption", Json::makeBool(removeCaption));
    return td_.send(req);
}

int64_t ApiWrap::editMessageText(int64_t chatId, int64_t messageId,
                                 const std::string &text) {
    Json preview = obj("linkPreviewOptions");
    preview.set("is_disabled", Json::makeBool(true));
    preview.set("url", Json::makeStr(""));
    preview.set("force_small_media", Json::makeBool(false));
    preview.set("force_large_media", Json::makeBool(false));
    preview.set("show_above_text", Json::makeBool(false));
    Json content = obj("inputMessageText");
    content.set("text", formattedText(text));
    content.set("link_preview_options", std::move(preview));
    content.set("clear_draft", Json::makeBool(false));
    Json req = obj("editMessageText");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("message_id", Json::makeInt(messageId));
    req.set("reply_markup", Json());
    req.set("input_message_content", std::move(content));
    registerModifyRequest("edit:" + std::to_string(chatId) + ":" +
                          std::to_string(messageId));
    return td_.send(req);
}

int64_t ApiWrap::editMessageCaption(int64_t chatId, int64_t messageId,
                                    const std::string &caption) {
    Json req = obj("editMessageCaption");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("message_id", Json::makeInt(messageId));
    req.set("reply_markup", Json());
    req.set("caption", formattedText(caption));
    req.set("show_caption_above_media", Json::makeBool(false));
    registerModifyRequest("edit:" + std::to_string(chatId) + ":" +
                          std::to_string(messageId));
    return td_.send(req);
}

int64_t ApiWrap::editMessageMedia(int64_t chatId, int64_t messageId,
                                  const std::string &path, bool isPhoto,
                                  const std::string &caption) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) return 0;
    Json content = isPhoto ? inputPhotoContent(path, caption)
                           : inputDocumentContent(path, caption);
    Json req = obj("editMessageMedia");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("message_id", Json::makeInt(messageId));
    req.set("reply_markup", Json());
    req.set("input_message_content", std::move(content));
    registerModifyRequest("edit:" + std::to_string(chatId) + ":" +
                          std::to_string(messageId));
    return td_.send(req);
}

// ---------------------------------------------------------------- actions
int64_t ApiWrap::deleteMessages(int64_t chatId,
                                const std::vector<int64_t> &ids, bool revoke) {
    Json arr = Json::makeArr();
    for (int64_t id : ids) arr.push(Json::makeInt(id));
    Json req = obj("deleteMessages");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("message_ids", std::move(arr));
    req.set("revoke", Json::makeBool(revoke));
    registerModifyRequest("delete:" + std::to_string(chatId));
    return td_.send(req);
}

int64_t ApiWrap::deleteChatHistory(int64_t chatId, bool removeFromChatList,
                                   bool revoke) {
    return trackChatAction(
        td_.send(deleteChatHistoryRequest(chatId, removeFromChatList, revoke)),
        "delete-history:" + std::to_string(chatId));
}

int64_t ApiWrap::deleteChatMessagesBySender(int64_t chatId, int64_t senderId) {
    Json sender = obj("messageSenderUser");
    sender.set("user_id", Json::makeInt(senderId));
    Json req = obj("deleteChatMessagesBySender");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("sender_id", std::move(sender));
    registerModifyRequest("delete-sender:" + std::to_string(chatId));
    return td_.send(req);
}

int64_t ApiWrap::viewMessages(int64_t chatId, const std::vector<int64_t> &ids,
                              bool forceRead) {
    Json arr = Json::makeArr();
    for (int64_t id : ids) arr.push(Json::makeInt(id));
    Json req = obj("viewMessages");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("message_ids", std::move(arr));
    req.set("source", obj("messageSourceChatHistory"));
    req.set("force_read", Json::makeBool(forceRead));
    return td_.send(req);
}

int64_t ApiWrap::readAllChatMentions(int64_t chatId) {
    Json req = obj("readAllChatMentions");
    req.set("chat_id", Json::makeInt(chatId));
    return td_.send(req);
}

int64_t ApiWrap::pinChatMessage(int64_t chatId, int64_t messageId,
                                bool disableNotification, bool onlyForSelf) {
    Json req = obj("pinChatMessage");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("message_id", Json::makeInt(messageId));
    req.set("disable_notification", Json::makeBool(disableNotification));
    req.set("only_for_self", Json::makeBool(onlyForSelf));
    return td_.send(req);
}

int64_t ApiWrap::unpinChatMessage(int64_t chatId, int64_t messageId) {
    Json req = obj("unpinChatMessage");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("message_id", Json::makeInt(messageId));
    return td_.send(req);
}

int64_t ApiWrap::unpinAllChatMessages(int64_t chatId) {
    Json req = obj("unpinAllChatMessages");
    req.set("chat_id", Json::makeInt(chatId));
    return td_.send(req);
}

// Boxes-A: send one sticker / saved animation by file id. The local
// echo is a text row ("<emoji>" / "GIF") — the message content type
// is sticker/animation only once the server echo lands via
// updateMessageSendSucceeded, same as sendFile's echo behaviour.
int64_t ApiWrap::sendSticker(int64_t chatId, int32_t fileId,
                             const std::string &emoji) {
    data::Session::LocalEcho echo = session_.insertLocalMessage(
        chatId, emoji.empty() ? "[Sticker]" : emoji, "Text");
    if (echo.tempId == 0) return 0;
    Json file = obj("inputFileId");
    file.set("id", Json::makeInt(fileId));
    Json sticker = obj("inputSticker");
    sticker.set("sticker", std::move(file));
    sticker.set("thumbnail", Json());
    sticker.set("width", Json::makeInt(0));
    sticker.set("height", Json::makeInt(0));
    Json content = obj("inputMessageSticker");
    content.set("sticker", std::move(sticker));
    content.set("emoji", Json::makeStr(emoji));
    Json req = obj("sendMessage");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("topic_id", messageTopic(0));
    req.set("reply_to", inputReplyTo(0));
    req.set("options", sendOptions(SendOptions(), echo.sendingId));
    req.set("reply_markup", Json());
    req.set("input_message_content", std::move(content));
    return trackSend(req, echo.sendingId);
}

int64_t ApiWrap::sendAnimation(int64_t chatId, int32_t fileId) {
    data::Session::LocalEcho echo =
        session_.insertLocalMessage(chatId, "GIF", "Text");
    if (echo.tempId == 0) return 0;
    Json file = obj("inputFileId");
    file.set("id", Json::makeInt(fileId));
    Json anim = obj("inputAnimation");
    anim.set("animation", std::move(file));
    anim.set("thumbnail", Json());
    anim.set("added_sticker_file_ids", Json::makeArr());
    anim.set("duration", Json::makeInt(0));
    anim.set("width", Json::makeInt(0));
    anim.set("height", Json::makeInt(0));
    Json content = obj("inputMessageAnimation");
    content.set("animation", std::move(anim));
    content.set("caption", formattedText(""));
    content.set("show_caption_above_media", Json::makeBool(false));
    content.set("has_spoiler", Json::makeBool(false));
    Json req = obj("sendMessage");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("topic_id", messageTopic(0));
    req.set("reply_to", inputReplyTo(0));
    req.set("options", sendOptions(SendOptions(), echo.sendingId));
    req.set("reply_markup", Json());
    req.set("input_message_content", std::move(content));
    return trackSend(req, echo.sendingId);
}

int64_t ApiWrap::sendPrepared(int64_t chatId, Json req, const std::string &echoText) {
    data::Session::LocalEcho echo = session_.insertLocalMessage(chatId, echoText, "Text");
    if (echo.tempId == 0) return 0;
    bool reorder = false;
    if (const Json *o = req.find("options"))
        if (const Json *u = o->find("update_order_of_installed_sticker_sets")) reorder = u->asBool();
    Json opts = sendOptions(SendOptions(), echo.sendingId);
    opts.set("update_order_of_installed_sticker_sets", Json::makeBool(reorder));
    req.set("options", std::move(opts));
    return trackSend(req, echo.sendingId);
}

int64_t ApiWrap::sendChatAction(int64_t chatId, const std::string &actionType,
                                int32_t progress) {
    Json action = obj(actionType.c_str());
    // Uploading actions carry a progress percentage (td_api.tl:7374).
    if (actionType.rfind("chatActionUploading", 0) == 0)
        action.set("progress", Json::makeInt(progress));
    Json req = obj("sendChatAction");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("topic_id", messageTopic(0));
    req.set("business_connection_id", Json::makeStr(""));
    req.set("action", std::move(action));
    return td_.send(req);
}

int64_t ApiWrap::setChatDraftMessage(int64_t chatId, const std::string &text,
                                     int64_t replyToMessageId) {
    if (text.empty() && replyToMessageId == 0) {
        // Empty composer: clear the cloud draft (draft_message null).
        Json req = obj("setChatDraftMessage");
        req.set("chat_id", Json::makeInt(chatId));
        req.set("topic_id", messageTopic(0));
        req.set("draft_message", Json());
        return td_.send(req);
    }
    Json preview = obj("linkPreviewOptions");
    preview.set("is_disabled", Json::makeBool(true));
    preview.set("url", Json::makeStr(""));
    preview.set("force_small_media", Json::makeBool(false));
    preview.set("force_large_media", Json::makeBool(false));
    preview.set("show_above_text", Json::makeBool(false));
    Json content = obj("draftMessageContentText");
    content.set("text", formattedText(text));
    content.set("link_preview_options", std::move(preview));
    Json draft = obj("draftMessage");
    draft.set("reply_to", inputReplyTo(replyToMessageId));
    draft.set("date", Json::makeInt((int32_t)nowSeconds()));
    draft.set("content", std::move(content));
    draft.set("effect_id", Json::makeInt(0));
    draft.set("suggested_post_info", Json());
    Json req = obj("setChatDraftMessage");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("topic_id", messageTopic(0));
    req.set("draft_message", std::move(draft));
    return td_.send(req);
}

int64_t ApiWrap::getMessageLink(int64_t chatId, int64_t messageId,
                                bool forAlbum) {
    Json req = obj("getMessageLink");
    req.set("chat_id", Json::makeInt(chatId));
    req.set("message_id", Json::makeInt(messageId));
    req.set("media_timestamp", Json::makeInt(0));
    req.set("checklist_task_id", Json::makeInt(0));
    req.set("poll_option_id", Json::makeStr(""));
    req.set("for_album", Json::makeBool(forAlbum));
    req.set("in_message_thread", Json::makeBool(false));
    return td_.send(req);
}

int64_t ApiWrap::getLinkPreview(const std::string &text) {
    Json preview = obj("linkPreviewOptions");
    preview.set("is_disabled", Json::makeBool(false));
    preview.set("url", Json::makeStr(""));
    preview.set("force_small_media", Json::makeBool(false));
    preview.set("force_large_media", Json::makeBool(false));
    preview.set("show_above_text", Json::makeBool(false));
    Json req = obj("getLinkPreview");
    req.set("text", formattedText(text));
    req.set("link_preview_options", std::move(preview));
    return td_.send(req);
}

int64_t ApiWrap::getChatSponsoredMessages(int64_t chatId) {
    Json req = obj("getChatSponsoredMessages");
    req.set("chat_id", Json::makeInt(chatId));
    return td_.send(req);
}

// ------------------------------------------------- channels / contacts
int64_t ApiWrap::joinChat(int64_t chatId) {
    Json req = obj("joinChat");
    req.set("chat_id", Json::makeInt(chatId));
    return td_.send(req);
}

int64_t ApiWrap::leaveChat(int64_t chatId) {
    return trackChatAction(td_.send(leaveChatRequest(chatId)));
}

int64_t ApiWrap::setBio(const std::string &bio) {
    Json req = obj("setBio");
    req.set("bio", Json::makeStr(bio));
    return td_.send(req);
}

int64_t ApiWrap::getGroupsInCommon(int64_t userId, int64_t offsetChatId,
                                   int32_t limit) {
    Json req = obj("getGroupsInCommon");
    req.set("user_id", Json::makeInt(userId));
    req.set("offset_chat_id", Json::makeInt(offsetChatId));
    req.set("limit", Json::makeInt(limit));
    return td_.send(req);
}

int64_t ApiWrap::getContacts() {
    Json req = obj("getContacts");
    return td_.send(req);
}

int64_t ApiWrap::getUserProfilePhotos(int64_t userId, int32_t offset,
                                      int32_t limit) {
    Json req = obj("getUserProfilePhotos");
    req.set("user_id", Json::makeInt(userId));
    req.set("offset", Json::makeInt(offset));
    req.set("limit", Json::makeInt(limit));
    return td_.send(req);
}

int64_t ApiWrap::setSupergroupStickerSet(int64_t supergroupId,
                                         int64_t stickerSetId) {
    Json req = obj("setSupergroupStickerSet");
    req.set("supergroup_id", Json::makeInt(supergroupId));
    req.set("sticker_set_id", Json::makeInt(stickerSetId));
    return td_.send(req);
}

int64_t ApiWrap::getBlockedMessageSenders(const std::string &blockList,
                                          int32_t offset, int32_t limit) {
    // BlockList has two constructors: blockListMain and blockListStories.
    Json req = obj("getBlockedMessageSenders");
    req.set("block_list", obj(blockList.c_str()));
    req.set("offset", Json::makeInt(offset));
    req.set("limit", Json::makeInt(limit));
    return td_.send(req);
}

int64_t ApiWrap::setMessageSenderBlockList(int64_t senderId,
                                           const std::string &blockList) {
    Json sender = obj("messageSenderUser");
    sender.set("user_id", Json::makeInt(senderId));
    Json req = obj("setMessageSenderBlockList");
    req.set("sender_id", std::move(sender));
    // Empty blockList unblocks (null); otherwise blockListMain/Stories.
    req.set("block_list", blockList.empty() ? Json() : obj(blockList.c_str()));
    return td_.send(req);
}

// ---------------------------------------------------------------- updates
void ApiWrap::handleErrorResponse(const Json &error) {
    const Json *extra = error.find("@extra");
    int64_t ex = extra ? extra->asInt() : 0;
    std::string message = fieldStr(error, "message");
    auto pit = pending_.find(ex);
    if (pit != pending_.end()) {
        std::string tag = pit->second;
        pending_.erase(pit);
        if (tag.rfind("loadchats:", 0) == 0) {
            // 404 = every chat in the list is loaded (td_api.tl
            // loadChats): completion, not an error state. Any other
            // error just clears in-flight so scrolling can retry.
            bool archive = tag == "loadchats:archive";
            if (archive)
                loadChatsInFlightArchive_ = false;
            else
                loadChatsInFlightMain_ = false;
            if (fieldInt(error, "code") == 404) {
                if (archive)
                    chatsLoadedArchive_ = true;
                else
                    chatsLoadedMain_ = true;
            }
        } else if (tag.rfind("shared:", 0) == 0) {
            // Mark the tab loaded-with-error so the inspector shows
            // an honest error instead of spinning forever; switching
            // tab/chat re-requests (main.cpp guard).
            size_t c1 = tag.find(':', 7);
            if (c1 != std::string::npos) {
                int64_t chatId = std::stoll(tag.substr(7, c1 - 7));
                int tab = std::stoi(tag.substr(c1 + 1));
                session_.applySharedMediaError(chatId, tab, message);
            }
        } else if (tag.rfind("album:", 0) == 0) {
            int64_t albumId = std::stoll(tag.substr(6));
            auto ait = albums_.find(albumId);
            if (ait != albums_.end()) {
                for (int64_t tempId : ait->second.tempIds)
                    session_.failLocalMessage(tempId, message);
                albums_.erase(ait);
            }
        }
        return;
    }
    auto sit = pendingSends_.find(ex);
    if (sit != pendingSends_.end()) {
        int32_t sendingId = (int32_t)std::stol(sit->second);
        pendingSends_.erase(sit);
        session_.failLocalMessageBySendingId(sendingId, message);
    }
}

void ApiWrap::handleUpdates(const std::vector<Json> &updates,
                            int64_t openChatId) {
    for (const Json &u : updates) {
        std::string t = u.tdType();
        const Json *extra = u.find("@extra");
        int64_t ex = extra ? extra->asInt() : 0;

        // Tracked chat-list actions: settle the in-flight key and keep
        // the error text for the UI. The frame still flows on below.
        if (ex != 0 && (t == "ok" || t == "error")) {
            auto cit = chatActionExtras_.find(ex);
            if (cit != chatActionExtras_.end()) {
                if (!cit->second.empty()) clearModifyRequest(cit->second);
                if (t == "error") {
                    const Json *msg = u.find("message");
                    lastChatActionError =
                        msg ? msg->asString() : "Request failed";
                }
                chatActionExtras_.erase(cit);
            }
        }

        // Batch 2: getMessageLink answers for "Copy message link".
        if (ex != 0 && messageLinkExtras_.count(ex) &&
            (t == "messageLink" || t == "error")) {
            messageLinkExtras_.erase(ex);
            messageLinkResult_.ready = true;
            messageLinkResult_.ok = t == "messageLink";
            const Json *v = u.find(t == "messageLink" ? "link" : "message");
            messageLinkResult_.link = v ? v->asString() : std::string();
            continue;
        }
        // Batch 2: a failed history page still settles (an empty merge
        // bumps the page serial, so the view can ask again later).
        if (t == "error") {
            auto hit = pending_.find(ex);
            if (hit != pending_.end() &&
                hit->second.rfind("historypage:", 0) == 0) {
                std::string tag = hit->second;
                pending_.erase(hit);
                size_t c2 = tag.find(':', 12);
                int64_t chatId = std::stoll(tag.substr(c2 + 1));
                if (data::Chat *c = session_.chat(chatId)) c->historyPageSerial++;
                continue;
            }
        }

        if (t == "error") {
            // An info/settings request failed: record the error text
            // for the pane (it shows an honest error state) and drop
            // the pending tag so it is not retried silently.
            auto pit = pending_.find(ex);
            if (pit != pending_.end()) {
                const std::string &tag = pit->second;
                bool isInfoTag =
                    tag.rfind("fullinfo:", 0) == 0 ||
                    tag.rfind("members:", 0) == 0 ||
                    tag.rfind("stats:", 0) == 0 ||
                    tag.rfind("msgstats:", 0) == 0 ||
                    tag.rfind("joinreq:", 0) == 0 ||
                    tag.rfind("privacy:", 0) == 0 ||
                    tag.rfind("notif:", 0) == 0 ||
                    tag.rfind("common:", 0) == 0 ||
                    tag.rfind("similar:", 0) == 0 ||
                    tag.rfind("booststatus:", 0) == 0 ||
                    tag.rfind("albums:", 0) == 0 ||
                    tag.rfind("startransactions:", 0) == 0 ||
                    tag.rfind("pollvoters:", 0) == 0 || tag == "sessions" ||
                    tag == "blocked" || tag == "websites" ||
                    tag == "password" || tag == "archive" || tag == "ttl" ||
                    tag == "accountttl" || tag == "premium" ||
                    tag == "passkeys" || tag == "bizlinks" ||
                    tag == "bizbot" || tag == "savedtopics";
                if (isInfoTag) {
                    const Json *msg = u.find("message");
                    liveInfo_.lastError =
                        msg ? msg->asString() : "Request failed";
                    liveInfo_.lastErrorExtra = ex;
                    pending_.erase(pit);
                }
            }
            handleErrorResponse(u);
            continue;
        }
        if (t == "updateNewChat") {
            const Json *c = u.find("chat");
            if (c) session_.upsertChat(*c);
        } else if (t == "updateSecretChat") {
            // Secret chat state changed (Pending -> Ready / Closed).
            session_.applySecretChatUpdate(u);
        } else if (t == "updateChatTitle") {
            session_.setChatTitle(fieldInt(u, "chat_id"),
                                  fieldStr(u, "title"));
        } else if (t == "updateChatLastMessage") {
            const Json *lm = u.find("last_message");
            const Json *pos = u.find("positions");
            if (lm && pos)
                session_.applyLastMessage(fieldInt(u, "chat_id"), *lm, *pos);
        } else if (t == "updateChatPosition") {
            const Json *p = u.find("position");
            if (p) session_.applyChatPosition(fieldInt(u, "chat_id"), *p);
        } else if (t == "updateChatIsMarkedAsUnread") {
            const Json *mu = u.find("is_marked_as_unread");
            session_.setChatMarkedUnread(fieldInt(u, "chat_id"),
                                         mu ? mu->asInt(0) != 0 : false);
        } else if (t == "updateChatNotificationSettings") {
            const Json *ns = u.find("notification_settings");
            if (ns)
                session_.applyChatNotificationSettings(
                    fieldInt(u, "chat_id"), *ns);
        } else if (t == "updateChatReadInbox") {
            session_.applyChatReadInbox(fieldInt(u, "chat_id"),
                                        fieldInt(u, "last_read_inbox_message_id"),
                                        (int)fieldInt(u, "unread_count"));
        } else if (t == "updateChatReadOutbox") {
            session_.applyChatReadOutbox(
                fieldInt(u, "chat_id"),
                fieldInt(u, "last_read_outbox_message_id"));
        } else if (t == "updateChatUnreadMentionCount") {
            session_.setUnreadMentions(
                fieldInt(u, "chat_id"),
                (int)fieldInt(u, "unread_mention_count"));
        } else if (t == "updateChatUnreadReactionCount") {
            session_.setUnreadReactions(
                fieldInt(u, "chat_id"),
                (int)fieldInt(u, "unread_reaction_count"));
        } else if (t == "updatePoll") {
            // Batch 5: fresh results / close state for every loaded
            // copy of the poll.
            if (const Json *p = u.find("poll")) session_.applyPollUpdate(*p);
        } else if (t == "updateChatHasScheduledMessages") {
            session_.setHasScheduledMessages(
                fieldInt(u, "chat_id"), [&] { const Json *h = u.find("has_scheduled_messages"); return h && h->asBool(); }());
        } else if (t == "updateChatUnreadPollVoteCount") {
            session_.setUnreadPollVotes(
                fieldInt(u, "chat_id"),
                (int)fieldInt(u, "unread_poll_vote_count"));
        } else if (t == "updateChatDraftMessage") {
            const Json *dm = u.find("draft_message");
            if (dm && !dm->isNull())
                session_.applyCloudDraft(fieldInt(u, "chat_id"), *dm);
            else
                session_.clearCloudDraft(fieldInt(u, "chat_id"));
        } else if (t == "updateChatFolders") {
            const Json *folders = u.find("chat_folders");
            if (folders && folders->isArray()) {
                for (const Json &info : folders->arr) {
                    int32_t id = (int32_t)fieldInt(info, "id");
                    int64_t e2 = chatFilters().getChatFolder(id);
                    pending_[e2] = "folder:" + std::to_string(id);
                }
            }
        } else if (t == "updateUser") {
            const Json *user = u.find("user");
            if (user) session_.applyUser(*user);
        } else if (t == "updateUserStatus") {
            const Json *st = u.find("status");
            if (st) session_.applyUserStatus(fieldInt(u, "user_id"), *st);
        } else if (t == "updateOption") {
            const Json *value = u.find("value");
            if (value) session_.applyOption(fieldStr(u, "name"), *value);
        } else if (t == "updateFile") {
            // Download/upload progress: mirrored into the Session (file
            // progress map + matching loaded messages) and on to the
            // streaming loader via the FileUpdated event.
            session_.applyFileUpdate(u);
        } else if (t == "updateChatPermissions") {
            if (const Json *p = u.find("permissions"))
                session_.applyChatPermissions(fieldInt(u, "chat_id"), *p);
        } else if (t == "updateChatMessageSender") {
            const Json *ms = u.find("message_sender_id");
            session_.applyChatMessageSender(fieldInt(u, "chat_id"),
                                            ms ? *ms : Json());
        } else if (t == "updateSupergroup") {
            if (const Json *sg = u.find("supergroup"))
                session_.applySupergroup(*sg);
        } else if (t == "updateBasicGroup") {
            if (const Json *bg = u.find("basic_group"))
                session_.applyBasicGroup(*bg);
        } else if (t == "updateSupergroupFullInfo") {
            if (const Json *fi = u.find("supergroup_full_info"))
                session_.applySupergroupFullInfo(fieldInt(u, "supergroup_id"),
                                                 *fi);
        } else if (t == "chatMessageSenders") {
            auto it = pending_.find(ex);
            if (it != pending_.end() && it->second.rfind("senders:", 0) == 0) {
                int64_t chatId = std::stoll(it->second.substr(8));
                pending_.erase(it);
                session_.applyChatMessageSenders(chatId, u);
            }
        } else if (t == "foundChatMessages") {
            auto it = pending_.find(ex);
            if (it != pending_.end() &&
                it->second.rfind("shared:", 0) == 0) {
                std::string tag = it->second;
                pending_.erase(it);
                // "shared:<chatId>:<tab>"
                size_t c1 = tag.find(':', 7);
                if (c1 != std::string::npos) {
                    int64_t chatId = std::stoll(tag.substr(7, c1 - 7));
                    int tab = std::stoi(tag.substr(c1 + 1));
                    const Json *msgs = u.find("messages");
                    if (msgs) session_.applySharedMedia(chatId, tab, *msgs);
                }
            }
        } else if (t == "updateNewMessage") {
            const Json *m = u.find("message");
            if (m) {
                session_.applyNewMessage(
                    *m, openChatId != 0 &&
                            fieldInt(*m, "chat_id") == openChatId);
            }
        } else if (t == "updateMessageContent") {
            const Json *nc = u.find("new_content");
            if (nc)
                session_.applyMessageContent(fieldInt(u, "chat_id"),
                                             fieldInt(u, "message_id"), *nc);
        } else if (t == "updateMessageInteractionInfo") {
            // Reactions landed (own send or someone else's):
            // interaction_info carries the fresh reaction list.
            const Json *info = u.find("interaction_info");
            if (info)
                session_.applyMessageReactions(fieldInt(u, "chat_id"),
                                               fieldInt(u, "message_id"),
                                               *info);
        } else if (t == "updateMessageEdited") {
            session_.applyMessageEdited(fieldInt(u, "chat_id"),
                                        fieldInt(u, "message_id"), Json());
        } else if (t == "updateMessageIsPinned") {
            // Boxes-A: pin/unpin echo (td_api.tl:11705). Flips the
            // window message's isPinned so the menu flips with it;
            // the pinned bar is HistoryState-owned and is cleared by
            // main.cpp when the unpinned id matches the bar.
            const Json *pinned = u.find("is_pinned");
            session_.applyMessageIsPinned(
                fieldInt(u, "chat_id"), fieldInt(u, "message_id"),
                pinned ? pinned->asInt(0) != 0 : false);
        } else if (t == "updateDeleteMessages") {
            const Json *ids = u.find("message_ids");
            if (ids && ids->isArray()) {
                std::vector<int64_t> v;
                for (const Json &idv : ids->arr) v.push_back(idv.asInt());
                session_.applyDeleteMessages(fieldInt(u, "chat_id"), v);
            }
        } else if (t == "updateMessageSendSucceeded") {
            const Json *m = u.find("message");
            if (m) {
                int32_t sid = session_.applyMessageSendSucceeded(
                    fieldInt(u, "old_message_id"), *m);
                if (sid != 0) forgetSend(sid);
            }
        } else if (t == "updateMessageSendFailed") {
            const Json *m = u.find("message");
            const Json *err = u.find("error");
            if (m && err) {
                int32_t sid = session_.applyMessageSendFailed(
                    fieldInt(u, "old_message_id"), *m, *err);
                if (sid != 0) forgetSend(sid);
            }
        } else if (t == "chats") {
            auto it = pending_.find(ex);
            if (it != pending_.end() && it->second == "chats") {
                pending_.erase(it);
                const Json *ids = u.find("chat_ids");
                if (ids && ids->isArray()) {
                    for (const Json &idv : ids->arr) {
                        int64_t e2 = requestChat(idv.asInt());
                        pending_[e2] = "chat";
                    }
                }
            } else if (it != pending_.end() &&
                       it->second.rfind("common:", 0) == 0) {
                liveInfo_.groupsInCommon = u;
                pending_.erase(it);
            } else if (it != pending_.end() &&
                       it->second.rfind("similar:", 0) == 0) {
                liveInfo_.similarChats = u;
                pending_.erase(it);
            }
        } else if (t == "chat") {
            auto it = pending_.find(ex);
            if (it != pending_.end() && it->second == "chat") {
                pending_.erase(it);
                session_.upsertChat(u);
            }
        } else if (t == "messages") {
            auto it = pending_.find(ex);
            if (it != pending_.end()) {
                std::string tag = it->second;
                pending_.erase(it);
                const Json *arr = u.find("messages");
                if (tag.rfind("history:", 0) == 0) {
                    int64_t chatId = std::stoll(tag.substr(8));
                    if (arr) session_.applyHistoryPage(chatId, *arr);
                } else if (tag.rfind("historypage:", 0) == 0) {
                    int dir = tag[12] - '0';
                    int64_t chatId = std::stoll(tag.substr(14));
                    using Dir = data::Session::HistoryDir;
                    Dir d = dir == 0   ? Dir::Older
                            : dir == 1 ? Dir::Newer
                            : dir == 2 ? Dir::Around
                                       : Dir::Latest;
                    session_.mergeHistoryPage(
                        chatId, arr ? *arr : Json::makeArr(), d);
                } else if (tag.rfind("album:", 0) == 0) {
                    int64_t albumId = std::stoll(tag.substr(6));
                    auto ait = albums_.find(albumId);
                    if (ait != albums_.end() && arr) {
                        std::vector<int64_t> serverIds;
                        for (const Json &m : arr->arr)
                            serverIds.push_back(fieldInt(m, "id"));
                        session_.adoptEchoIds(ait->second.chatId,
                                              ait->second.tempIds, serverIds);
                        albums_.erase(ait);
                    }
                }
            }
        } else if (t == "message") {
            // sendMessage echo (also delivered via updateNewMessage) and
            // getMessage / getChatPinnedMessage / getChatMessageByDate
            // responses: match by sending_id when it is a send echo.
            if (session_.applySentMessageResponse(u)) pendingSends_.erase(ex);
        } else if (t == "stickerSet") {
            session_.setStickerSet(u);
        } else if (t == "animations") {
            // Boxes-A: getSavedAnimations response (tagged
            // "savedAnimations" in requestSavedAnimations).
            auto it = pending_.find(ex);
            if (it != pending_.end() && it->second == "savedAnimations") {
                pending_.erase(it);
                session_.setSavedAnimations(u);
            }
        } else if (t == "chatFolder") {
            auto it = pending_.find(ex);
            if (it != pending_.end() && it->second.rfind("folder:", 0) == 0)
                pending_.erase(it);
            session_.applyChatFolder(u);
        } else if (t == "story") {
            auto it = pending_.find(ex);
            if (it != pending_.end() && it->second.rfind("story:", 0) == 0) {
                std::string tag = it->second;
                pending_.erase(it);
                size_t c1 = tag.find(':', 6);
                if (c1 != std::string::npos) {
                    int64_t chatId = std::stoll(tag.substr(6, c1 - 6));
                    session_.applyStory(chatId, u);
                }
            }
        } else if (t == "chatActiveStories") {
            session_.applyActiveStories(fieldInt(u, "chat_id"), u);
        } else if (t == "updateChatActiveStories") {
            // Batch 4: the strip is driven by this update (TDLib sends
            // it for every chat with active stories after loadActiveStories).
            if (const Json *as = u.find("active_stories"))
                session_.applyActiveStories(fieldInt(*as, "chat_id"), *as);
        } else if (t == "updateStoryDeleted") {
            session_.removeStory(fieldInt(u, "story_poster_chat_id"),
                                 (int32_t)fieldInt(u, "story_id"));
        } else if (t == "userFullInfo") {
            auto it = pending_.find(ex);
            if (it != pending_.end() &&
                it->second.rfind("fullinfo:user:", 0) == 0) {
                int64_t userId =
                    std::stoll(it->second.substr(15));
                pending_.erase(it);
                session_.setPeerFull(
                    profile::peerFullFromUserFullInfo(userId, u));
            }
        } else if (t == "supergroupFullInfo") {
            auto it = pending_.find(ex);
            if (it != pending_.end() &&
                it->second.rfind("fullinfo:sg:", 0) == 0) {
                int64_t chatId = std::stoll(it->second.substr(13));
                pending_.erase(it);
                session_.setPeerFull(
                    profile::peerFullFromSupergroupFullInfo(chatId, u));
            }
        } else if (t == "basicGroupFullInfo") {
            auto it = pending_.find(ex);
            if (it != pending_.end() &&
                it->second.rfind("fullinfo:bg:", 0) == 0) {
                int64_t chatId = std::stoll(it->second.substr(13));
                pending_.erase(it);
                session_.setPeerFull(
                    profile::peerFullFromBasicGroupFullInfo(chatId, u));
                // Basic groups have no getSupergroupMembers: the
                // member list arrives inside basicGroupFullInfo
                // (td_api.tl:3492, members:vector<chatMember>).
                const Json *arr = u.find("members");
                if (arr && arr->isArray()) {
                    std::vector<data::Member> members;
                    for (const Json &m : arr->arr)
                        members.push_back(
                            profile::memberFromChatMember(m, session_));
                    session_.setMembers(chatId, std::move(members),
                                        (int64_t)arr->arr.size());
                }
            }
        } else if (t == "chatMembers") {
            auto it = pending_.find(ex);
            if (it != pending_.end()) {
                std::string tag = it->second;
                pending_.erase(it);
                if (tag.rfind("members:", 0) == 0) {
                    int64_t chatId = std::stoll(tag.substr(8));
                    std::vector<data::Member> members;
                    const Json *arr = u.find("members");
                    if (arr && arr->isArray())
                        for (const Json &m : arr->arr)
                            members.push_back(
                                profile::memberFromChatMember(m, session_));
                    session_.setMembers(chatId, std::move(members),
                                        fieldInt(u, "total_count"));
                } else if (tag.rfind("pollvoters:", 0) == 0) {
                    // "pollvoters:<chatId>:<msgId>:<optionId>"
                    liveInfo_.pollVoters = u;
                    size_t c1 = tag.find(':', 11);
                    size_t c2 = c1 == std::string::npos
                                    ? std::string::npos
                                    : tag.find(':', c1 + 1);
                    if (c1 != std::string::npos &&
                        c2 != std::string::npos) {
                        liveInfo_.pollVotersChatId =
                            std::stoll(tag.substr(11, c1 - 11));
                        liveInfo_.pollVotersMessageId =
                            std::stoll(tag.substr(c1 + 1, c2 - c1 - 1));
                        liveInfo_.pollVotersOptionId =
                            std::stoi(tag.substr(c2 + 1));
                    }
                }
            }
        } else if (t == "chatStatistics") {
            auto it = pending_.find(ex);
            if (it != pending_.end() &&
                it->second.rfind("stats:", 0) == 0) {
                int64_t chatId = std::stoll(it->second.substr(6));
                pending_.erase(it);
                // Chart titles in the note's order (info.md §10):
                // channel 12, group 8.
                static const std::vector<std::string> kChannelTitles = {
                    "Member count", "Joins", "Mutes", "Views by hour",
                    "Views by source", "Joins by source", "Language",
                    "Message interactions", "Instant View interactions",
                    "Reactions by emotion", "Story interactions",
                    "Story reactions"};
                static const std::vector<std::string> kGroupTitles = {
                    "Member count", "Joins", "Joins by source", "Language",
                    "Message content", "Actions", "Activity by day",
                    "Activity by week"};
                const data::Chat *chat = session_.chat(chatId);
                const std::vector<std::string> &titles =
                    (chat && chat->kind == "Channel") ? kChannelTitles
                                                      : kGroupTitles;
                session_.setChatStatistics(
                    chatId,
                    profile::statisticsFromChatStatistics(u, titles));
            }
        } else if (t == "messageStatistics") {
            auto it = pending_.find(ex);
            if (it != pending_.end() &&
                it->second.rfind("msgstats:", 0) == 0) {
                int64_t chatId = std::stoll(it->second.substr(9));
                pending_.erase(it);
                session_.setChatStatistics(
                    chatId, profile::statisticsFromMessageStatistics(u));
            }
        } else if (t == "chatJoinRequests") {
            auto it = pending_.find(ex);
            if (it != pending_.end() &&
                it->second.rfind("joinreq:", 0) == 0) {
                liveInfo_.joinRequestsChatId =
                    std::stoll(it->second.substr(8));
                liveInfo_.joinRequests = u;
                pending_.erase(it);
            }
        } else if (t == "sessions") {
            auto it = pending_.find(ex);
            if (it != pending_.end() && it->second == "sessions") {
                liveInfo_.sessions = u;
                pending_.erase(it);
            }
        } else if (t == "messageSenders") {
            auto it = pending_.find(ex);
            if (it != pending_.end() && it->second == "blocked") {
                liveInfo_.blocked = u;
                pending_.erase(it);
            }
        } else if (t == "connectedWebsites") {
            auto it = pending_.find(ex);
            if (it != pending_.end() && it->second == "websites") {
                liveInfo_.websites = u;
                pending_.erase(it);
            }
        } else if (t == "passwordState") {
            auto it = pending_.find(ex);
            if (it != pending_.end() && it->second == "password") {
                liveInfo_.passwordState = u;
                pending_.erase(it);
            }
        } else if (t == "userPrivacySettingRules") {
            auto it = pending_.find(ex);
            if (it != pending_.end() &&
                it->second.rfind("privacy:", 0) == 0) {
                liveInfo_.privacyRulesSetting = it->second.substr(8);
                liveInfo_.privacyRules = u;
                pending_.erase(it);
            }
        } else if (t == "scopeNotificationSettings") {
            auto it = pending_.find(ex);
            if (it != pending_.end() && it->second.rfind("notif:", 0) == 0) {
                liveInfo_.scopeSettingsScope = it->second.substr(6);
                liveInfo_.scopeNotificationSettings = u;
                pending_.erase(it);
            }
        } else if (t == "archiveChatListSettings") {
            auto it = pending_.find(ex);
            if (it != pending_.end() && it->second == "archive") {
                liveInfo_.archiveSettings = u;
                pending_.erase(it);
            }
        } else if (t == "messageAutoDeleteTime") {
            auto it = pending_.find(ex);
            if (it != pending_.end() && it->second == "ttl") {
                liveInfo_.defaultTtl = u;
                pending_.erase(it);
            }
        } else if (t == "accountTtl") {
            auto it = pending_.find(ex);
            if (it != pending_.end() && it->second == "accountttl") {
                liveInfo_.accountTtl = u;
                pending_.erase(it);
            }
        } else if (t == "premiumState") {
            auto it = pending_.find(ex);
            if (it != pending_.end() && it->second == "premium") {
                liveInfo_.premiumState = u;
                pending_.erase(it);
            }
        } else if (t == "passkeys") {
            auto it = pending_.find(ex);
            if (it != pending_.end() && it->second == "passkeys") {
                liveInfo_.passkeys = u;
                pending_.erase(it);
            }
        } else if (t == "businessChatLinks") {
            auto it = pending_.find(ex);
            if (it != pending_.end() && it->second == "bizlinks") {
                liveInfo_.businessChatLinks = u;
                pending_.erase(it);
            }
        } else if (t == "businessConnectedBotInfo") {
            auto it = pending_.find(ex);
            if (it != pending_.end() && it->second == "bizbot") {
                liveInfo_.businessBot = u;
                pending_.erase(it);
            }
        } else if (t == "chatBoostStatus") {
            auto it = pending_.find(ex);
            if (it != pending_.end() &&
                it->second.rfind("booststatus:", 0) == 0) {
                liveInfo_.boostStatus = u;
                pending_.erase(it);
            }
        } else if (t == "storyAlbums") {
            auto it = pending_.find(ex);
            if (it != pending_.end() &&
                it->second.rfind("albums:", 0) == 0) {
                liveInfo_.storyAlbums = u;
                pending_.erase(it);
            }
        } else if (t == "starTransactions") {
            auto it = pending_.find(ex);
            if (it != pending_.end() &&
                it->second.rfind("startransactions:", 0) == 0) {
                if (it->second.find("Incoming") != std::string::npos)
                    liveInfo_.starTransactionsIn = u;
                else
                    liveInfo_.starTransactionsOut = u;
                pending_.erase(it);
            }
        } else if (t == "updateSavedMessagesTopic") {
            const Json *topic = u.find("topic");
            if (topic)
                session_.addSavedTopic(profile::savedTopicFromTl(*topic));
        } else if (t == "ok") {
            auto it = pending_.find(ex);
            if (it != pending_.end() &&
                it->second.rfind("loadchats:", 0) == 0) {
                bool archive = it->second == "loadchats:archive";
                pending_.erase(it);
                if (archive)
                    loadChatsInFlightArchive_ = false;
                else
                    loadChatsInFlightMain_ = false;
                // More may remain (TDLib may load fewer than the
                // limit): chain the next page until the 404.
                loadChatsPage(archive, 100);
            } else if (it != pending_.end() && it->second == "savedtopics") {
                pending_.erase(it);  // topics arrive via updates
            }
        }
        // "error" responses are handled above; authorization updates are
        // consumed by TdClient; everything else is ignored in this
        // tranche (P2/P3 features fold their responses into the Session
        // as their UI lands).
    }
}

}  // namespace telim
