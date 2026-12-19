// Telim — history/: message list + composer. See history.h for the
// spec, the composer-location correction, and the model gaps.
// Fresh code on CUI v1.5.0; no tdesktop code.

#include "ui/history.h"
#include "ui/history_view.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <unordered_map>

#include <cui/cui_icons.h>

#include "tdlib_client.h"
#include "ui/chat_helpers.h"
#include "ui/completion.h"
#include "ui/fluid/theme.h"
#include "ui/fluid_assets.h"
#include "ui/inline_bots.h"
#include "ui/kit.h"
#include "ui/menu.h"
#include "ui/i18n.h"

extern "C" int cui__text_field(cui_ctx *ui, cui_id id, char *buf, size_t cap,
                               const cui_input_opts *o, bool multiline,
                               int style, const char *search_icon);

namespace telim::history {

namespace {

std::string truncate(const std::string &s, size_t maxLen) {
    if (s.size() <= maxLen) return s;
    if (maxLen <= 3) return "...";
    return s.substr(0, maxLen - 3) + "...";
}

// Local-midnight day number for a unix timestamp (DST-safe enough for
// labels: the difference of two midnights is rounded to whole days).
long dayNumber(int64_t unixSeconds) {
    std::time_t t = (std::time_t)unixSeconds;
    std::tm local = *std::localtime(&t);
    local.tm_hour = 0;
    local.tm_min = 0;
    local.tm_sec = 0;
    local.tm_isdst = -1;
    std::time_t midnight = std::mktime(&local);
    return (long)(midnight / 86400);
}

std::string weekdayName(int64_t unixSeconds) {
    std::time_t t = (std::time_t)unixSeconds;
    std::tm local = *std::localtime(&t);
    char buf[32];
    std::strftime(buf, sizeof buf, "%A", &local);
    return buf;
}

std::string fullDate(int64_t unixSeconds) {
    std::time_t t = (std::time_t)unixSeconds;
    std::tm local = *std::localtime(&t);
    char buf[64];
    std::strftime(buf, sizeof buf, "%e %b %Y", &local);
    std::string out = buf;
    if (!out.empty() && out[0] == ' ') out.erase(out.begin());
    return out;
}

void text(cui_ctx *ui, const char *s, cui_font font, float size,
          cui_color color, bool nowrap, cui_size width) {
    cui_text_opts o{};
    o.font = font;
    o.size = size;
    o.color = color;
    o.nowrap = nowrap;
    o.width = width;
    cui_text_ex(ui, s, &o);
}



// Media attachment row for one message (P2 media tranche). Drawn
// above the text bubble; the caption (if any) becomes the bubble
// text, so a photo without a caption shows no bubble at all.

// ---- batch 3 composer helpers ------------------------------------------

// CUI v1.5.0 has no public bare (borderless) text area, and no API for
// the text selection; both exist inside the library. Telim pins CUI to
// v1.5.0 (CMakeLists.txt), so the composer uses them directly:
//  - cui__text_field with style 1 (CUI__FIELD_BARE) draws the text area
//    without its own box, so it sits inside the Fluid field;
//  - the field's cui_edit_state starts with `int cursor, anchor` (byte
//    offsets), read through cui_state to wrap the selection for the
//    formatting shortcuts. Revisit both when bumping CUI.
struct EditSelection {
    int cursor, anchor;
};

struct RoundPaint {
    enum Kind { Send, MicInline, MicHeld, Countdown } kind = Send;
    bool dark = false;
    char label[16] = "";
};

void paintRound(cui_ctx *ui, cui_rect r, void *user) {
    const RoundPaint *p = static_cast<const RoundPaint *>(user);
    const ::fluid::FluidPalette &fp = ::fluid::fluid_palette(p->dark);
    float cx = r.x + r.w * 0.5f, cy = r.y + r.h * 0.5f;
    auto col = [](uint32_t c) { return CUI_RGB(c); };
    switch (p->kind) {
        case RoundPaint::MicInline:
            cui_draw_icon(ui, CUI_ICON_MIC, r, 20, col(fp.secondary));
            break;
        case RoundPaint::MicHeld:
            cui_draw_circle(ui, cui_vec2{cx, cy}, r.w * 0.5f, col(fp.accent));
            cui_draw_icon(ui, CUI_ICON_MIC, r, 22, col(fp.accentText));
            break;
        case RoundPaint::Send:
            cui_draw_circle(ui, cui_vec2{cx, cy}, r.w * 0.5f, col(fp.accent));
            cui_draw_icon(ui, CUI_ICON_SEND, r, 20, col(fp.accentText));
            break;
        case RoundPaint::Countdown: {
            cui_draw_circle(ui, cui_vec2{cx, cy}, r.w * 0.5f, col(fp.field));
            cui_text_metrics m = cui_measure_text(ui, CUI_FONT_MEDIUM, 13,
                                                  p->label, (int)std::strlen(p->label));
            cui_draw_text(ui, CUI_FONT_MEDIUM, 13,
                          cui_vec2{cx - m.width * 0.5f, cy - 8},
                          col(fp.secondary), p->label, (int)std::strlen(p->label));
            break;
        }
    }
}

struct RecordPaint {
    static constexpr int kBars = 90;
    bool dark = false;
    bool locked = false;
    bool blink = false;
    float cancel = 0;  // 0..1 slide-to-cancel progress
    char timer[16] = "";
    int count = 0;
    float levels[kBars] = {};
};

void paintRecording(cui_ctx *ui, cui_rect r, void *user) {
    const RecordPaint *p = static_cast<const RecordPaint *>(user);
    const ::fluid::FluidPalette &fp = ::fluid::fluid_palette(p->dark);
    float cy = r.y + r.h * 0.5f;
    if (p->blink)
        cui_draw_circle(ui, cui_vec2{r.x + 6, cy}, 5, CUI_RGB(fp.danger));
    cui_draw_text(ui, CUI_FONT_MEDIUM, 13, cui_vec2{r.x + 18, cy - 9},
                  CUI_RGB(fp.text), p->timer, (int)std::strlen(p->timer));
    // Live waveform: newest bar on the right.
    const char *hint = p->locked ? "Recording · locked" : "‹  Slide left to cancel · drag up to lock";
    cui_text_metrics hm = cui_measure_text(ui, CUI_FONT_BODY, 12, hint, (int)std::strlen(hint));
    float waveL = r.x + 70, waveR = r.x + r.w - hm.width - 24;
    if (waveR - waveL < 40) waveR = r.x + r.w - 8;
    float step = 4;
    int slots = (int)((waveR - waveL) / step);
    for (int i = 0; i < slots; i++) {
        int li = p->count - slots + i;
        float v = li >= 0 ? p->levels[li] : 0.0f;
        float h = 3 + std::min(1.0f, v * 1.6f) * 26;
        cui_draw_rect(ui, cui_rect{waveL + i * step, cy - h * 0.5f, 2.5f, h},
                      CUI_CORNERS(1.2f), CUI_RGB(fp.accent));
    }
    if (waveR < r.x + r.w - 8) {
        cui_color hc = CUI_RGB(p->cancel > 0.5f ? fp.danger : fp.muted);
        cui_draw_text(ui, CUI_FONT_BODY, 12,
                      cui_vec2{r.x + r.w - hm.width - 8 - p->cancel * 30, cy - 8},
                      hc, hint, (int)std::strlen(hint));
    }
}

}  // namespace

composer::Rights rightsFor(const data::Chat &chat) {
    composer::Rights r;
    r.kind = chat.kind;
    r.canSendBasic = chat.canSendBasic;
    r.member = static_cast<composer::Member>(
        std::clamp(chat.memberStatus, 0, 6));
    r.canPostMessages = chat.canPostMessages;
    r.memberCanSendBasic = chat.memberCanSendBasic;
    r.restrictedUntil = chat.restrictedUntil;
    r.slowModeDelay = chat.slowModeDelay;
    r.slowModeExpiresAt = chat.slowModeExpiresAt;
    r.muted = chat.mute == data::Chat::Mute::Muted;
    return r;
}

namespace {
}  // namespace

std::string formatDayLabel(int64_t unixSeconds, int64_t nowUnixSeconds) {
    if (unixSeconds <= 0) return "";
    long daysAgo = dayNumber(nowUnixSeconds) - dayNumber(unixSeconds);
    if (daysAgo == 0) return i18n::tr("lng_today");
    if (daysAgo == 1) return i18n::tr("lng_yesterday");
    // Batch 11: other languages name the day / date from the pack.
    const std::string &lang = i18n::current().id;
    if (!lang.empty() && lang != "en") {
        std::time_t tt = (std::time_t)unixSeconds;
        std::tm tm = *std::localtime(&tt);
        if (daysAgo > 1 && daysAgo < 7) return i18n::weekdayName((tm.tm_wday + 6) % 7);
        return i18n::formatDate(unixSeconds, nowUnixSeconds);
    }
    if (daysAgo > 1 && daysAgo < 7) return weekdayName(unixSeconds);
    return fullDate(unixSeconds);
}

std::string formatDayLabel(int64_t unixSeconds) {
    return formatDayLabel(unixSeconds, (int64_t)std::time(nullptr));
}

std::string statusTextFor(const data::Message &message) {
    switch (message.status) {
        case data::Message::Status::Sending: return i18n::tr("telim_status_sending");
        case data::Message::Status::Sent: return i18n::tr("telim_status_sent");
        case data::Message::Status::Read: return i18n::tr("telim_status_read");
        case data::Message::Status::Failed:
            return message.failError.empty()
                       ? i18n::tr("telim_status_failed")
                       : i18n::tr("telim_status_failed") + ": " + message.failError;
    }
    return "";
}

const data::Message *findMessageInWindow(const data::Chat &chat,
                                         int64_t messageId) {
    if (messageId == 0) return nullptr;
    for (const data::Message &m : chat.messages)
        if (m.id == messageId) return &m;
    return nullptr;
}

std::vector<MessageView> buildMessageViews(const data::Chat &chat) {
    std::vector<MessageView> views;
    views.reserve(chat.messages.size());
    // Reply targets by id: one pass, so the build stays O(window)
    // instead of a window scan per reply.
    std::unordered_map<int64_t, const data::Message *> byId;
    byId.reserve(chat.messages.size());
    for (const data::Message &m : chat.messages) byId.emplace(m.id, &m);
    const data::Message *prev = nullptr;
    long prevDay = 0;
    for (size_t i = 0; i < chat.messages.size(); i++) {
        const data::Message &m = chat.messages[i];
        MessageView v;
        v.message = &m;
        long day = dayNumber(m.date);
        if (prev == nullptr || day != prevDay) {
            v.showDateDivider = true;
            v.dateLabel = formatDayLabel(m.date);
        }
        // Sender grouping: consecutive messages from the same sender
        // collapse the avatar/name; a new day breaks a group.
        bool continues = prev != nullptr && !v.showDateDivider &&
                         prev->senderId == m.senderId &&
                         prev->mine == m.mine;
        v.grouped = continues;
        v.showSender = !continues;
        bool nextContinues = false;
        if (i + 1 < chat.messages.size()) {
            const data::Message &n = chat.messages[i + 1];
            nextContinues = n.senderId == m.senderId && n.mine == m.mine &&
                            dayNumber(n.date) == day;
        }
        v.lastInGroup = !nextContinues;
        // Reply-quote lookup against the chat window (history.md §5:
        // reply-to resolution is a store lookup; a dangling id — the
        // quoted message is not loaded — leaves replyTo null and the
        // quote empty rather than inventing text).
        if (m.replyToId != 0) {
            auto it = byId.find(m.replyToId);
            v.replyTo = it != byId.end() ? it->second : nullptr;
            if (v.replyTo) v.replyQuote = v.replyTo->text;
        }
        // Forwarded-from / edited / reactions now come from the model
        // (messageFromTl parses forward_info, edit_date and
        // interaction_info.reactions — 9 Dec 2026 integration).
        v.forwardedFrom = m.forwardedFrom;
        v.edited = m.edited;
        for (const data::Message::Reaction &r : m.reactions) {
            ReactionView rv;
            rv.emoji = r.emoji;
            rv.count = r.count;
            rv.mine = r.mine;
            v.reactions.push_back(rv);
        }
        v.statusText = statusTextFor(m);
        views.push_back(std::move(v));
        prev = &m;
        prevDay = day;
    }
    return views;
}

// ------------------------------------------------------------ draft helpers

void restoreDraftIntoState(data::Session &session, int64_t chatId,
                           HistoryState &state) {
    using telim::data::DraftKey;
    using telim::data::DraftKind;
    if (state.draftLoaded && state.draftChatId == chatId) return;
    if (state.editingMessageId != 0) {
        // Leaving the chat mid-edit abandons the edit: restore the
        // pre-edit draft into the buffer FIRST, so the save below
        // parks the real draft — not the edit text — as the Local
        // draft of the edited chat.
        cancelEditDraft(state);
    }
    if (state.draftLoaded && state.draftChatId != 0 &&
        state.draftChatId != chatId) {
        // Leaving a chat: park the buffer back as that chat's draft
        // before loading the new chat's.
        saveDraftFromState(session, state.draftChatId, state);
    }
    DraftKey key{DraftKind::Local, 0, 0};
    const data::Draft *draft = session.draft(chatId, key);
    // Batch 2: no Local draft -> fall back to the Cloud draft (set on
    // another device, or saved by this one before a restart).
    if (!draft || (draft->text.empty() && draft->replyToId == 0))
        draft = session.draft(chatId, DraftKey{DraftKind::Cloud, 0, 0});
    std::snprintf(state.draftBuf, sizeof state.draftBuf, "%s",
                  draft ? draft->text.c_str() : "");
    // The reply target is parked in the per-chat draft too (see
    // saveDraftFromState): restore it, so a reply set in one chat
    // does not leak into the next chat as a same-id message there.
    state.replyToId = draft ? draft->replyToId : 0;
    state.draftChatId = chatId;
    state.draftLoaded = true;
}

void saveDraftFromState(data::Session &session, int64_t chatId,
                        const HistoryState &state) {
    using telim::data::Draft;
    using telim::data::DraftKey;
    using telim::data::DraftKind;
    if (chatId == 0) return;
    DraftKey key{DraftKind::Local, 0, 0};
    // An empty buffer clears the draft — unless a reply target is set:
    // a reply with no text typed yet is still a draft (the target must
    // survive leaving the chat; restoreDraftIntoState restores it).
    if (state.draftBuf[0] == '\0' && state.replyToId == 0) {
        session.clearDraft(chatId, key);
        return;
    }
    Draft draft;
    draft.text = state.draftBuf;
    draft.replyToId = state.replyToId;
    draft.date = (int64_t)std::time(nullptr);
    session.setDraft(chatId, key, std::move(draft));
}

void clearDraftForChat(data::Session &session, int64_t chatId,
                       HistoryState &state) {
    using telim::data::DraftKey;
    using telim::data::DraftKind;
    if (chatId != 0)
        session.clearDraft(chatId, DraftKey{DraftKind::Local, 0, 0});
    if (state.draftChatId == chatId) {
        state.draftBuf[0] = '\0';
        state.draftChatId = 0;
        state.draftLoaded = false;
    }
}

void beginEditDraft(HistoryState &state, int64_t chatId, int64_t messageId,
                    const std::string &messageText) {
    // Stash the composer's current draft BEFORE overwriting the buffer
    // with the message text.
    state.preEditDraft = state.draftBuf;
    state.editingMessageId = messageId;
    state.editingChatId = chatId;
    std::snprintf(state.draftBuf, sizeof state.draftBuf, "%s",
                  messageText.c_str());
}

void cancelEditDraft(HistoryState &state) {
    // Restore the pre-edit draft into the buffer (the Session Local
    // draft was never clobbered: saveDraftFromState is skipped while
    // editing, so the buffer is the only copy that matters here).
    std::snprintf(state.draftBuf, sizeof state.draftBuf, "%s",
                  state.preEditDraft.c_str());
    state.preEditDraft.clear();
    state.editingMessageId = 0;
    state.editingChatId = 0;
}

bool applyPinnedMessageResponse(HistoryState &state, int64_t chatId,
                                const Json &frame) {
    if (state.pinnedRequestExtra == 0) return false;
    const Json *extra = frame.find("@extra");
    if (!extra || extra->asInt() != state.pinnedRequestExtra) return false;
    std::string t = frame.tdType();
    if (t == "error") {
        // No pinned message in this chat: honest empty state, no bar.
        state.pinnedMessageId = 0;
        state.pinnedText.clear();
        state.pinnedRequestExtra = 0;
        return true;
    }
    if (t != "message") return false;
    if (const Json *cid = frame.find("chat_id")) {
        if (cid->asInt() != chatId) return false;
    }
    state.pinnedMessageId =
        frame.find("id") ? frame.find("id")->asInt() : 0;
    const Json *content = frame.find("content");
    state.pinnedText = content ? messageContentText(*content) : "";
    state.pinnedRequestExtra = 0;
    return true;
}

// ---------------------------------------------------------------- batch 5
namespace {
void mirrorPinned(HistoryState &state) {
    if (state.pinnedIds.empty()) return;
    if (state.pinnedIndex < 0 || state.pinnedIndex >= (int)state.pinnedIds.size())
        state.pinnedIndex = 0;
    state.pinnedMessageId = state.pinnedIds[state.pinnedIndex];
    state.pinnedText = state.pinnedIndex < (int)state.pinnedTexts.size()
                           ? state.pinnedTexts[state.pinnedIndex]
                           : std::string();
    if (state.pinnedText.empty()) state.pinnedText = i18n::tr("telim_message");
}
}  // namespace

void setPinnedList(HistoryState &state, const std::vector<int64_t> &ids,
                   const std::vector<std::string> &texts) {
    int64_t shown = state.pinnedMessageId;
    state.pinnedIds = ids;
    state.pinnedTexts = texts;
    state.pinnedTexts.resize(ids.size());
    state.pinnedIndex = 0;
    for (size_t i = 0; i < ids.size(); i++)
        if (ids[i] == shown) state.pinnedIndex = (int)i;
    if (ids.empty()) {
        state.pinnedMessageId = 0;
        state.pinnedText.clear();
        return;
    }
    mirrorPinned(state);
}

void pinnedCycleNext(HistoryState &state) {
    if (state.pinnedIds.size() < 2) return;
    state.pinnedIndex = (state.pinnedIndex + 1) % (int)state.pinnedIds.size();
    mirrorPinned(state);
}

void pinnedRemove(HistoryState &state, int64_t messageId) {
    for (size_t i = 0; i < state.pinnedIds.size(); i++) {
        if (state.pinnedIds[i] != messageId) continue;
        state.pinnedIds.erase(state.pinnedIds.begin() + (long)i);
        if (i < state.pinnedTexts.size())
            state.pinnedTexts.erase(state.pinnedTexts.begin() + (long)i);
        if (state.pinnedIndex > (int)i) state.pinnedIndex--;
        if (state.pinnedIndex >= (int)state.pinnedIds.size()) state.pinnedIndex = 0;
        break;
    }
    if (state.pinnedIds.empty()) {
        if (state.pinnedMessageId == messageId) {
            state.pinnedMessageId = 0;
            state.pinnedText.clear();
        }
        return;
    }
    mirrorPinned(state);
}

std::string pinnedTitle(const HistoryState &state) {
    int n = (int)state.pinnedIds.size();
    if (n < 2) return i18n::tr("telim_pinned_message");
    // Numbered from the oldest pin, as Telegram does.
    return "Pinned message #" + std::to_string(n - state.pinnedIndex);
}

bool canPinIn(const data::Chat &chat) {
    if (chat.kind == "Chat" || chat.kind == "Saved" || chat.kind == "Bot")
        return true;
    if (chat.kind == "Secret") return false;
    bool admin = chat.memberStatus == 2 || chat.memberStatus == 3;
    if (chat.kind == "Channel") return admin;
    return admin || chat.canPinMessages;
}

bool applyPinnedListResponse(HistoryState &state, const Json &frame) {
    if (state.pinnedListExtra == 0) return false;
    const Json *extra = frame.find("@extra");
    if (!extra || extra->asInt() != state.pinnedListExtra) return false;
    state.pinnedListExtra = 0;
    if (frame.tdType() != "foundChatMessages" && frame.tdType() != "messages")
        return true;  // error: keep the single pinned message bar
    std::vector<int64_t> ids;
    std::vector<std::string> texts;
    if (const Json *msgs = frame.find("messages"); msgs && msgs->isArray())
        for (const Json &m : msgs->arr) {
            const Json *id = m.find("id");
            if (!id || id->asInt() == 0) continue;
            ids.push_back(id->asInt());
            const Json *content = m.find("content");
            texts.push_back(content ? messageContentText(*content) : "");
        }
    // searchChatMessages returns newest first already; keep that order.
    if (!ids.empty() || state.pinnedMessageId == 0) setPinnedList(state, ids, texts);
    return true;
}

HistoryAction drawHistory(cui_ctx *ui, data::Session &session, int64_t chatId,
                          HistoryState &state, ApiWrap &api) {
    HistoryAction action;
    data::Chat *chat = session.chat(chatId);
    if (!chat) {
        // Pack illustration + pack title; the site's own description
        // is kept as an override. No language accessor reaches the
        // history view, so the English pack strings are used.
        // (Pack cta "Select chat" has no old action — its click does
        // nothing here.)
        (void)telim::fluid_assets::empty_state(
            ui, "no-chat", telim::fluid_assets::dark_theme(ui), false,
            CUI_ICON_MESSAGE_SQUARE, nullptr,
            i18n::trc("telim_pick_chat"));
        return action;
    }

    // Load history once per chat (getChatHistory, 50 — history.md §5).
    if (!chat->historyLoaded && state.historyRequestedForChat != chatId) {
        api.requestHistory(chatId, 0, 50);
        state.historyRequestedForChat = chatId;
    }
    // Pinned message once per chat. The response lands in
    // applyPinnedMessageResponse (called from the update pump); until
    // it arrives there is honestly no bar.
    if (state.pinnedRequestedForChat != chatId) {
        state.pinnedRequestExtra = api.getChatPinnedMessage(chatId);
        state.pinnedRequestedForChat = chatId;
        state.pinnedMessageId = 0;
        state.pinnedText.clear();
        state.pinnedBarDismissed = false;
        // Batch 5: every pin (the bar cycles through them; the list
        // section shows them all).
        state.pinnedIds.clear();
        state.pinnedTexts.clear();
        state.pinnedIndex = 0;
        Json req = Json::makeObj();
        req.set("@type", Json::makeStr("searchChatMessages"));
        req.set("chat_id", Json::makeInt(chatId));
        req.set("topic_id", Json());
        req.set("query", Json::makeStr(""));
        req.set("sender_id", Json());
        req.set("from_message_id", Json::makeInt(0));
        req.set("offset", Json::makeInt(0));
        req.set("limit", Json::makeInt(100));
        Json filter = Json::makeObj();
        filter.set("@type", Json::makeStr("searchMessagesFilterPinned"));
        req.set("filter", std::move(filter));
        state.pinnedListExtra = api.client().send(req);
    }
    state.canPin = canPinIn(*chat);

    // Leaving a chat (batch 2): flush its pending cloud draft right
    // away and cancel an outstanding typing action there.
    const int64_t nowMs =
        (int64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch())
            .count();
    const bool chatChanged =
        !(state.draftLoaded && state.draftChatId == chatId);
    if (chatChanged && state.draftLoaded && state.draftChatId != 0) {
        if (state.draftSync.chatId == state.draftChatId)
            action.cloudDraft = history_list::draftFlush(state.draftSync);
        if (history_list::typingOnSendOrLeave(state.typing) ==
            history_list::TypingSignal::Cancel) {
            action.chatAction = "chatActionCancel";
            action.chatActionChatId = state.draftChatId;
        }
    }
    restoreDraftIntoState(session, chatId, state);
    if (chatChanged) {
        // What the cloud already holds for this chat is not re-sent.
        const data::Draft *cloud = session.draft(
            chatId, data::DraftKey{data::DraftKind::Cloud, 0, 0});
        history_list::draftCloudReceived(state.draftSync, chatId,
                                         cloud ? cloud->text : "");
    } else if (!action.cloudDraft.save) {
        action.cloudDraft = history_list::draftTick(state.draftSync, nowMs);
    }

    // An edit in progress belongs to one chat: leaving it drops the
    // edit (the reply target, by contrast, is parked in the per-chat
    // draft by restoreDraftIntoState and restored on return).
    if (state.editingMessageId != 0 && state.editingChatId != chatId) {
        state.editingMessageId = 0;
        state.editingChatId = 0;
    }

    // In-chat search state belongs to one chat: switching chats
    // closes the search and clears the jump/highlight.
    if (state.searchChatId != chatId) {
        state.search = completion::ChatSearchState{};
        state.searchChatId = chatId;
        state.jumpToMessageId = 0;
        state.highlightMessageId = 0;
        state.jumpHistoryRequestedFor = 0;
    }

    // Pinned-message strip (Fluid, 53 px): a click jumps to the
    // message (batch 2 jump mechanism), the pin button hides it.
    drawPinnedStrip(ui, state, &action);

    // In-chat search (batch 3, Ctrl+F): a Fluid bar under the header
    // with the query, an optional "from" member filter, a results
    // counter and older/newer navigation that jumps to each match with
    // the batch 2 jump + highlight. Live search runs searchChatMessages
    // (debounced 400 ms, paged with next_from_message_id); offline and
    // mock mode search the loaded window. Esc closes it.
    if (cui_shortcut(ui, CUI_MOD_PRIMARY, CUI_KEY_F)) {
        state.search.active = true;
        state.search.focusField = true;
    }
    if (state.search.active) {
        auto jumpToSelected = [&]() {
            state.highlightMessageId =
                completion::searchCurrentMessageId(state.search);
            state.jumpToMessageId = state.highlightMessageId;
            state.search.jumpedTo = state.highlightMessageId;
        };
        auto rerunLocal = [&]() {
            std::string q = state.search.query;
            state.search.results =
                completion::searchInWindowFrom(*chat, q, state.search.fromUserId);
            state.search.selected = state.search.results.empty() ? -1 : 0;
            state.search.live = false;
            state.search.totalCount = -1;
            state.search.nextFromMessageId = 0;
            state.searchLastChangeMs =
                (int64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::system_clock::now().time_since_epoch())
                    .count();
            if (state.search.results.empty())
                state.highlightMessageId = 0;
            else
                jumpToSelected();
        };
        bool closeSearch = false;
        const bool sdark = telim::fluid_assets::dark_theme(ui);
        cui_box sbar{};
        sbar.dir = CUI_ROW;
        sbar.width = CUI_FILL;
        sbar.height = CUI_PX(52);
        sbar.gap = 6;
        sbar.pad_x = 16;
        sbar.align = CUI_ALIGN_CENTER;
        sbar.bg = CUI_RGB(::fluid::fluid_palette(sdark).surface);
        cui_row_begin(ui, &sbar);
        // Pinned CUI v1.5.0 has no programmatic focus setter for text
        // fields (cui_request_component_focus only reaches component
        // canvases), so a focus request re-keys the field and its
        // init-time autofocus takes the keyboard (same as ui/kit.cpp).
        bool focusSearchNow = false;
        if (state.search.focusField) {
            state.search.focusGen++;
            state.search.focusField = false;
            focusSearchNow = true;
        }
        char searchFieldId[48];
        std::snprintf(searchFieldId, sizeof searchFieldId, "history-search#%d",
                      state.search.focusGen);
        cui_input_opts sio{};
        sio.placeholder = i18n::trc("telim_search_in_chat");
        sio.width = CUI_FILL;
        sio.autofocus = focusSearchNow;
        int sev = cui_search_ex(ui, searchFieldId, state.search.query,
                                sizeof state.search.query, &sio);
        if (sev & CUI_CHANGED) rerunLocal();
        // From-member filter: senders seen in the loaded window.
        {
            std::string label = state.search.fromUserId == 0
                                    ? "From: anyone"
                                    : "From: " + state.search.fromName;
            cui_button_opts fo{};
            fo.variant = CUI_BUTTON_GHOST;
            fo.size = CUI_SIZE_SM;
            fo.icon = CUI_ICON_USER;
            fo.selected = state.search.fromUserId != 0;
            fo.tooltip = "Only messages from one member";
            if (chat->kind == "Group" || chat->kind == "Channel") {
                if (cui_button_ex(ui, label.c_str(), &fo))
                    cui_popover_open(ui, "history-search-from");
                cui_popover_opts po{};
                po.width = 220;
                if (cui_popover_begin(ui, "history-search-from", &po)) {
                    std::vector<int64_t> seen;
                    cui_button_opts ao{};
                    ao.variant = CUI_BUTTON_GHOST;
                    ao.width = CUI_FILL;
                    ao.selected = state.search.fromUserId == 0;
                    if (cui_button_ex(ui, "Anyone", &ao)) {
                        state.search.fromUserId = 0;
                        state.search.fromName.clear();
                        rerunLocal();
                        cui_popover_close(ui, "history-search-from");
                    }
                    for (auto it = chat->messages.rbegin();
                         it != chat->messages.rend() && seen.size() < 12; ++it) {
                        int64_t sid = it->mine ? 0 : it->senderId;
                        if (sid == 0 ||
                            std::find(seen.begin(), seen.end(), sid) != seen.end())
                            continue;
                        const data::Peer *p = session.peer(sid);
                        if (!p || p->name.empty()) continue;
                        seen.push_back(sid);
                        cui_button_opts mo{};
                        mo.variant = CUI_BUTTON_GHOST;
                        mo.width = CUI_FILL;
                        mo.selected = state.search.fromUserId == sid;
                        if (cui_button_ex(ui, p->name.c_str(), &mo)) {
                            state.search.fromUserId = sid;
                            state.search.fromName = p->name;
                            rerunLocal();
                            cui_popover_close(ui, "history-search-from");
                        }
                    }
                    cui_popover_end(ui);
                }
            }
        }
        // Debounced live request for the current query / filter.
        if (state.connected && state.search.query[0] != '\0' &&
            (std::string(state.search.query) != state.search.lastRequestedQuery ||
             state.search.fromUserId != state.search.lastRequestedFrom) &&
            state.search.pendingExtra == 0) {
            int64_t nowMs2 =
                (int64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::system_clock::now().time_since_epoch())
                    .count();
            if (nowMs2 - state.searchLastChangeMs >= 400)
                completion::requestChatSearch(api, state.search, chatId);
            else
                cui_request_redraw(ui);
        }
        // A landed live page (or next page) moved the selection: follow.
        if (completion::searchCurrentMessageId(state.search) != 0 &&
            completion::searchCurrentMessageId(state.search) !=
                state.search.jumpedTo)
            jumpToSelected();
        std::string pos = completion::searchCounterLabel(state.search);
        if (pos.empty() && state.search.query[0] != '\0')
            pos = state.search.pendingExtra != 0 ? i18n::tr("telim_searching") : i18n::tr("telim_no_results");
        if (!pos.empty())
            text(ui, pos.c_str(), CUI_FONT_BODY, 12, CUI_COLOR_TEXT_SECONDARY,
                 false, CUI_FIT);
        auto goOlder = [&]() {
            bool more = false;
            completion::searchOlder(state.search, &more);
            if (more && state.connected)
                completion::requestChatSearchMore(api, state.search, chatId);
            jumpToSelected();
        };
        auto goNewer = [&]() {
            completion::searchNewer(state.search);
            jumpToSelected();
        };
        cui_button_opts nbo{};
        nbo.disabled = state.search.results.empty();
        nbo.tooltip = "Older match (Enter)";
        if (telim::fluid_assets::icon_button(ui, "chevron-up", CUI_ICON_CHEVRON_UP,
                                             sdark, &nbo))
            goOlder();
        nbo.tooltip = "Newer match (Shift+Enter)";
        if (telim::fluid_assets::icon_button(ui, "chevron-down",
                                             CUI_ICON_CHEVRON_DOWN, sdark, &nbo))
            goNewer();
        if (sev & CUI_SUBMITTED) {
            if (cui_key_mods(ui) & CUI_MOD_SHIFT)
                goNewer();
            else
                goOlder();
        }
        // Jump to a date (boxes-A calendar dialog).
        cui_button_opts cbo{};
        cbo.tooltip = i18n::trc("telim_jump_to_date");
        if (telim::fluid_assets::icon_button(ui, "calendar", CUI_ICON_CALENDAR,
                                             sdark, &cbo)) {
            state.calendar.open = true;
            state.calendar.chatId = chatId;
        }
        cui_button_opts xbo{};
        xbo.tooltip = "Close search (Esc)";
        if (telim::fluid_assets::icon_button(ui, "close", CUI_ICON_X, sdark, &xbo))
            closeSearch = true;
        cui_box_end(ui);
        cui_separator(ui);
        if (cui_key_pressed(ui, CUI_KEY_ESCAPE) && !state.selection.active() &&
            state.rec.state == composer::RecState::Idle && !state.calendar.open)
            closeSearch = true;
        if (closeSearch) {
            state.search = completion::ChatSearchState{};
            state.highlightMessageId = 0;
            state.jumpToMessageId = 0;
            state.focusComposer = true;
        }
    }

    // Calendar jump dialog (boxes-A): drawn whenever it is open, even
    // outside search mode (the debug trigger opens it directly). The
    // first open issues getChatMessageCalendar; "Load earlier days"
    // pages with the oldest loaded message id. A picked day jumps to
    // that day's first message via the shared jump mechanism.
    if (state.calendar.open) {
        // Live only: in mock/offline mode there is no calendar to
        // fetch — the dialog shows its (empty) grid honestly, and the
        // debug trigger seeds mock days instead of calling TDLib.
        if (state.connected && !state.calendar.loaded &&
            state.calendar.pendingExtra == 0 &&
            state.calendar.error.empty())
            completion::requestCalendar(api, state.calendar, chatId, 0);
        int64_t target = completion::drawCalendarDialog(ui, state.calendar);
        // Auto-page (boxes tail-A): navigating to a month older than
        // the loaded range chains getChatMessageCalendar pages (one
        // in flight; each landed page re-evaluates next frame) until
        // the month is covered or the calendar is exhausted.
        if (state.connected &&
            completion::calendarMonthNeedsPaging(state.calendar))
            completion::requestCalendar(
                api, state.calendar, chatId,
                state.calendar.oldestLoadedMessageId);
        if (state.calendar.loadMoreRequested) {
            state.calendar.loadMoreRequested = false;
            if (state.connected)
                completion::requestCalendar(
                    api, state.calendar, chatId,
                    state.calendar.oldestLoadedMessageId);
        }
        if (target != 0) {
            state.jumpToMessageId = target;
            state.highlightMessageId = target;
        }
    }

    // Legacy jump requests (search results, the calendar, global
    // search, the media viewer) feed the batch 2 jump state machine:
    // load around the target when it is not in the window, scroll to
    // it, highlight it briefly.
    if (state.jumpToMessageId != 0) {
        history_list::requestJump(state.jump, state.jumpToMessageId,
                                  cui_time(ui));
        state.jumpToMessageId = 0;
    }

    // Message list: the Fluid bubble widget (ui/history_view.cpp) —
    // virtualised, anchor-preserving, paged in both directions.
    // Batch 10: an empty bot chat shows the bot's info card instead.
    if (!(state.listOverride && state.listOverride(ui)))
        drawMessageList(ui, session, *chat, state, action);

    // Bot custom keyboard (replyMarkupShowKeyboard) above the composer,
    // from the newest message in the window that carries one.
    for (auto it = chat->messages.rbegin(); it != chat->messages.rend();
         ++it) {
        if (chathelpers::replyMarkupKind(it->replyMarkupJson) != "keyboard")
            continue;
        chathelpers::KeyboardAction ka =
            chathelpers::drawReplyKeyboard(ui, *it, state.connected || state.keyboardsEnabled);
        if (ka.pressed) {
            action.keyboardAction = ka;
            action.keyboardMessageId = it->id;
        }
        break;
    }

    // Batch 10: inline bot results / sponsored card above the composer.
    if (state.aboveComposer && !state.selection.active()) state.aboveComposer(ui);

    // Multi-select toolbar (batch 2): replaces the composer while
    // messages are selected. Copy puts the texts on the clipboard;
    // Forward / Delete go back to main.cpp (share box / delete box with
    // the revoke choice where allowed). Escape clears the selection.
    if (state.selection.active()) {
        std::vector<int64_t> order;
        order.reserve(chat->messages.size());
        for (const data::Message &m : chat->messages) order.push_back(m.id);
        std::vector<int64_t> ids =
            history_list::selectionOrdered(state.selection, order);
        if (cui_key_pressed(ui, CUI_KEY_ESCAPE)) {
            history_list::selectionClear(state.selection);
            return action;
        }
        cui_box tb{};
        tb.dir = CUI_ROW;
        tb.width = CUI_FILL;
        tb.height = CUI_PX(56);
        tb.gap = 8;
        tb.pad_x = 16;
        tb.align = CUI_ALIGN_CENTER;
        cui_row_begin(ui, &tb);
        cui_button_opts xo{};
        xo.tooltip = "Cancel selection (Esc)";
        if (telim::fluid_assets::icon_button(ui, "close", CUI_ICON_X,
                                             telim::fluid_assets::dark_theme(ui),
                                             &xo))
            history_list::selectionClear(state.selection);
        char label[48];
        std::snprintf(label, sizeof label, "%zu selected", ids.size());
        text(ui, label, CUI_FONT_MEDIUM, 14, CUI_COLOR_FOREGROUND, true,
             CUI_FILL);
        std::string copyText = history_list::selectionCopyText(*chat, ids);
        cui_button_opts co{};
        co.icon = CUI_ICON_COPY;
        co.disabled = copyText.empty();
        if (cui_button_ex(ui, i18n::trc("telim_copy"), &co)) {
            cui_set_clipboard_text(ui, copyText.c_str());
            cui_toast_ex(ui, ids.size() == 1 ? i18n::trc("telim_message_copied")
                                             : i18n::trc("telim_messages_copied"),
                         nullptr);
            history_list::selectionClear(state.selection);
        }
        cui_button_opts fo{};
        fo.icon = CUI_ICON_SKIP_FORWARD;
        if (cui_button_ex(ui, i18n::trc("lng_context_forward_msg"), &fo)) {
            action.bulkForwardIds = ids;
            history_list::selectionClear(state.selection);
        }
        cui_button_opts dlo{};
        dlo.icon = CUI_ICON_TRASH_2;
        dlo.variant = CUI_BUTTON_DANGER;
        if (cui_button_ex(ui, i18n::trc("lng_context_delete_msg"), &dlo)) {
            action.bulkDeleteIds = ids;
            action.bulkDeleteRevokeAllowed =
                history_list::canRevoke(*chat, ids);
            history_list::selectionClear(state.selection);
        }
        cui_box_end(ui);
        return action;
    }

    // Reply-to bar in the composer (history.md §2.7): shows the quoted
    // message, clearable.
    if (state.replyToId != 0) {
        cui_box rbar{};
        rbar.dir = CUI_ROW;
        rbar.width = CUI_FILL;
        rbar.gap = 8;
        rbar.pad_x = 12;
        rbar.align = CUI_ALIGN_CENTER;
        cui_row_begin(ui, &rbar);
        std::string label = i18n::tr("telim_replying_to");
        if (const data::Message *target =
                findMessageInWindow(*chat, state.replyToId))
            label += truncate(target->text, 80);
        else
            label += "a message";
        text(ui, label.c_str(), CUI_FONT_BODY, 12,
             CUI_COLOR_TEXT_SECONDARY, true, CUI_FILL);
        cui_button_opts xbo{};
        xbo.tooltip = i18n::trc("telim_cancel_reply");
        if (telim::fluid_assets::icon_button(ui, "close", CUI_ICON_X,
                                             telim::fluid_assets::dark_theme(ui),
                                             &xbo))
            state.replyToId = 0;
        cui_box_end(ui);
    }

    // Edit bar: while editing a message, Enter saves into it
    // (sendIsEdit) instead of sending new. X cancels the edit.
    if (state.editingMessageId != 0) {
        cui_box ebar{};
        ebar.dir = CUI_ROW;
        ebar.width = CUI_FILL;
        ebar.gap = 8;
        ebar.pad_x = 12;
        ebar.align = CUI_ALIGN_CENTER;
        cui_row_begin(ui, &ebar);
        text(ui, i18n::trc("telim_editing_message"), CUI_FONT_BODY, 12,
             CUI_COLOR_ACCENT, true, CUI_FILL);
        cui_button_opts xbo{};
        xbo.tooltip = i18n::trc("telim_cancel_edit");
        if (telim::fluid_assets::icon_button(ui, "close", CUI_ICON_X,
                                             telim::fluid_assets::dark_theme(ui),
                                             &xbo)) {
            // Restore the composer's pre-edit draft (the edit text was
            // parked in the buffer only — the Session Local draft was
            // never clobbered while editing).
            cancelEditDraft(state);
        }
        cui_box_end(ui);
    }

    // Emoji/sticker picker panel (chat_helpers): opens above the
    // composer. An emoji choice appends to the draft buffer; a
    // per-sticker cell choice (boxes-A) is returned for main.cpp to
    // send via ApiWrap::sendSticker; a set-level choice (no
    // per-sticker data) still toasts. The GIF tab reads main.cpp's
    // GifTabState (live inline-bot results or mock rows) plus the
    // Session's saved animations (boxes-A); a GIF choice is returned
    // for main.cpp to send via sendInlineQueryResultMessage (inline)
    // or ApiWrap::sendAnimation (saved).
    if (state.pickerOpen && !state.pickerPopover) {
        chathelpers::GifTabInput gifInput;
        const chathelpers::GifTabInput *gifPtr = nullptr;
        if (state.gifTab) {
            const std::vector<inline_bots::InlineResult> *results =
                completion::gifResultsFor(*state.gifTab,
                                          state.picker.search);
            gifInput.results = results;
            gifInput.loading = state.gifTab->pendingExtra != 0;
            // The inline query id lives on the cached InlineResults
            // (not on InlineQueryState) — look it up for this query.
            const inline_bots::CacheEntry *entry =
                inline_bots::queryCacheLookup(state.gifTab->query,
                                              state.picker.search);
            gifInput.queryId =
                entry ? entry->results.inlineQueryId : 0;
            gifInput.botUserId = state.gifTab->botUserId;
            // Boxes-A: saved GIFs from the Session (getSavedAnimations
            // response, or the mock seed).
            gifInput.saved = &session.savedAnimations();
            gifInput.savedLoading = state.gifTab->savedPendingExtra != 0;
            gifPtr = &gifInput;
        }
        chathelpers::PickerChoice choice = chathelpers::drawEmojiPicker(
            ui, session, state.picker, session.stickerSetIds(), gifPtr);
        if (choice.chosen) {
            if (choice.isGif) {
                action.gifChosen = true;
                action.gifResultId = choice.gifResultId;
                action.gifQueryId = gifInput.queryId;
                action.gifBotUserId = gifInput.botUserId;
            } else if (choice.isSavedGif) {
                action.savedGifChosen = true;
                action.savedGifFileId = choice.savedGifFileId;
            } else if (choice.isSticker && choice.stickerFileId != 0) {
                action.stickerChosen = true;
                action.stickerFileId = choice.stickerFileId;
                action.stickerEmoji = choice.stickerEmoji;
            } else if (!choice.isSticker) {
                size_t len = std::strlen(state.draftBuf);
                if (len + choice.emoji.size() < sizeof state.draftBuf) {
                    std::strcat(state.draftBuf, choice.emoji.c_str());
                    // While editing, the buffer holds edit text — do
                    // not let it clobber the Session Local draft.
                    if (state.editingMessageId == 0)
                        saveDraftFromState(session, chatId, state);
                }
                chathelpers::noteRecentEmoji(state.picker, choice.emoji);
            } else {
                cui_toast_ex(ui,
                             "Sticker sets open fully once per-sticker "
                             "data exists (P2)",
                             nullptr);
            }
            state.pickerOpen = false;
        }
    }

    // Batch 10: bot command popup ("/" in a chat with bot commands),
    // above the composer; a click puts "/command " in the field, Tab or
    // Enter on a single match does too (Enter on a full command sends).
    if (!state.botCommands.empty() && state.draftBuf[0] == '/' &&
        state.editingMessageId == 0) {
        chathelpers::AutocompleteResult ac = chathelpers::suggest(
            state.draftBuf, std::strlen(state.draftBuf), {}, {}, state.botCommands);
        if (ac.kind == chathelpers::TriggerKind::BotCommand && !ac.matches.empty() &&
            !(ac.matches.size() == 1 && ac.matches[0].insertText == state.draftBuf)) {
            const bool dk = telim::fluid_assets::dark_theme(ui);
            const ::fluid::FluidPalette &cp = ::fluid::fluid_palette(dk);
            cui_box outer{};
            outer.width = CUI_FILL;
            outer.pad_left = 16;
            outer.pad_right = 16;
            outer.pad_top = 4;
            cui_box_begin(ui, &outer);
            cui_box pop{};
            pop.dir = CUI_COLUMN;
            pop.width = CUI_FILL;
            pop.gap = 0;
            pop.pad = 4;
            pop.bg = CUI_RGB(cp.surface);
            pop.border = 1;
            pop.border_color = CUI_RGB(cp.line);
            pop.radius = 12;
            pop.elevation = CUI_ELEVATION_RAISED;
            cui_column_begin(ui, &pop);
            size_t shown = 0;
            for (const chathelpers::AutocompleteCandidate &cand : ac.matches) {
                if (++shown > 6) break;
                std::string cmd = cand.insertText;
                std::string desc;
                size_t dash = cand.display.find(" \xE2\x80\x94 ");
                if (dash != std::string::npos) desc = cand.display.substr(dash + 5);
                cui_list_item_opts lo{};
                lo.icon = CUI_ICON_TERMINAL;
                lo.subtitle = desc.empty() ? nullptr : desc.c_str();
                cui_push_id(ui, cmd.c_str());
                bool clicked = cui_list_item_ex(ui, cmd.c_str(), &lo);
                cui_pop_id(ui);
                if (clicked || (ac.matches.size() == 1 && cui_key_pressed(ui, CUI_KEY_TAB))) {
                    std::snprintf(state.draftBuf, sizeof state.draftBuf, "%s ", cmd.c_str());
                    saveDraftFromState(session, chatId, state);
                    state.focusComposer = true;
                    break;
                }
            }
            cui_box_end(ui);
            cui_box_end(ui);
        }
    }

    // Batch 10: the bot Start button replaces the composer.
    if (state.composerOverride && state.composerOverride(ui)) return action;

    // ---- Fluid composer (batch 3) -------------------------------------
    // Layout (DESIGN_SYSTEM "Composer", preview.html .composer): a
    // rounded field on the chat background holding the paperclip, the
    // multi-line input, the emoji button and — while the field is empty
    // — the mic; with text, a 52 px round accent send button sits to the
    // right. Disabled chats show a bar with the reason (or Join / Mute).
    // Recording replaces the field with the timer + live waveform.
    const bool dark = telim::fluid_assets::dark_theme(ui);
    const ::fluid::FluidPalette &fpal = ::fluid::fluid_palette(dark);
    const double nowSec = state.clockOverride > 0
                              ? state.clockOverride
                              : (double)std::time(nullptr);
    composer::Availability avail =
        composer::availability(rightsFor(*chat), nowSec);
    if (avail.block == composer::Block::SlowMode ||
        state.rec.state != composer::RecState::Idle)
        cui_request_redraw(ui);  // countdown / timer ticks
    // A chat that stops allowing input mid-recording discards it.
    if (!avail.canType() && state.rec.state != composer::RecState::Idle) {
        composer::recordEscape(state.rec);
        action.voiceCancel = true;
        action.voiceCancelReason = "not allowed here";
    }
    bool mouseDown = cui_mouse_down(ui, CUI_MOUSE_LEFT);
    bool pressEdge = mouseDown && !state.prevMouseDown;
    state.prevMouseDown = mouseDown;
    cui_vec2 mpos = cui_mouse_pos(ui);
    double tnow = cui_time(ui);

    // Recording gesture: follow the held pointer, release sends (or
    // locks after a click), Esc discards.
    if (state.rec.state != composer::RecState::Idle) {
        composer::RecordOutcome o;
        if (cui_key_pressed(ui, CUI_KEY_ESCAPE)) {
            o = composer::recordEscape(state.rec);
        } else if (state.rec.state == composer::RecState::Recording) {
            if (mouseDown)
                o = composer::recordMove(state.rec, mpos.x, mpos.y);
            else
                o = composer::recordRelease(state.rec, tnow);
        }
        if (o.send) action.voiceSend = true;
        if (o.cancel) {
            action.voiceCancel = true;
            action.voiceCancelReason = o.reason;
        }
    }

    bool hasText = state.draftBuf[0] != '\0';
    composer::Mode mode = composer::composerMode(avail, hasText, state.rec.state);
    std::string trailing = composer::trailingControl(mode, avail);

    cui_box crow{};
    crow.dir = CUI_ROW;
    crow.width = CUI_FILL;
    crow.gap = 8;
    crow.align = CUI_ALIGN_END;
    // Fluid: the composer floats on the chat background (no separate
    // surface strip under it), inset from the list edges.
    crow.bg = CUI_RGB(fpal.chat);
    crow.pad_left = 16;
    crow.pad_right = 16;
    crow.pad_top = 6;
    crow.pad_bottom = 14;
    cui_row_begin(ui, &crow);
    // Batch 10: the bot menu button sits left of the field.
    if (state.composerLeading && mode != composer::Mode::Disabled) state.composerLeading(ui);

    bool submit = false;
    int ev = 0;
    state.composerFocused = false;
    if (mode == composer::Mode::Disabled) {
        cui_box bar{};
        bar.dir = CUI_ROW;
        bar.width = CUI_FILL;
        bar.height = CUI_PX(52);
        bar.bg = CUI_RGB(fpal.surface);
        bar.border = 1;
        bar.border_color = CUI_RGB(fpal.line);
        bar.radius = 10;
        bar.gap = 12;
        bar.pad_x = 16;
        bar.align = CUI_ALIGN_CENTER;
        bar.justify = CUI_JUSTIFY_CENTER;
        cui_row_begin(ui, &bar);
        if (!avail.text.empty())
            text(ui, avail.text.c_str(), CUI_FONT_BODY, 13,
                 CUI_COLOR_TEXT_SECONDARY, false, CUI_FIT);
        if (!avail.action.empty()) {
            cui_button_opts bo{};
            bo.variant = avail.action == "Join" ? CUI_BUTTON_PRIMARY
                                                : CUI_BUTTON_GHOST;
            if (avail.action != "Join") bo.icon = CUI_ICON_BELL;
            std::string label = avail.action == "Join"
                                    ? (chat->kind == "Channel" ? i18n::tr("telim_join_channel")
                                                               : i18n::tr("telim_join_group"))
                                : avail.action == "Mute"   ? i18n::tr("telim_mute")
                                : avail.action == "Unmute" ? i18n::tr("telim_unmute")
                                                           : avail.action;
            if (cui_button_ex(ui, label.c_str(), &bo))
                action.barAction = avail.action;
        }
        cui_box_end(ui);
    } else if (mode == composer::Mode::Recording ||
               mode == composer::Mode::Locked) {
        bool locked = mode == composer::Mode::Locked;
        cui_box strip{};
        strip.dir = CUI_ROW;
        strip.width = CUI_FILL;
        strip.height = CUI_PX(52);
        strip.bg = CUI_RGB(fpal.surface);
        strip.border = 1;
        strip.border_color = CUI_RGB(fpal.line);
        strip.radius = 10;
        strip.gap = 8;
        strip.pad_left = 12;
        strip.pad_right = 6;
        strip.align = CUI_ALIGN_CENTER;
        cui_row_begin(ui, &strip);
        RecordPaint rp{};
        rp.dark = dark;
        rp.locked = locked;
        rp.blink = std::fmod(tnow, 1.0) < 0.6;
        rp.cancel = composer::cancelProgress(state.rec);
        std::snprintf(rp.timer, sizeof rp.timer, "%s",
                      composer::clockLabel((int)state.recElapsed).c_str());
        size_t n = state.recLevels.size();
        size_t from = n > (size_t)RecordPaint::kBars ? n - RecordPaint::kBars : 0;
        rp.count = (int)(n - from);
        for (size_t i = from; i < n; i++) rp.levels[i - from] = state.recLevels[i];
        cui_canvas(ui, "composer-recording", CUI_FILL, CUI_PX(50),
                   paintRecording, &rp, sizeof rp);
        if (locked) {
            cui_button_opts co{};
            co.tooltip = "Discard recording (Esc)";
            if (telim::fluid_assets::icon_button(ui, "delete", CUI_ICON_TRASH_2,
                                                 dark, &co)) {
                composer::RecordOutcome o = composer::recordCancelLocked(state.rec);
                if (o.cancel) {
                    action.voiceCancel = true;
                    action.voiceCancelReason = o.reason;
                }
            }
        }
        cui_box_end(ui);
    } else {
        // The field.
        cui_box field{};
        field.dir = CUI_ROW;
        field.width = CUI_FILL;
        field.min_height = 52;
        field.bg = CUI_RGB(fpal.surface);
        field.border = 1;
        field.border_color = CUI_RGB(fpal.line);
        field.radius = 10;  // tokens radius.field
        field.pad_left = 4;
        field.pad_right = 4;
        field.pad_y = 6;
        field.gap = 2;
        field.align = CUI_ALIGN_CENTER;
        cui_row_begin(ui, &field);
        cui_button_opts abo{};
        abo.tooltip = i18n::trc("telim_attach_files");
        if (telim::fluid_assets::icon_button(ui, "attach", CUI_ICON_PAPERCLIP,
                                             dark, &abo))
            action.attachRequested = true;
        // Send-as identity (groups/channels where TDLib offers more than
        // one): an initial chip that opens the picker.
        if (chat->sendAsOptions.size() > 1) {
            std::string who = i18n::tr("telim_you");
            for (const data::Chat::SendAs &o : chat->sendAsOptions)
                if (o.id == chat->sendAsId && o.isChat == chat->sendAsIsChat)
                    who = o.name;
            cui_button_opts so{};
            so.variant = CUI_BUTTON_GHOST;
            so.size = CUI_SIZE_SM;
            std::string tip = i18n::tr("telim_send_as", {{"name", who}});
            so.tooltip = tip.c_str();
            std::string initial = who.substr(0, 1);
            if (cui_button_ex(ui, initial.c_str(), &so))
                cui_popover_open(ui, "composer-send-as");
            cui_popover_opts po{};
            po.placement = CUI_PLACE_TOP_START;
            po.width = 240;
            if (cui_popover_begin(ui, "composer-send-as", &po)) {
                text(ui, i18n::trc("telim_send_message_as"), CUI_FONT_MEDIUM, 12,
                     CUI_COLOR_TEXT_SECONDARY, false, CUI_FILL);
                for (const data::Chat::SendAs &o : chat->sendAsOptions) {
                    cui_button_opts ro{};
                    ro.variant = CUI_BUTTON_GHOST;
                    ro.width = CUI_FILL;
                    ro.selected = o.id == chat->sendAsId &&
                                  o.isChat == chat->sendAsIsChat;
                    ro.disabled = o.needsPremium;
                    ro.icon = o.isChat ? CUI_ICON_RADIO : CUI_ICON_USER;
                    std::string label = o.name + (o.needsPremium ? " (Premium)" : "");
                    if (cui_button_ex(ui, label.c_str(), &ro)) {
                        action.sendAsChosen = true;
                        action.sendAsChosenId = o.id;
                        action.sendAsChosenIsChat = o.isChat;
                        cui_popover_close(ui, "composer-send-as");
                    }
                }
                cui_popover_end(ui);
            }
        }
        // The multi-line input: CUI's text field in its bare style (no
        // second box inside the Fluid field), growing with wrapped lines
        // up to 8, then scrolling.
        // A focus request re-keys the field so CUI's init-time autofocus
        // lands on it (pinned CUI v1.5.0 has no text-field focus setter).
        bool focusComposerNow = false;
        if (state.focusComposer) {
            state.composerFocusGen++;
            state.focusComposer = false;
            focusComposerNow = true;
        }
        char composerFieldId[48];
        std::snprintf(composerFieldId, sizeof composerFieldId,
                      "history-composer#%d", state.composerFocusGen);
        cui_id tid = cui_make_id(ui, composerFieldId);
        bool focused = cui_focused_id(ui) == tid;
        state.composerFocused = focused;
        int mods = cui_key_mods(ui);
        bool shiftHeld = (mods & CUI_MOD_SHIFT) != 0;
        bool primHeld = (mods & CUI_MOD_PRIMARY) != 0;
        bool pastedFiles = false;
        if (focused) {
            EditSelection *sel = static_cast<EditSelection *>(
                cui_state(ui, tid, sizeof(EditSelection)));
            static const struct { cui_key key; char ch; } kFmtKeys[] = {
                {CUI_KEY_B, 'B'}, {CUI_KEY_I, 'I'}, {CUI_KEY_U, 'U'},
                {CUI_KEY_K, 'K'}, {CUI_KEY_X, 'X'}, {CUI_KEY_M, 'M'},
                {CUI_KEY_P, 'P'}};
            for (const auto &fk : kFmtKeys) {
                composer::Format f;
                if (!primHeld || !cui_key_pressed(ui, fk.key) ||
                    !composer::formatForShortcut(fk.ch, primHeld, shiftHeld, f))
                    continue;
                composer::WrapResult r = composer::applyFormat(
                    state.draftBuf, sel->anchor, sel->cursor, f);
                if (r.text.size() < sizeof state.draftBuf) {
                    std::snprintf(state.draftBuf, sizeof state.draftBuf, "%s",
                                  r.text.c_str());
                    sel->anchor = r.selStart;
                    sel->cursor = r.selEnd;
                    // Ctrl+Shift+X would also cut the selection in the
                    // text field: collapse it first.
                    if (f == composer::Format::Strike) sel->anchor = sel->cursor;
                    ev |= CUI_CHANGED;
                }
                break;
            }
            // Plain Enter sends. With a selection (e.g. right after a
            // formatting shortcut) the field would replace the selected
            // text with the newline and the send would lose it: collapse
            // the selection to the caret first so only a newline is
            // inserted (and stripped below).
            if (!shiftHeld && !primHeld && cui_key_pressed(ui, CUI_KEY_ENTER))
                sel->anchor = sel->cursor;
            // Paste of file paths / file:// URIs attaches the files.
            if (primHeld && !shiftHeld && cui_key_pressed(ui, CUI_KEY_V)) {
                const char *clip = cui_get_clipboard_text(ui);
                if (clip && *clip) {
                    std::vector<std::string> files = composer::pastedFilePaths(
                        clip, [](const std::string &p) {
                            std::error_code ec;
                            return std::filesystem::is_regular_file(p, ec);
                        });
                    if (!files.empty()) {
                        action.pastedFiles = files;
                        pastedFiles = true;
                    }
                }
            }
        }
        std::string composerBefore = state.draftBuf;
        float fontSize = cui_theme_get(ui)->text_body *
                         (cui_theme_get(ui)->font_scale > 0
                              ? cui_theme_get(ui)->font_scale
                              : 1.0f);
        float lineH = fontSize * (fontSize > 18 ? 1.3f : 1.5f);
        cui_rect prevField = cui_get_rect(ui, tid);
        float wrapW = prevField.w > 40 ? prevField.w - 6 : 400;
        float inputH = composer::fieldHeight(
            state.draftBuf, wrapW, lineH, 0, lineH, lineH * 8,
            [&](const std::string &s) {
                return cui_measure_text(ui, CUI_FONT_BODY, fontSize, s.c_str(),
                                        (int)s.size())
                    .width;
            });
        cui_input_opts tio{};
        tio.placeholder = state.editingMessageId != 0 ? i18n::trc("telim_edit_message_ph")
                                                      : i18n::trc("lng_message_ph");
        tio.height = inputH;
        tio.width = CUI_FILL;
        tio.autofocus = focusComposerNow;
        ev |= cui__text_field(ui, tid, state.draftBuf, sizeof state.draftBuf,
                              &tio, true, 1 /* bare */, nullptr);
        if (focusComposerNow) {
            // The re-keyed field starts with the caret at 0: put it after
            // the draft instead.
            EditSelection *fsel = static_cast<EditSelection *>(
                cui_state(ui, tid, sizeof(EditSelection)));
            fsel->cursor = fsel->anchor = (int)std::strlen(state.draftBuf);
            cui_request_redraw(ui);
        }
        if (pastedFiles) {
            // The text field inserted the paths as text: undo that.
            std::snprintf(state.draftBuf, sizeof state.draftBuf, "%s",
                          composerBefore.c_str());
            ev &= ~CUI_CHANGED;
        }
        bool enterPressed = cui_key_pressed(ui, CUI_KEY_ENTER);
        submit = (ev & CUI_SUBMITTED) != 0;  // Ctrl+Enter
        if (!submit && enterPressed && !shiftHeld && !primHeld) {
            // Plain Enter: undo the newline the field inserted — even
            // when typed characters landed in the same frame — and send.
            std::string stripped;
            if (composer::stripEnterNewline(composerBefore, state.draftBuf,
                                            stripped)) {
                std::snprintf(state.draftBuf, sizeof state.draftBuf, "%s",
                              stripped.c_str());
                submit = true;
            }
        }
        cui_button_opts ebo{};
        ebo.tooltip = i18n::trc("telim_emoji_stickers");
        ebo.selected = state.pickerPopover ? state.pickerPopoverOpen : state.pickerOpen;
        const bool emojiClicked =
            telim::fluid_assets::icon_button(ui, "emoji", CUI_ICON_SMILE, dark, &ebo);
        if (state.pickerPopover) state.pickerPopover(ui, emojiClicked);
        else if (emojiClicked) state.pickerOpen = !state.pickerOpen;
        hasText = state.draftBuf[0] != '\0';
        if (!hasText && state.editingMessageId == 0) {
            // Mic inside the field: press and hold to record.
            RoundPaint mp{};
            mp.dark = dark;
            mp.kind = RoundPaint::MicInline;
            cui_canvas_result mr = cui_canvas(ui, "composer-mic", CUI_PX(40),
                                              CUI_PX(40), paintRound, &mp,
                                              sizeof mp);
            cui_tooltip(ui, i18n::trc("telim_hold_to_record"));
            if (mr.hovered && pressEdge &&
                state.rec.state == composer::RecState::Idle) {
                composer::RecordOutcome o =
                    composer::recordPress(state.rec, mpos.x, mpos.y, tnow);
                if (o.start) action.voiceStart = true;
            }
        }
        cui_box_end(ui);  // field
    }

    // Trailing round button: send (text / locked recording), slow-mode
    // countdown, or the held mic while recording.
    if (mode != composer::Mode::Disabled &&
        (hasText || mode == composer::Mode::Recording ||
         mode == composer::Mode::Locked)) {
        RoundPaint rp{};
        rp.dark = dark;
        if (mode == composer::Mode::Recording) {
            rp.kind = RoundPaint::MicHeld;
        } else if (trailing == "slowmode") {
            rp.kind = RoundPaint::Countdown;
            std::snprintf(rp.label, sizeof rp.label, "%s",
                          composer::clockLabel(avail.secondsLeft).c_str());
        } else {
            rp.kind = RoundPaint::Send;
        }
        cui_canvas_result sr = cui_canvas(ui, "composer-action", CUI_PX(52),
                                          CUI_PX(52), paintRound, &rp, sizeof rp);
        cui_tooltip(
                ui, rp.kind == RoundPaint::Countdown
                        ? i18n::trc("telim_slow_mode")
                        : (mode == composer::Mode::Locked
                               ? i18n::trc("telim_send_voice")
                               : "Send (Enter) · right-click for options"));
        if (sr.clicked) {
            if (mode == composer::Mode::Locked) {
                composer::RecordOutcome o =
                    composer::recordSendLocked(state.rec, tnow);
                if (o.send) action.voiceSend = true;
                if (o.cancel) {
                    action.voiceCancel = true;
                    action.voiceCancelReason = o.reason;
                }
            } else if (mode == composer::Mode::Text) {
                submit = true;
            }
        }
        // Send menu (silent send, schedule, send when online) on a right
        // click of the send button.
        if (mode == composer::Mode::Text && sr.hovered &&
            cui_mouse_clicked(ui, CUI_MOUSE_RIGHT))
            cui_popover_open(ui, "history-send-options");
    }
    int sendChoice = telim::menu::drawPopoverMenu(
        ui, "history-send-options",
        telim::menu::sendOptionsMenu(state.editingMessageId == 0, true));
    if (sendChoice != 0) action.sendMenuAction = sendChoice;
    cui_box_end(ui);  // crow

    // Slow mode: the text stays, the send waits for the countdown.
    if (submit && avail.block == composer::Block::SlowMode &&
        state.editingMessageId == 0) {
        submit = false;
        action.slowModeRefused = true;
        cui_toast_ex(ui, avail.text.c_str(), nullptr);
    }
    // While editing, the buffer holds edit text — typing must not
    // clobber the Session Local draft (the pre-edit draft is stashed
    // in preEditDraft and restored on cancel).
    if (ev & CUI_CHANGED && state.editingMessageId == 0) {
        saveDraftFromState(session, chatId, state);
        // Batch 2: debounce the cloud draft, throttle the typing action.
        history_list::draftEdited(state.draftSync, chatId, state.draftBuf,
                                  state.replyToId, nowMs);
        history_list::TypingSignal sig = history_list::typingOnEdit(
            state.typing, chatId, state.draftBuf[0] != '\0', nowMs);
        if (sig == history_list::TypingSignal::Typing)
            action.chatAction = "chatActionTyping";
        else if (sig == history_list::TypingSignal::Cancel)
            action.chatAction = "chatActionCancel";
        if (!action.chatAction.empty()) action.chatActionChatId = chatId;
    }
    if (submit && state.draftBuf[0] != '\0') {
        bool isEdit = state.editingMessageId != 0;
        action.sendText = state.draftBuf;
        action.sendReplyToId = state.replyToId;
        action.sendIsEdit = isEdit;
        action.sendEditMessageId = state.editingMessageId;
        if (isEdit) {
            // Media messages edit their caption (editMessageCaption).
            if (const data::Message *em =
                    findMessageInWindow(*chat, state.editingMessageId))
                action.sendIsCaptionEdit = em->hasMedia();
        } else {
            // Sending clears the typing status and the cloud draft
            // server-side; just forget the local bookkeeping.
            state.typing.outstanding = false;
            state.draftSync.dirty = false;
            history_list::draftCloudReceived(state.draftSync, chatId, "");
            // Batch 3: a new message always brings the view to the
            // bottom, even when the user had scrolled up (or the window
            // was detached around an older message).
            state.view.anchor = history_list::ScrollAnchor{};
            state.view.anchor.stickToBottom = true;
            if (!chat->historyAtEnd && action.pageDirection < 0) {
                action.pageDirection = 3;
                action.page = history_list::PageRequest{0, 0, 50};
            }
        }
        if (isEdit) {
            // The edit is sent; the composer's pre-edit draft comes
            // back (it was never the text that was sent).
            std::string back = state.preEditDraft;
            state.preEditDraft.clear();
            state.editingMessageId = 0;
            std::snprintf(state.draftBuf, sizeof state.draftBuf, "%s",
                          back.c_str());
            saveDraftFromState(session, chatId, state);
        } else {
            clearDraftForChat(session, chatId, state);
        }
        state.replyToId = 0;
        state.editingMessageId = 0;
        state.preEditDraft.clear();
    }

    // Autocomplete popup (chat_helpers::suggest): @ mentions from the
    // session's peers and the chats themselves, : emoji shortcodes.
    // Bot commands need the bot's command list (P2). Rendered under
    // the composer; a click replaces the trigger word in the draft.
    // (Below the composer in this tranche — CUI draws the column in
    // order; moving it above the field is P2 polish.)
    {
        std::vector<data::Peer> peers = session.peers();
        for (const data::Chat &c : session.chats()) {
            bool known = false;
            for (const data::Peer &p : peers)
                if (p.id == c.id) known = true;
            if (known) continue;
            data::Peer p;
            p.id = c.id;
            p.name = c.title;
            p.isBot = c.kind == "Bot";
            peers.push_back(p);
        }
        chathelpers::AutocompleteResult ac = chathelpers::suggest(
            state.draftBuf, std::strlen(state.draftBuf), peers, {}, {});
        if (ac.kind != chathelpers::TriggerKind::None &&
            !ac.matches.empty()) {
            cui_box apop{};
            apop.dir = CUI_COLUMN;
            apop.width = CUI_FILL;
            apop.gap = 2;
            apop.pad = 4;
            apop.bg = CUI_COLOR_SURFACE;
            apop.radius = 8;
            cui_column_begin(ui, &apop);
            for (const chathelpers::AutocompleteCandidate &cand :
                 ac.matches) {
                cui_button_opts bo{};
                bo.variant = CUI_BUTTON_GHOST;
                bo.size = CUI_SIZE_SM;
                if (cui_button_ex(ui, cand.display.c_str(), &bo)) {
                    std::string buf = state.draftBuf;
                    buf.replace(ac.replaceStart,
                                ac.replaceEnd - ac.replaceStart,
                                cand.insertText);
                    std::snprintf(state.draftBuf, sizeof state.draftBuf,
                                  "%s", buf.c_str());
                    saveDraftFromState(session, chatId, state);
                    break;
                }
            }
            cui_box_end(ui);
        }
    }
    return action;
}

}  // namespace telim::history
