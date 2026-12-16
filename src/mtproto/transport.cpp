// Telim — MTProto transport interface impl + foundation status.
// See transport.h.

#include "mtproto/transport.h"

namespace telim::mtproto {

bool LoopbackTransport::send(const Bytes &envelope, std::string &error) {
    (void)error;
    sent_.push_back(envelope);
    return true;
}

bool LoopbackTransport::recv(Bytes &envelope, std::string &error) {
    if (replies_.empty()) {
        error = "loopback transport: no scripted reply";
        return false;
    }
    envelope = std::move(replies_.front());
    replies_.pop_front();
    return true;
}

bool liveTransportAvailable() {
    // Stage 2 socket transport + session layer exist and are
    // loopback-tested, but no DC endpoint is configured and no
    // auth decision (fresh MTProto login vs import) has been made,
    // so nothing live is available to the UI yet.
    return false;
}

std::string foundationStatus() {
    return "MTProto stage 2 landed locally (TL/crypto/auth/framing "
           "foundation plus TCP intermediate/obfuscated2 transport, "
           "session layer, access-hash cache — loopback "
           "fake-server tested), but no DC endpoint or MTProto "
           "login is configured, so this is still not live";
}

}  // namespace telim::mtproto
