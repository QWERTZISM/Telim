// Fix-tranche tests (16 Dec 2026 live verification root causes):
//  1. loadChats pagination request shape + 404 completion handling.
//  2. topic_id null (not messageTopicThread{0}) + shared-media error
//     marking the tab loaded instead of spinning forever.
//  3. file.local / file.remote field levels for download/upload state
//     (parse + updateFile completion flipping isLocal).
// Compile: g++ -std=c++17 -I src tests/test_fixes.cpp src/data/model.cpp
//          src/data/secret_chat.cpp src/data/profile.cpp
//          src/api/managers.cpp src/apiwrap/api_wrap.cpp
//          src/tdlib_client.cpp -o /tmp/test_fixes && /tmp/test_fixes

#include <cstdio>
#include <string>

#include "apiwrap/api_wrap.h"
#include "data/model.h"
#include "tdlib_client.h"

static int failures = 0;
static int checks = 0;
#define CHECK(cond) do { \
    checks++; \
    if (!(cond)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } \
} while (0)

namespace {

using telim::Json;
using telim::data::Chat;
using telim::data::Message;
using telim::data::Session;

Json obj(const char *type) {
    Json j = Json::makeObj();
    j.set("@type", Json::makeStr(type));
    return j;
}

// file object per td_api.tl:346 — download state inside local
// (localFile:325), upload state inside remote (remoteFile:338).
Json fileTl(int32_t id, const std::string &path, bool active,
            bool completed, int64_t downloaded) {
    Json local = obj("localFile");
    local.set("path", Json::makeStr(path));
    local.set("can_be_downloaded", Json::makeBool(true));
    local.set("can_be_deleted", Json::makeBool(false));
    local.set("is_downloading_active", Json::makeBool(active));
    local.set("is_downloading_completed", Json::makeBool(completed));
    local.set("download_offset", Json::makeInt(0));
    local.set("downloaded_prefix_size", Json::makeInt(downloaded));
    local.set("downloaded_size", Json::makeInt(downloaded));
    Json remote = obj("remoteFile");
    remote.set("id", Json::makeStr("remote-id"));
    remote.set("unique_id", Json::makeStr("unique-id"));
    remote.set("is_uploading_active", Json::makeBool(false));
    remote.set("is_uploading_completed", Json::makeBool(true));
    remote.set("uploaded_size", Json::makeInt(0));
    Json f = obj("file");
    f.set("id", Json::makeInt(id));
    f.set("size", Json::makeInt(24986));
    f.set("expected_size", Json::makeInt(24986));
    f.set("local", std::move(local));
    f.set("remote", std::move(remote));
    return f;
}

Json photoMessageTl(int64_t id, int64_t chatId, const Json &file) {
    Json size = obj("photoSize");
    size.set("type", Json::makeStr("x"));
    size.set("photo", file);
    size.set("width", Json::makeInt(800));
    size.set("height", Json::makeInt(600));
    Json sizes = Json::makeArr();
    sizes.push(std::move(size));
    Json photo = obj("photo");
    photo.set("has_stickers", Json::makeBool(false));
    photo.set("minithumbnail", Json());
    photo.set("sizes", std::move(sizes));
    Json caption = obj("formattedText");
    caption.set("text", Json::makeStr(""));
    caption.set("entities", Json::makeArr());
    Json content = obj("messagePhoto");
    content.set("photo", std::move(photo));
    content.set("caption", std::move(caption));
    content.set("show_caption_above_media", Json::makeBool(false));
    content.set("has_spoiler", Json::makeBool(false));
    content.set("is_secret", Json::makeBool(false));
    Json m = obj("message");
    m.set("id", Json::makeInt(id));
    m.set("chat_id", Json::makeInt(chatId));
    m.set("date", Json::makeInt(1733000000));
    m.set("is_outgoing", Json::makeBool(false));
    m.set("content", std::move(content));
    return m;
}

Json errorTl(int code, const char *message, int64_t extra) {
    Json e = obj("error");
    e.set("code", Json::makeInt(code));
    e.set("message", Json::makeStr(message));
    e.set("@extra", Json::makeInt(extra));
    return e;
}

}  // namespace

