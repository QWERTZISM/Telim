// Telim — TL serialisation of News MTProto requests.
//
// Bridges src/news/ builders (typed request = method + constructor
// id + JSON params) to the TL core in mtproto/tl.h. Field order
// and types come from the api.tl lines cited in
// src/news/news_requests.h. `flags.N?true` fields serialise as
// zero bytes (the flag bit is the whole encoding).
//
// Staged honestly: only builders whose parameters are scalars,
// strings, Bool or vectors thereof are serialised here. Builders
// carrying nested objects (InputPeer/InputChannel/FeedPosition/
// InputFeedPost/...) are refused with a named reason — they also
// need access-hash resolution from a live session, which does not
// exist yet. Nothing here sends anything; StubNewsTransport still
// refuses every send. UNVERIFIED against a live server.

#pragma once

#include <string>

#include "mtproto/tl.h"
#include "news/news_requests.h"

namespace telim::mtproto {

// Serialise one built News request to TL bytes. Returns false +
// reason for not-yet-serialised builders or malformed params.
bool serializeNewsRequest(const news::MtProtoRequest &request, Bytes &out,
                          std::string &error);

// True when serializeNewsRequest supports this method.
bool newsRequestSerializable(const std::string &method);

}  // namespace telim::mtproto
