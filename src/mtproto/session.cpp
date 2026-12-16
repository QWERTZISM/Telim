// Telim — MTProto session layer. See session.h.

#include "mtproto/session.h"

#include <algorithm>
#include <cstring>

#if defined(__has_include)
#if __has_include(<zlib.h>)
#include <zlib.h>
#define TELIM_MTPROTO_HAVE_ZLIB 1
#endif
#endif

namespace telim::mtproto {

namespace {

constexpr int kMaxDispatchDepth = 8;
constexpr size_t kMaxSeenServerMsgIds = 10000;
constexpr size_t kMaxGzipUnpacked = 16u * 1024u * 1024u;

SessionEvent errorEvent(const std::string &message, int64_t msgId = 0,
                        int32_t seqNo = 0, uint32_t constructorId = 0) {
    SessionEvent e;
    e.type = SessionEventType::Error;
    e.error = message;
    e.msgId = msgId;
    e.seqNo = seqNo;
    e.constructorId = constructorId;
    return e;
}

// Boxed Vector<long>: vector constructor + count + longs.
bool readLongVector(TlReader &r, std::vector<int64_t> &out) {
    const int32_t count = r.vectorHeader();
    if (!r.ok() || count < 0 || static_cast<size_t>(count) > r.remaining() / 8)
        return false;
    out.clear();
    out.reserve(static_cast<size_t>(count));
    for (int32_t i = 0; i < count; ++i) out.push_back(r.i64());
    return r.ok();
}

Bytes buildLongVectorMessage(uint32_t id, const std::vector<int64_t> &ids) {
    TlWriter w;
    w.constructorId(id);
    w.vectorHeader(static_cast<int32_t>(ids.size()));
    for (int64_t v : ids) w.i64(v);
    return w.take();
}

#ifdef TELIM_MTPROTO_HAVE_ZLIB
bool gunzip(const Bytes &in, Bytes &out, std::string &error) {
    z_stream zs{};
    zs.next_in = const_cast<Bytef *>(in.data());
    zs.avail_in = static_cast<uInt>(in.size());
    if (inflateInit2(&zs, 15 + 16) != Z_OK) {  // gzip wrapper
        error = "gzip_packed: inflateInit failed";
        return false;
    }
    out.clear();
    uint8_t chunk[16384];
    int rc = Z_OK;
    while (rc == Z_OK) {
        zs.next_out = chunk;
        zs.avail_out = sizeof(chunk);
        rc = inflate(&zs, Z_NO_FLUSH);
        const size_t produced = sizeof(chunk) - zs.avail_out;
        if (out.size() + produced > kMaxGzipUnpacked) {
            inflateEnd(&zs);
            error = "gzip_packed: unpacked size exceeds cap";
            return false;
        }
        out.insert(out.end(), chunk, chunk + produced);
    }
    inflateEnd(&zs);
    if (rc != Z_STREAM_END) {
        error = "gzip_packed: corrupt gzip data";
        return false;
    }
    return true;
}
#endif

}  // namespace

MtprotoSessionLayer::MtprotoSessionLayer(Bytes authKey, int64_t serverSalt,
                                         int64_t sessionId, SessionClock clock,
                                         RandomFill random)
    : authKey_(std::move(authKey)),
      serverSalt_(serverSalt),
      sessionId_(sessionId),
      clock_(std::move(clock)),
      random_(std::move(random)) {
    if (sessionId_ == 0 && random_) {
        uint8_t buf[8] = {0};
        random_(buf, sizeof(buf));
        uint64_t v = 0;
        std::memcpy(&v, buf, sizeof(v));
        if (v == 0) v = 1;
        sessionId_ = static_cast<int64_t>(v);
    }
}

int64_t MtprotoSessionLayer::nowSeconds() const {
    return clock_.unixSeconds ? clock_.unixSeconds() : 0;
}

int64_t MtprotoSessionLayer::currentSalt() const {
    const int64_t now = nowSeconds();
    const FutureSalt *best = nullptr;
    for (const FutureSalt &s : futureSalts_) {
        if (now >= s.validSince && now < s.validUntil &&
            (best == nullptr || s.validSince > best->validSince))
            best = &s;
    }
    return best != nullptr ? best->salt : serverSalt_;
}

int64_t MtprotoSessionLayer::nextClientMsgId() {
    const uint32_t fraction = clock_.fraction ? clock_.fraction() : 0;
    int64_t candidate = makeMsgId(nowSeconds(), fraction);
    if (candidate <= lastClientMsgId_) candidate = lastClientMsgId_ + 4;
    // +4 keeps the low two bits zero; candidate from makeMsgId
    // already has them zero and lastClientMsgId_ does too.
    lastClientMsgId_ = candidate;
    return candidate;
}

EncryptedMessage MtprotoSessionLayer::wrap(const Bytes &body, bool contentRelated) {
    EncryptedMessage msg;
    msg.salt = currentSalt();
    msg.sessionId = sessionId_;
    msg.msgId = nextClientMsgId();
    msg.seqNo = contentRelated ? seqCounter_++ * 2 + 1 : seqCounter_ * 2;
    msg.body = body;
    PendingRpc pending;
    pending.sentAt = nowSeconds();
    pending.contentRelated = contentRelated;
    pending.body = body;
    pending_[msg.msgId] = std::move(pending);
    return msg;
}

bool MtprotoSessionLayer::encodeOutgoing(const Bytes &body, bool contentRelated,
                                         Bytes &wireOut, std::string &error) {
    if (!random_) {
        error = "no randomness source injected";
        return false;
    }
    const EncryptedMessage msg = wrap(body, contentRelated);
    return encodeEncrypted(authKey_, /*fromClient=*/true, msg, random_, wireOut,
                           error);
}

bool MtprotoSessionLayer::isPending(int64_t msgId) const {
    return pending_.find(msgId) != pending_.end();
}

std::vector<int64_t> MtprotoSessionLayer::pendingOlderThan(
    int64_t ageSeconds) const {
    std::vector<int64_t> out;
    const int64_t cutoff = nowSeconds() - ageSeconds;
    for (const auto &kv : pending_)
        if (kv.second.sentAt <= cutoff) out.push_back(kv.first);
    return out;  // map order = msg_id order = oldest first
}

std::string MtprotoSessionLayer::validateServerMsgId(int64_t msgId) {
    const uint64_t low = static_cast<uint64_t>(msgId) & 3u;
    if (low != 1 && low != 3)
        return "server msg_id low bits invalid (expected %4==1 response or "
               "%4==3 notification)";
    const int64_t msgSeconds = msgId >> 32;
    const int64_t now = nowSeconds();
    if (msgSeconds > now + kMsgIdMaxFutureSeconds)
        return "server msg_id too far in the future";
    if (msgSeconds < now - kMsgIdMaxPastSeconds)
        return "server msg_id too old";
    if (seenServerMsgIds_.count(msgId) != 0)
        return "server msg_id replay/duplicate rejected";
    seenServerMsgIds_.insert(msgId);
    pruneSeenServerMsgIds();
    return "";
}

void MtprotoSessionLayer::pruneSeenServerMsgIds() {
    const int64_t oldestKept = nowSeconds() - kMsgIdMaxPastSeconds;
    for (auto it = seenServerMsgIds_.begin(); it != seenServerMsgIds_.end();) {
        if ((*it >> 32) < oldestKept)
            it = seenServerMsgIds_.erase(it);
        else
            ++it;
    }
    while (seenServerMsgIds_.size() > kMaxSeenServerMsgIds)
        seenServerMsgIds_.erase(seenServerMsgIds_.begin());
}

std::vector<SessionEvent> MtprotoSessionLayer::parseEncrypted(
    const EncryptedMessage &msg) {
    std::vector<SessionEvent> out;
    if (msg.sessionId != sessionId_) {
        out.push_back(errorEvent("session_id mismatch", msg.msgId, msg.seqNo));
        return out;
    }
    const std::string invalid = validateServerMsgId(msg.msgId);
    if (!invalid.empty()) {
        out.push_back(errorEvent(invalid, msg.msgId, msg.seqNo));
        return out;
    }
    dispatch(msg.body, msg.msgId, msg.seqNo, /*haveEnvelope=*/true, 0, out);
    return out;
}

std::vector<SessionEvent> MtprotoSessionLayer::decodeIncoming(const Bytes &wire) {
    EncryptedMessage msg;
    std::string error;
    if (!decodeEncrypted(authKey_, /*fromClient=*/false, wire, msg, error)) {
        return {errorEvent("decodeEncrypted failed: " + error)};
    }
    return parseEncrypted(msg);
}

std::vector<SessionEvent> MtprotoSessionLayer::parse(const Bytes &body) {
    std::vector<SessionEvent> out;
    dispatch(body, 0, 0, /*haveEnvelope=*/false, 0, out);
    return out;
}

bool MtprotoSessionLayer::isContentRelatedConstructor(uint32_t id) {
    switch (id) {
        case kMsgContainerId:
        case kMsgsAckId:
        case kBadServerSaltId:
        case kBadMsgNotificationId:
        case kFutureSaltsId:
        case kNewSessionCreatedId:
        case kMsgsStateReqId:
        case kMsgsStateInfoId:
        case kMsgsAllInfoId:
        case kMsgDetailedInfoId:
        case kMsgNewDetailedInfoId:
        case kMsgResendReqId:
            return false;
        default:
            // rpc_result, gzip_packed, ping/pong, get_future_salts,
            // rpc_drop_answer, rpc_answer_* and unknown constructors.
            return true;
    }
}

std::string MtprotoSessionLayer::classifyBadMsgError(int32_t code) {
    // Documented bad_msg_notification error codes (UNVERIFIED live).
    switch (code) {
        case 16: return "msg_id too low (time sync / resend with new msg_id)";
        case 17: return "msg_id too high (time sync / resend with new msg_id)";
        case 18: return "incorrect msg_id low bits";
        case 19: return "duplicate msg_id (already received)";
        case 20: return "message too old, cannot be resent";
        case 32: return "seq_no too low";
        case 33: return "seq_no too high";
        case 34: return "even seq_no for content-related message";
        case 35: return "odd seq_no for non-content message";
        case 48: return "incorrect server salt (adopt via bad_server_salt)";
        case 64: return "invalid container";
        default: return "unknown bad_msg error code";
    }
}

void MtprotoSessionLayer::dispatch(const Bytes &body, int64_t envelopeMsgId,
                                   int32_t envelopeSeqNo, bool haveEnvelope,
                                   int depth, std::vector<SessionEvent> &out) {
    if (depth > kMaxDispatchDepth) {
        out.push_back(errorEvent("dispatch nesting too deep", envelopeMsgId,
                                 envelopeSeqNo));
        return;
    }
    TlReader r(body);
    const uint32_t id = r.constructorId();
    if (!r.ok()) {
        out.push_back(errorEvent("empty/truncated body", envelopeMsgId,
                                 envelopeSeqNo));
        return;
    }
    if (haveEnvelope) {
        const bool content = isContentRelatedConstructor(id);
        const bool odd = (envelopeSeqNo & 1) != 0;
        if (content != odd) {
            SessionEvent e;
            e.type = SessionEventType::SeqParityViolation;
            e.constructorId = id;
            e.msgId = envelopeMsgId;
            e.seqNo = envelopeSeqNo;
            e.error = content ? "content-related message with even seq_no"
                              : "non-content message with odd seq_no";
            out.push_back(std::move(e));
            // Surfaced, not dropped: dispatch continues below.
        }
    }

    SessionEvent e;
    e.constructorId = id;
    e.msgId = envelopeMsgId;
    e.seqNo = envelopeSeqNo;
    auto malformed = [&]() {
        out.push_back(errorEvent("malformed/truncated service message",
                                 envelopeMsgId, envelopeSeqNo, id));
    };

    switch (id) {
        case kRpcResultId: {
            e.type = SessionEventType::RpcResult;
            e.reqMsgId = r.i64();
            if (!r.ok()) return malformed();
            e.resultBytes.assign(body.begin() + static_cast<std::ptrdiff_t>(r.pos()),
                                 body.end());
            pending_.erase(e.reqMsgId);  // result implies ack
            out.push_back(std::move(e));
            return;
        }
        case kMsgContainerId: {
            // messages: bare count, then per message
            // msg_id:long seq_no:int bytes:int body (UNVERIFIED).
            const int32_t count = r.i32();
            if (!r.ok() || count < 0 ||
                static_cast<size_t>(count) > r.remaining() / 16)
                return malformed();
            e.type = SessionEventType::MsgContainer;
            e.innerCount = count;
            out.push_back(e);
            for (int32_t i = 0; i < count; ++i) {
                const int64_t innerMsgId = r.i64();
                const int32_t innerSeqNo = r.i32();
                const int32_t innerBytes = r.i32();
                if (!r.ok() || innerBytes < 0 ||
                    static_cast<size_t>(innerBytes) > r.remaining()) {
                    out.push_back(errorEvent("malformed container inner message",
                                             innerMsgId, innerSeqNo, id));
                    return;
                }
                Bytes inner(body.begin() + static_cast<std::ptrdiff_t>(r.pos()),
                            body.begin() +
                                static_cast<std::ptrdiff_t>(r.pos() + innerBytes));
                // Advance r past the inner body.
                Bytes skip(static_cast<size_t>(innerBytes));
                r.raw(skip.data(), skip.size());
                const std::string invalid = validateServerMsgId(innerMsgId);
                if (!invalid.empty()) {
                    out.push_back(errorEvent(invalid, innerMsgId, innerSeqNo, id));
                    continue;
                }
                dispatch(inner, innerMsgId, innerSeqNo, /*haveEnvelope=*/true,
                         depth + 1, out);
            }
            return;
        }
        case kGzipPackedId: {
            e.type = SessionEventType::GzipPacked;
            const Bytes packed = r.bytes();
            if (!r.ok()) return malformed();
#ifdef TELIM_MTPROTO_HAVE_ZLIB
            std::string gzError;
            if (!gunzip(packed, e.unpackedBytes, gzError)) {
                e.error = gzError;
                out.push_back(std::move(e));
                return;
            }
            Bytes unpacked = e.unpackedBytes;
            out.push_back(std::move(e));
            dispatch(unpacked, envelopeMsgId, envelopeSeqNo,
                     /*haveEnvelope=*/false, depth + 1, out);
#else
            e.error = "gzip_packed unsupported: built without zlib";
            out.push_back(std::move(e));
#endif
            return;
        }
        case kMsgsAckId: {
            e.type = SessionEventType::MsgsAck;
            if (!readLongVector(r, e.msgIds)) return malformed();
            for (int64_t acked : e.msgIds) pending_.erase(acked);
            out.push_back(std::move(e));
            return;
        }
        case kBadServerSaltId: {
            e.type = SessionEventType::BadServerSalt;
            e.badMsgId = r.i64();
            e.badMsgSeqNo = r.i32();
            e.errorCode = r.i32();
            e.newSalt = r.i64();
            if (!r.ok()) return malformed();
            e.classification = classifyBadMsgError(e.errorCode);
            // Adopt immediately; pending messages were sent under
            // the old salt and must be resent.
            serverSalt_ = e.newSalt;
            futureSalts_.clear();
            resendNeeded_.clear();
            for (const auto &kv : pending_) resendNeeded_.push_back(kv.first);
            e.resendMsgIds = resendNeeded_;
            out.push_back(std::move(e));
            return;
        }
        case kBadMsgNotificationId: {
            e.type = SessionEventType::BadMsgNotification;
            e.badMsgId = r.i64();
            e.badMsgSeqNo = r.i32();
            e.errorCode = r.i32();
            if (!r.ok()) return malformed();
            e.classification = classifyBadMsgError(e.errorCode);
            out.push_back(std::move(e));
            return;
        }
        case kPingId: {
            e.type = SessionEventType::Ping;
            e.pingId = r.i64();
            if (!r.ok()) return malformed();
            out.push_back(std::move(e));
            return;
        }
        case kPingDelayDisconnectId: {
            e.type = SessionEventType::Ping;
            e.pingId = r.i64();
            e.disconnectDelay = r.i32();
            if (!r.ok()) return malformed();
            out.push_back(std::move(e));
            return;
        }
        case kPongId: {
            e.type = SessionEventType::Pong;
            e.msgId = r.i64();  // msg_id of the ping (schema field)
            e.pingId = r.i64();
            if (!r.ok()) return malformed();
            out.push_back(std::move(e));
            return;
        }
        case kFutureSaltsId: {
            e.type = SessionEventType::FutureSalts;
            e.reqMsgId = r.i64();
            e.serverNow = r.i32();
            const int32_t count = r.vectorHeader();
            if (!r.ok() || count < 0 ||
                static_cast<size_t>(count) > r.remaining() / 20)
                return malformed();
            for (int32_t i = 0; i < count; ++i) {
                if (!r.expectConstructor(kFutureSaltId)) return malformed();
                FutureSalt s;
                s.validSince = r.i32();
                s.validUntil = r.i32();
                s.salt = r.i64();
                if (!r.ok()) return malformed();
                e.salts.push_back(s);
            }
            futureSalts_ = e.salts;
            pending_.erase(e.reqMsgId);
            out.push_back(std::move(e));
            return;
        }
        case kNewSessionCreatedId: {
            e.type = SessionEventType::NewSessionCreated;
            e.firstMsgId = r.i64();
            e.uniqueId = r.i64();
            e.newSalt = r.i64();
            if (!r.ok()) return malformed();
            serverSalt_ = e.newSalt;
            futureSalts_.clear();
            out.push_back(std::move(e));
            return;
        }
        case kMsgsStateReqId: {
            e.type = SessionEventType::MsgsStateReq;
            if (!readLongVector(r, e.msgIds)) return malformed();
            out.push_back(std::move(e));
            return;
        }
        case kMsgsStateInfoId: {
            e.type = SessionEventType::MsgsStateInfo;
            e.reqMsgId = r.i64();
            e.info = r.string();
            if (!r.ok()) return malformed();
            out.push_back(std::move(e));
            return;
        }
        case kMsgsAllInfoId: {
            e.type = SessionEventType::MsgsAllInfo;
            if (!readLongVector(r, e.msgIds)) return malformed();
            e.info = r.string();
            if (!r.ok()) return malformed();
            out.push_back(std::move(e));
            return;
        }
        case kMsgDetailedInfoId: {
            e.type = SessionEventType::MsgDetailedInfo;
            e.msgId = r.i64();
            e.answerMsgId = r.i64();
            e.byteCount = r.i32();
            e.status = r.i32();
            if (!r.ok()) return malformed();
            out.push_back(std::move(e));
            return;
        }
        case kMsgNewDetailedInfoId: {
            e.type = SessionEventType::MsgNewDetailedInfo;
            e.answerMsgId = r.i64();
            e.byteCount = r.i32();
            e.status = r.i32();
            if (!r.ok()) return malformed();
            out.push_back(std::move(e));
            return;
        }
        case kMsgResendReqId: {
            e.type = SessionEventType::MsgResendReq;
            if (!readLongVector(r, e.msgIds)) return malformed();
            out.push_back(std::move(e));
            return;
        }
        case kRpcDropAnswerId: {
            e.type = SessionEventType::RpcDropAnswer;
            e.reqMsgId = r.i64();
            if (!r.ok()) return malformed();
            out.push_back(std::move(e));
            return;
        }
        case kRpcAnswerUnknownId: {
            e.type = SessionEventType::RpcAnswerUnknown;
            out.push_back(std::move(e));
            return;
        }
        case kRpcAnswerDroppedRunningId: {
            e.type = SessionEventType::RpcAnswerDroppedRunning;
            out.push_back(std::move(e));
            return;
        }
        case kRpcAnswerDroppedId: {
            e.type = SessionEventType::RpcAnswerDropped;
            e.msgId = r.i64();
            e.seqNo = r.i32();
            e.byteCount = r.i32();
            if (!r.ok()) return malformed();
            out.push_back(std::move(e));
            return;
        }
        default: {
            e.type = SessionEventType::Unknown;
            e.resultBytes.assign(body.begin() + static_cast<std::ptrdiff_t>(r.pos()),
                                 body.end());
            out.push_back(std::move(e));
            return;
        }
    }
}

// ---- builders ----

Bytes MtprotoSessionLayer::buildPing(int64_t pingId) {
    TlWriter w;
    w.constructorId(kPingId);
    w.i64(pingId);
    return w.take();
}

Bytes MtprotoSessionLayer::buildPingDelayDisconnect(int64_t pingId,
                                                    int32_t disconnectDelay) {
    TlWriter w;
    w.constructorId(kPingDelayDisconnectId);
    w.i64(pingId);
    w.i32(disconnectDelay);
    return w.take();
}

Bytes MtprotoSessionLayer::buildMsgsAck(const std::vector<int64_t> &msgIds) {
    return buildLongVectorMessage(kMsgsAckId, msgIds);
}

Bytes MtprotoSessionLayer::buildGetFutureSalts(int32_t num) {
    TlWriter w;
    w.constructorId(kGetFutureSaltsId);
    w.i32(num);
    return w.take();
}

Bytes MtprotoSessionLayer::buildMsgResendReq(const std::vector<int64_t> &msgIds) {
    return buildLongVectorMessage(kMsgResendReqId, msgIds);
}

Bytes MtprotoSessionLayer::buildRpcDropAnswer(int64_t reqMsgId) {
    TlWriter w;
    w.constructorId(kRpcDropAnswerId);
    w.i64(reqMsgId);
    return w.take();
}

Bytes MtprotoSessionLayer::buildMsgsStateReq(const std::vector<int64_t> &msgIds) {
    return buildLongVectorMessage(kMsgsStateReqId, msgIds);
}

}  // namespace telim::mtproto