int main() {
    // ---- 3. file.local parsing --------------------------------------
    {
        Session s;
        Chat c;
        c.id = 500;
        s.addChat(c);
        // Not downloaded yet.
        s.applyNewMessage(
            photoMessageTl(1, 500, fileTl(77, "", false, false, 0)),
            false);
        const Message &m = s.chat(500)->messages.back();
        CHECK(m.media.fileId == 77);
        CHECK(!m.media.isLocal);
        CHECK(!m.media.isDownloadingActive);
        CHECK(m.media.downloadedSize == 0);

        // updateFile: downloading, half done.
        Json upd = obj("updateFile");
        upd.set("file", fileTl(77, "/tmp/x.jpg", true, false, 12000));
        s.applyFileUpdate(upd);
        const Message &m2 = s.chat(500)->messages.back();
        CHECK(m2.media.isDownloadingActive);
        CHECK(m2.media.downloadedSize == 12000);
        CHECK(!m2.media.isLocal);
        const auto *prog = s.fileProgress(77);
        CHECK(prog && prog->isDownloadingActive);
        CHECK(prog && prog->downloadedSize == 12000);

        // updateFile: completed -> isLocal flips (the live bug: the
        // file landed on disk but the row never left the placeholder).
        Json done = obj("updateFile");
        done.set("file", fileTl(77, "/tmp/x.jpg", false, true, 24986));
        s.applyFileUpdate(done);
        const Message &m3 = s.chat(500)->messages.back();
        CHECK(m3.media.isDownloadingCompleted);
        CHECK(!m3.media.isDownloadingActive);
        CHECK(m3.media.isLocal);
        CHECK(m3.media.localPath == "/tmp/x.jpg");

        // Already-local photo parses as local from the start.
        s.applyNewMessage(
            photoMessageTl(2, 500, fileTl(78, "/tmp/y.jpg", false, true,
                                          24986)),
            false);
        const Message &m4 = s.chat(500)->messages.back();
        CHECK(m4.media.isLocal);
        CHECK(m4.media.isDownloadingCompleted);
        CHECK(m4.media.downloadedSize == 24986);
    }

    // ---- 2a. topic_id wire shape ------------------------------------
    {
        CHECK(telim::messageTopicJson(0).isNull());
        Json t = telim::messageTopicJson(42);
        CHECK(t.tdType() == "messageTopicThread");
        const Json *tid = t.find("message_thread_id");
        CHECK(tid && tid->asInt() == 42);
    }

    // ---- 1a. loadChats wire shape -----------------------------------
    {
        Json main = telim::loadChatsRequest(false, 100);
        CHECK(main.tdType() == "loadChats");
        const Json *list = main.find("chat_list");
        CHECK(list && list->tdType() == "chatListMain");
        const Json *limit = main.find("limit");
        CHECK(limit && limit->asInt() == 100);
        Json arch = telim::loadChatsRequest(true, 50);
        const Json *alist = arch.find("chat_list");
        CHECK(alist && alist->tdType() == "chatListArchive");
    }

    // ---- 1b + 2b. ApiWrap handling ----------------------------------
    {
        telim::TdClient td;  // stub
        Session s;
        telim::ApiWrap api(td, s);
        Chat c;
        c.id = 600;
        s.addChat(c);

        // requestChats sends loadChats(main), loadChats(archive),
        // then getChats — extras are sequential, so the returned
        // getChats extra pins the two loadChats extras before it.
        int64_t getExtra = api.requestChats();
        CHECK(!api.chatListFullyLoaded(false));
        CHECK(!api.chatListFullyLoaded(true));

        // A non-404 loadChats error is not completion (retryable).
        api.handleUpdates({errorTl(500, "boom", getExtra - 2)}, 0);
        CHECK(!api.chatListFullyLoaded(false));

        // Scroll re-issues loadChats(main) + getChats.
        int64_t getExtra2 = api.requestMoreChats(100);
        // 404 = all chats loaded: completion for main.
        api.handleUpdates(
            {errorTl(404, "Not Found", getExtra2 - 1)}, 0);
        CHECK(api.chatListFullyLoaded(false));
        CHECK(!api.chatListFullyLoaded(true));
        // Archive 404 completes the archive list too.
        api.handleUpdates({errorTl(404, "Not Found", getExtra - 1)}, 0);
        CHECK(api.chatListFullyLoaded(true));

        // Reset (account switch) forgets pagination state.
        api.resetChatLoading();
        CHECK(!api.chatListFullyLoaded(false));
        CHECK(!api.chatListFullyLoaded(true));

        // Shared-media error: tab becomes loaded-with-error.
        CHECK(!s.sharedMediaLoaded(600, 1));
        int64_t sharedExtra = api.requestSharedMedia(600, 1, 50);
        api.handleUpdates(
            {errorTl(400, "TOPIC_NOT_FOUND", sharedExtra)}, 0);
        CHECK(s.sharedMediaLoaded(600, 1));
        CHECK(s.sharedMediaError(600, 1) == "TOPIC_NOT_FOUND");
        CHECK(s.sharedMedia(600, 1).empty());

        // A later success replaces the error.
        int64_t sharedExtra2 = api.requestSharedMedia(600, 1, 50);
        Json found = obj("foundChatMessages");
        found.set("total_count", Json::makeInt(0));
        found.set("messages", Json::makeArr());
        found.set("next_from_message_id", Json::makeInt(0));
        found.set("@extra", Json::makeInt(sharedExtra2));
        api.handleUpdates({found}, 0);
        CHECK(s.sharedMediaLoaded(600, 1));
        CHECK(s.sharedMediaError(600, 1).empty());
    }

    std::printf("test_fixes: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
