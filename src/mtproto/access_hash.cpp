// Telim — MTProto access-hash cache. See access_hash.h.

#include "mtproto/access_hash.h"

namespace telim::mtproto {

const char *peerKindName(PeerKind kind) {
    switch (kind) {
        case PeerKind::User: return "user";
        case PeerKind::Chat: return "chat";
        case PeerKind::Channel: return "channel";
    }
    return "peer";
}

void AccessHashCache::put(PeerKind kind, int64_t id, int64_t accessHash) {
    Entry &e = entries_[{kind, id}];
    e.hasHash = true;
    e.accessHash = accessHash;
}

void AccessHashCache::notePresent(PeerKind kind, int64_t id) {
    // operator[] default-constructs a presence-only entry and leaves
    // an existing hash untouched.
    (void)entries_[{kind, id}];
}

std::optional<int64_t> AccessHashCache::get(PeerKind kind, int64_t id) const {
    const auto it = entries_.find({kind, id});
    if (it == entries_.end() || !it->second.hasHash) return std::nullopt;
    return it->second.accessHash;
}

bool AccessHashCache::has(PeerKind kind, int64_t id) const {
    return get(kind, id).has_value();
}

bool AccessHashCache::known(PeerKind kind, int64_t id) const {
    return entries_.find({kind, id}) != entries_.end();
}

bool AccessHashCache::hasAny(PeerKind kind) const {
    for (const auto &kv : entries_)
        if (kv.first.first == kind && kv.second.hasHash) return true;
    return false;
}

bool AccessHashCache::erase(PeerKind kind, int64_t id) {
    return entries_.erase({kind, id}) > 0;
}

void AccessHashCache::clear() { entries_.clear(); }

size_t AccessHashCache::hashCount() const {
    size_t n = 0;
    for (const auto &kv : entries_)
        if (kv.second.hasHash) ++n;
    return n;
}

bool AccessHashCache::ingestFromTlObject(const uint8_t *data, size_t len) {
    TlReader r(data, len);
    const uint32_t ctor = r.constructorId();
    if (!r.ok()) return false;
    // Parse fully first; mutate only on an exact, complete object.
    PeerKind kind = PeerKind::User;
    int64_t id = 0;
    std::optional<int64_t> hash;
    switch (ctor) {
        case kInputPeerUserId:
            kind = PeerKind::User;
            id = r.i64();
            hash = r.i64();
            break;
        case kInputPeerChatId:
            kind = PeerKind::Chat;
            id = r.i64();
            break;
        case kInputPeerChannelId:
        case kInputChannelId:
            kind = PeerKind::Channel;
            id = r.i64();
            hash = r.i64();
            break;
        case kInputChannelLegacyId:  // channel_id:int in old schemes
            kind = PeerKind::Channel;
            id = r.i32();
            hash = r.i64();
            break;
        case kPeerUserId:
            kind = PeerKind::User;
            id = r.i64();
            break;
        case kPeerChatId:
            kind = PeerKind::Chat;
            id = r.i64();
            break;
        case kPeerChannelId:
            kind = PeerKind::Channel;
            id = r.i64();
            break;
        default:
            return false;  // unknown constructor: not ours to guess
    }
    if (!r.ok() || !r.atEnd()) return false;
    if (hash) put(kind, id, *hash);
    else notePresent(kind, id);
    return true;
}

namespace {

bool missingHash(PeerKind kind, int64_t id, std::string &error) {
    error = "missing access_hash for " + std::string(peerKindName(kind)) +
            " " + std::to_string(id) +
            " (not in access-hash cache; refusing to send placeholder 0)";
    return false;
}

}  // namespace

bool appendInputPeer(TlWriter &w, const AccessHashCache &cache,
                     PeerKind kind, int64_t id, std::string &error) {
    switch (kind) {
        case PeerKind::Chat:  // inputPeerChat carries no hash
            w.constructorId(kInputPeerChatId);
            w.i64(id);
            return true;
        case PeerKind::User:
        case PeerKind::Channel: {
            const std::optional<int64_t> hash = cache.get(kind, id);
            if (!hash) return missingHash(kind, id, error);
            w.constructorId(kind == PeerKind::User ? kInputPeerUserId
                                                   : kInputPeerChannelId);
            w.i64(id);
            w.i64(*hash);
            return true;
        }
    }
    return missingHash(kind, id, error);
}

bool appendInputChannel(TlWriter &w, const AccessHashCache &cache,
                        int64_t channelId, std::string &error) {
    const std::optional<int64_t> hash =
        cache.get(PeerKind::Channel, channelId);
    if (!hash) return missingHash(PeerKind::Channel, channelId, error);
    w.constructorId(kInputChannelId);
    w.i64(channelId);
    w.i64(*hash);
    return true;
}

void appendPeer(TlWriter &w, PeerKind kind, int64_t id) {
    switch (kind) {
        case PeerKind::User: w.constructorId(kPeerUserId); break;
        case PeerKind::Chat: w.constructorId(kPeerChatId); break;
        case PeerKind::Channel: w.constructorId(kPeerChannelId); break;
    }
    w.i64(id);
}

}  // namespace telim::mtproto
