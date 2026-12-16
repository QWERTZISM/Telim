// Telim — MTProto access-hash cache (stage 2, worker C).
//
// InputPeer/InputChannel constructors for users and channels carry
// an access_hash that only a live session can learn (from dialogs,
// updates and the user/chat/channel objects embedded in responses).
// Builders in src/news/ emit access_hash 0 as an explicit
// placeholder; this cache is where the transport resolves the real
// value from, and serialisation MUST refuse when it is absent
// (see mtproto/news_tl.h) rather than sending the placeholder.
//
// Population source for the live stage (TODO, not implemented here):
// the session layer will feed every user/chat/channel object it
// decodes from updates/dialogs/history responses into this cache
// (those objects carry id + access_hash), plus ingestFromTlObject()
// for standalone InputPeer/Peer objects. Full user#/chat#/channel#
// objects are deliberately NOT parsed here — they are large,
// flags-heavy constructors owned by the future response decoder;
// this file handles only the small peer constructors below.
//
// No persistence, on purpose: access hashes are session-scoped
// capability tokens (knowing one lets a client address that peer).
// They are re-learned from the server each session, can rotate,
// and writing them to disk would create a secret-bearing file for
// no benefit. The cache lives and dies with the session object.
//
// Thread-safety: NONE. Single-threaded use only (the future session
// layer owns it on its own thread); no locks are taken.
//
// Constructor ids from api.tl (tdesktop scheme, dev HEAD 0dd1acb):
//   inputPeerUser#dde8a54c user_id:long access_hash:long
//   inputPeerChat#35a95cb9 chat_id:long
//   inputPeerChannel#27bcbbfc channel_id:long access_hash:long
//   inputChannel#f35aec28 channel_id:long access_hash:long
//   peerUser#59511722 user_id:long
//   peerChat#36c6019a chat_id:long
//   peerChannel#a2a5371e channel_id:long
// Note: older schemes had inputChannel#afeb712e with channel_id:int;
// ingest accepts that legacy form too, serialisation always emits
// the current long form. UNVERIFIED against a live server.

#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>

#include "mtproto/tl.h"

namespace telim::mtproto {

enum class PeerKind { User, Chat, Channel };

const char *peerKindName(PeerKind kind);

constexpr uint32_t kInputPeerUserId = 0xdde8a54cu;
constexpr uint32_t kInputPeerChatId = 0x35a95cb9u;
constexpr uint32_t kInputPeerChannelId = 0x27bcbbfcu;
constexpr uint32_t kInputChannelId = 0xf35aec28u;
constexpr uint32_t kInputChannelLegacyId = 0xafeb712eu;  // id:int form
constexpr uint32_t kPeerUserId = 0x59511722u;
constexpr uint32_t kPeerChatId = 0x36c6019au;
constexpr uint32_t kPeerChannelId = 0xa2a5371eu;

class AccessHashCache {
public:
    // Records (or replaces) the access_hash for a peer.
    void put(PeerKind kind, int64_t id, int64_t accessHash);
    // Records that a peer exists without a hash (from peer* objects).
    // Never clobbers an already-known hash.
    void notePresent(PeerKind kind, int64_t id);

    // The access_hash, or nullopt when unknown / presence-only.
    std::optional<int64_t> get(PeerKind kind, int64_t id) const;
    // True when a usable access_hash is known (presence-only = false).
    bool has(PeerKind kind, int64_t id) const;
    // True when the peer is known at all, hash or not.
    bool known(PeerKind kind, int64_t id) const;
    // True when at least one usable hash of this kind is cached.
    bool hasAny(PeerKind kind) const;

    bool erase(PeerKind kind, int64_t id);  // true when an entry went
    void clear();
    size_t size() const { return entries_.size(); }  // incl. presence-only
    size_t hashCount() const;                        // usable hashes only

    // Parses ONE standalone TL peer object (the constructors listed
    // in the header comment) and folds it into the cache: input*
    // forms store the hash, peer* forms record presence only.
    // Returns false — cache untouched — for unknown constructors,
    // truncated input, or trailing bytes.
    bool ingestFromTlObject(const uint8_t *data, size_t len);
    bool ingestFromTlObject(const Bytes &bytes) {
        return ingestFromTlObject(bytes.data(), bytes.size());
    }

private:
    struct Entry {
        bool hasHash = false;
        int64_t accessHash = 0;
    };
    std::map<std::pair<PeerKind, int64_t>, Entry> entries_;
};

// Serialisation helpers shared by request writers. Each appends the
// boxed constructor to `w`. User/Channel forms need a cached hash:
// absent hash -> false + error naming the peer, nothing appended
// for that peer. Chat needs no hash in TL and always succeeds.
bool appendInputPeer(TlWriter &w, const AccessHashCache &cache,
                     PeerKind kind, int64_t id, std::string &error);
bool appendInputChannel(TlWriter &w, const AccessHashCache &cache,
                        int64_t channelId, std::string &error);
// peerUser/peerChat/peerChannel: id only, never needs a hash.
void appendPeer(TlWriter &w, PeerKind kind, int64_t id);

}  // namespace telim::mtproto
