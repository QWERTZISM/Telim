// Telim — codec availability reporting. See codec.h for the Opus
// finding (runtime lib present, headers absent — no vendoring).

#include "calls/media/codec.h"

namespace telim::calls::media {

bool opusCodecAvailable() {
#ifdef TELIM_HAVE_OPUS
    return true;
#else
    return false;
#endif
}

std::string opusStatus() {
#ifdef TELIM_HAVE_OPUS
    return "Opus codec linked";
#else
    return "Opus unavailable: libopus runtime present but headers "
           "absent (no libopus-dev); NullCodec refuses honestly "
           "(TODO(P3))";
#endif
}

}  // namespace telim::calls::media
