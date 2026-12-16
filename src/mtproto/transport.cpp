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
    // No socket transport exists yet (staged foundation only).
    return false;
}

std::string foundationStatus() {
    return "MTProto core foundation landed locally (TL serialisation, "
           "AES-IGE/SHA/RSA_PAD crypto, auth-key exchange steps, "
           "MTProto 2.0 framing — offline unit-tested), but the "
           "socket transport/session is not live yet, so this is "
           "still not available";
}

}  // namespace telim::mtproto
