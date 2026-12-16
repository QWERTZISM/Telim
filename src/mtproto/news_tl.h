// Telim — TL serialisation of News MTProto requests.
//
// Bridges src/news/ builders (typed request = method + constructor
// id + JSON params) to the TL core in mtproto/tl.h. Field order
// and types come from the api.tl lines cited in
// src/news/news_requests.h. `flags.N?true` fields serialise as
// zero bytes (the flag bit is the whole encoding).
//
// Two entry points, staged honestly:
//   * serializeNewsRequest(request, ...) — scalar builders only
//     (scalars/strings/Bool/vectors thereof), exactly as the
//     foundation tranche shipped. Nested-object builders are
//     refused with a named reason. Kept unchanged so existing
//     callers/tests keep their contract.
//   * serializeNewsRequest(request, cache, ...) — additionally
//     serialises the nested builders (InputPeer/InputChannel/
//     FeedPosition/FeedSourcesSettings/InputFeedPost/
//     InputFeedEvent/InputMessageReadMetric/InputDialogPeer),
//     resolving access hashes from `cache`. The builders' JSON
//     access_hash 0 placeholder is NEVER emitted: a peer whose
//     hash is absent from the cache is an honest refusal naming
//     the peer id. FeedPosition carries a plain Peer (no hash),
//     so feed.getFeed/feed.readFeed serialise with an empty cache.
// Nothing here sends anything; StubNewsTransport still refuses
// every send. UNVERIFIED against a live server.

#pragma once

#include <string>

#include "mtproto/access_hash.h"
#include "mtproto/tl.h"
#include "news/news_requests.h"

namespace telim::mtproto {

// Serialise one built News request to TL bytes (scalar builders
// only; nested builders refused). Returns false + reason for
// not-yet-serialised builders or malformed params.
bool serializeNewsRequest(const news::MtProtoRequest &request, Bytes &out,
                          std::string &error);

// Cache-aware overload: also serialises nested-object builders,
// resolving InputPeer/InputChannel access hashes from `cache`.
// Absent hash -> false + error naming the peer id.
bool serializeNewsRequest(const news::MtProtoRequest &request,
                          const AccessHashCache &cache, Bytes &out,
                          std::string &error);

// True when the scalar-only overload supports this method.
bool newsRequestSerializable(const std::string &method);

// Cache-aware support check. True for scalar builders, for nested
// builders needing no hash (feed.getFeed, feed.readFeed), and for
// hash-needing nested builders when the cache holds at least one
// channel hash. That last case is necessary, not sufficient — the
// concrete peer's hash is checked at serialise time, which refuses
// by peer id. Unknown methods are false.
bool newsRequestSerializable(const std::string &method,
                             const AccessHashCache &cache);

}  // namespace telim::mtproto
