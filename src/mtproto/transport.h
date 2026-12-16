// Telim — MTProto transport interface + foundation status.
//
// Staged foundation tranche: the TL core, crypto, auth-key
// exchange steps and message framing exist and are unit-tested
// offline, but there is NO live transport — no socket code, no
// DC endpoints, no session against a real server. The only
// IMtprotoTransport implementation is LoopbackTransport, a test
// fake with scripted replies. News and conference calls therefore
// remain honestly NotAvailable in the UI; their stub messages
// report this foundation state instead of claiming progress they
// do not have.
//
// Next stage (needs a user decision): socket transport (TCP,
// obfuscated2 / intermediate framing) plus either importing the
// existing TDLib session's auth key (not exposed by TDLib's JSON
// API — likely impossible) or a fresh MTProto login alongside
// TDLib. Neither is started here.

#pragma once

#include <deque>
#include <string>
#include <vector>

#include "mtproto/tl.h"

namespace telim::mtproto {

// Byte-pipe interface a future socket transport will implement.
// send/recv move whole MTProto envelopes (see framing.h); the
// transport framing (length prefixes etc.) belongs to the socket
// implementation, not here.
struct IMtprotoTransport {
    virtual ~IMtprotoTransport() = default;
    virtual bool send(const Bytes &envelope, std::string &error) = 0;
    // Returns false when no message is available / on error.
    virtual bool recv(Bytes &envelope, std::string &error) = 0;
    virtual bool isLive() const = 0;
};

// Test fake: records sent envelopes, replays scripted replies.
// Never touches the network.
class LoopbackTransport : public IMtprotoTransport {
public:
    void scriptReply(Bytes envelope) { replies_.push_back(std::move(envelope)); }
    const std::vector<Bytes> &sent() const { return sent_; }

    bool send(const Bytes &envelope, std::string &error) override;
    bool recv(Bytes &envelope, std::string &error) override;
    bool isLive() const override { return false; }

private:
    std::vector<Bytes> sent_;
    std::deque<Bytes> replies_;
};

// Honest foundation state, shared by the News stub and the
// conference-call stub so both report the same reality.
bool liveTransportAvailable();
std::string foundationStatus();

}  // namespace telim::mtproto
