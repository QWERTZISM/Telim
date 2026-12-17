// Telim — call media foundation status (shared honest state).
// See udp_transport.h for what exists and what remains TODO(P3).

#pragma once

#include <string>

namespace telim::calls::media {

// False until the tgcalls E2E key exchange + reflector protocol
// land; the RTP/jitter/SRTP/UDP core alone is not a live call.
bool liveCallMediaAvailable();
std::string mediaFoundationStatus();

}  // namespace telim::calls::media
