// Telim wallet — persistent send journal. See journal.h.

#include "wallet/journal.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <system_error>

#include <fcntl.h>
#include <unistd.h>

#include "json.h"

namespace telim::wallet {
namespace {

using telim::Json;

bool readString(const Json &obj, const char *key, std::string &out,
                bool required) {
    const Json *v = obj.find(key);
    if (!v) {
        out.clear();
        return !required;
    }
    if (v->type != Json::Type::String) return false;
    out = v->str;
    return true;
}

bool readInt(const Json &obj, const char *key, int64_t &out,
             bool required) {
    const Json *v = obj.find(key);
    if (!v) {
        out = 0;
        return !required;
    }
    if (v->type == Json::Type::Number && v->isInt) {
        out = v->integer;
        return true;
    }
    // int64 values also arrive as strings in this codebase's JSON
    // (TDLib convention); accept a strict digit string too.
    if (v->type == Json::Type::String && !v->str.empty()) {
        size_t i = (v->str[0] == '-') ? 1 : 0;
        if (i == v->str.size()) return false;
        for (; i < v->str.size(); i++)
            if (v->str[i] < '0' || v->str[i] > '9') return false;
        try {
            out = std::stoll(v->str);
        } catch (...) {
            return false;
        }
        return true;
    }
    return false;
}

bool readBool(const Json &obj, const char *key, bool &out,
              bool required) {
    const Json *v = obj.find(key);
    if (!v) {
        out = false;
        return !required;
    }
    if (v->type != Json::Type::Bool) return false;
    out = v->boolean;
    return true;
}

}  // namespace

std::string defaultJournalPath(const std::string &dataDir) {
    std::string dir = dataDir;
    if (dir.empty()) {
        const char *env = std::getenv("TELIM_DATA_DIR");
        if (env && *env) {
            dir = env;
        } else {
            const char *home = std::getenv("HOME");
            dir = std::string(home && *home ? home : ".") +
                  "/.local/share/telim/tdlib";
        }
    }
    while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
    return dir + "/wallet-journal.json";
}

std::string serializeJournal(const std::vector<JournalEntry> &entries) {
    Json root = Json::makeObj();
    root.set("version", Json::makeInt(1));
    Json arr = Json::makeArr();
    for (const auto &e : entries) {
        // Whitelist: exactly these fields, nothing else can reach
        // disk — no phrase, key, password, comment or signed BOC
        // exists on JournalEntry to begin with.
        Json o = Json::makeObj();
        o.set("operation_id", Json::makeStr(e.operationId));
        o.set("recipient_address", Json::makeStr(e.recipientAddress));
        o.set("amount_nano", Json::makeInt(e.amountNano));
        o.set("gasless", Json::makeBool(e.gasless));
        o.set("msg_hash", Json::makeStr(e.msgHashBase64));
        o.set("tx_id", Json::makeStr(e.txId));
        o.set("resolved", Json::makeBool(e.resolved));
        o.set("created_unix", Json::makeInt(e.createdUnix));
        arr.push(std::move(o));
    }
    root.set("entries", std::move(arr));
    return root.dump();
}

bool parseJournal(const std::string &text,
                  std::vector<JournalEntry> &entriesOut) {
    entriesOut.clear();
    Json root;
    if (!jsonParse(text, root) || root.type != Json::Type::Object)
        return false;
    int64_t version = 0;
    if (!readInt(root, "version", version, true) || version != 1)
        return false;
    const Json *entries = root.find("entries");
    if (!entries || entries->type != Json::Type::Array) return false;
    std::vector<JournalEntry> parsed;
    for (const auto &item : entries->arr) {
        if (item.type != Json::Type::Object) return false;
        JournalEntry e;
        if (!readString(item, "operation_id", e.operationId, true) ||
            e.operationId.empty() ||
            !readString(item, "recipient_address",
                        e.recipientAddress, true) ||
            e.recipientAddress.empty() ||
            !readInt(item, "amount_nano", e.amountNano, true) ||
            e.amountNano <= 0 ||
            !readBool(item, "gasless", e.gasless, false) ||
            !readString(item, "msg_hash", e.msgHashBase64, false) ||
            !readString(item, "tx_id", e.txId, false) ||
            !readBool(item, "resolved", e.resolved, false) ||
            !readInt(item, "created_unix", e.createdUnix, false) ||
            e.createdUnix < 0) {
            entriesOut.clear();
            return false;
        }
        parsed.push_back(std::move(e));
    }
    entriesOut = std::move(parsed);
    return true;
}

JournalLoadStatus loadJournalFile(
    const std::string &path, std::vector<JournalEntry> &entriesOut) {
    entriesOut.clear();
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        std::error_code ec;
        return std::filesystem::exists(path, ec)
                   ? JournalLoadStatus::Corrupt
                   : JournalLoadStatus::Missing;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    if (in.bad()) return JournalLoadStatus::Corrupt;
    if (!parseJournal(ss.str(), entriesOut)) {
        entriesOut.clear();
        return JournalLoadStatus::Corrupt;
    }
    return JournalLoadStatus::Loaded;
}

bool saveJournalFile(const std::string &path,
                     const std::vector<JournalEntry> &entries) {
    if (path.empty()) return false;
    std::error_code ec;
    std::filesystem::path target(path);
    if (target.has_parent_path())
        std::filesystem::create_directories(target.parent_path(), ec);
    // Atomic replace: write the tmp file in the SAME directory, fsync
    // it, then rename over the target. A crash leaves either the old
    // journal or the new one, never a torn mix. Mode 0600: the
    // journal names recipients and amounts, so it is owner-only even
    // though it holds no secrets.
    std::string tmp = path + ".tmp";
    int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return false;
    std::string body = serializeJournal(entries);
    size_t done = 0;
    bool ok = true;
    while (done < body.size()) {
        ssize_t n = ::write(fd, body.data() + done, body.size() - done);
        if (n < 0) {
            if (errno == EINTR) continue;
            ok = false;
            break;
        }
        done += static_cast<size_t>(n);
    }
    if (ok && ::fsync(fd) != 0) ok = false;
    if (::close(fd) != 0) ok = false;
    if (!ok) {
        std::filesystem::remove(tmp, ec);
        return false;
    }
    std::filesystem::rename(tmp, target, ec);
    if (ec) {
        std::filesystem::remove(tmp, ec);
        return false;
    }
    return true;
}

std::vector<JournalEntry> reconcileJournal(
    const std::vector<JournalEntry> &entries) {
    std::vector<JournalEntry> out;
    for (const auto &e : entries) {
        if (e.resolved) continue;  // confirmed: history shows it
        // Duplicate operation id: the newest copy wins, in the
        // newest position.
        for (size_t i = 0; i < out.size(); i++) {
            if (out[i].operationId == e.operationId) {
                out.erase(out.begin() + static_cast<long>(i));
                break;
            }
        }
        out.push_back(e);
    }
    if (out.size() > kJournalMaxEntries)
        out.erase(out.begin(),
                  out.begin() + static_cast<long>(out.size() -
                                                  kJournalMaxEntries));
    return out;
}

}  // namespace telim::wallet
