// Telim — MTProto session layer (stage 2, worker B).
//
// Pure state machine over the stage-1 foundation (tl/crypto/framing):
// no sockets, no live Telegram connection, no credentials. Clock and
// randomness are injected so every behaviour is offline-testable.
//
// Responsibilities:
//   * outgoing envelope fields: server salt (incl. future_salts
//     windows and bad_server_salt adoption), session id, seq_no
//     parity (content-related 2n+1, non-content 2n), monotonic
//     client msg_ids (low two bits zero);
//   * pending-RPC tracking for msgs_ack / rpc_result / resend;
//   * incoming dispatch of the MTProto service constructors listed
//     below into SessionEvent values (containers and gzip_packed are
//     recursively dispatched, flattened after their marker event);
//   * server msg_id validation and seq_no parity surfacing.
//
// Constructor ids are from mtproto.tl as remembered from the public
// schema (core.telegram.org/mtproto) — UNVERIFIED against a live
// server; nothing here has talked to one.
//
// gzip_packed unpacking uses zlib when <zlib.h> is present at
// compile time (then the final binary must link -lz); otherwise a
// GzipPacked event carries an honest unsupported error instead of
// silently dropping the payload.

#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "mtproto/crypto.h"
#include "mtproto/framing.h"
#include "mtproto/tl.h"

namespace telim::mtproto {

// ---- mtproto.tl constructor ids (UNVERIFIED, see header note) ----
constexpr uint32_t kRpcResultId = 0xf35c6d01u;
constexpr uint32_t kMsgContainerId = 0x73f1f8dcu;
constexpr uint32_t kGzipPackedId = 0x3072cfa1u;
constexpr uint32_t kMsgsAckId = 0x62d6b459u;
constexpr uint32_t kBadServerSaltId = 0xedab447bu;
constexpr uint32_t kBadMsgNotificationId = 0xa7eff811u;
constexpr uint32_t kPingId = 0x7abe77ecu;
constexpr uint32_t kPongId = 0x347773c5u;
constexpr uint32_t kPingDelayDisconnectId = 0xf3427b8cu;
constexpr uint32_t kFutureSaltsId = 0xae500895u;
constexpr uint32_t kFutureSaltId = 0x0949d9dcu;
constexpr uint32_t kGetFutureSaltsId = 0xb921bd04u;
constexpr uint32_t kNewSessionCreatedId = 0x9ec20908u;
constexpr uint32_t kMsgsStateReqId = 0xda69fb52u;
constexpr uint32_t kMsgsStateInfoId = 0x04deb57du;
constexpr uint32_t kMsgsAllInfoId = 0x8cc0d131u;
constexpr uint32_t kMsgDetailedInfoId = 0x276d3ec6u;
constexpr uint32_t kMsgNewDetailedInfoId = 0x809db6dfu;
constexpr uint32_t kMsgResendReqId = 0x7d861a08u;
constexpr uint32_t kRpcDropAnswerId = 0x58e4a740u;
constexpr uint32_t kRpcAnswerUnknownId = 0x5e2ad36eu;
constexpr uint32_t kRpcAnswerDroppedRunningId = 0xcd78e586u;
constexpr uint32_t kRpcAnswerDroppedId = 0xa43ad8b7u;

// Documented server msg_id rules (UNVERIFIED live): low two bits
// 01 = response to a client message, 11 = server notification;
// 00/10 are client-originated and invalid from the server. The
// high 32 bits are unix seconds; mirroring the documented client
// bounds, a server msg_id more than kMsgIdMaxFutureSeconds ahead
// of the local clock or more than kMsgIdMaxPastSeconds behind it
// is rejected, as is any replay/duplicate inside the seen window.
constexpr int64_t kMsgIdMaxFutureSeconds = 30;
constexpr int64_t kMsgIdMaxPastSeconds = 300;

struct FutureSalt {
    int32_t validSince = 0;
    int32_t validUntil = 0;
    int64_t salt = 0;
};

struct PendingRpc {
    int64_t sentAt = 0;          // unix seconds (injected clock)
    bool contentRelated = true;
    Bytes body;                  // kept so resend is possible
};

enum class SessionEventType {
    RpcResult,
    MsgContainer,       // marker; inner events follow in the list
    GzipPacked,         // unpackedBytes set; inner events follow
    MsgsAck,
    BadServerSalt,
    BadMsgNotification,
    Ping,
    Pong,
    FutureSalts,
    NewSessionCreated,
    MsgsStateReq,
    MsgsStateInfo,
    MsgsAllInfo,
    MsgDetailedInfo,
    MsgNewDetailedInfo,
    MsgResendReq,
    RpcDropAnswer,
    RpcAnswerUnknown,
    RpcAnswerDroppedRunning,
    RpcAnswerDropped,
    Unknown,            // unknown constructor id, never a crash
    Error,              // malformed / rejected input, see error
    SeqParityViolation, // surfaced, message still dispatched
};

// One dispatched incoming message. Fields are used per type:
//   RpcResult: reqMsgId, resultBytes (raw TL object bytes)
//   MsgContainer: innerCount
//   GzipPacked: unpackedBytes (or error when unsupported/corrupt)
//   MsgsAck/MsgsStateReq/MsgResendReq/MsgsAllInfo: msgIds
//   BadServerSalt: badMsgId, badMsgSeqNo, errorCode, newSalt,
//                  resendMsgIds (pending at adoption time)
//   BadMsgNotification: badMsgId, badMsgSeqNo, errorCode,
//                  classification (human-readable, documented codes)
//   Ping: pingId (+disconnectDelay for ping_delay_disconnect)
//   Pong: msgId (the ping's msg_id), pingId
//   FutureSalts: reqMsgId, serverNow, salts
//   NewSessionCreated: firstMsgId, uniqueId, newSalt
//   MsgsStateInfo: reqMsgId, info
//   MsgsAllInfo: msgIds, info
//   MsgDetailedInfo: msgId, answerMsgId, byteCount, status
//   MsgNewDetailedInfo: answerMsgId, byteCount, status
//   RpcDropAnswer: reqMsgId
//   RpcAnswerDropped: msgId, seqNo, byteCount
//   Unknown: constructorId, resultBytes (remaining raw bytes)
//   Error/SeqParityViolation: error, msgId/seqNo when known
struct SessionEvent {
    SessionEventType type = SessionEventType::Unknown;
    uint32_t constructorId = 0;
    int64_t msgId = 0;      // envelope/inner msg_id when known
    int32_t seqNo = 0;
    int64_t reqMsgId = 0;
    int64_t badMsgId = 0;
    int32_t badMsgSeqNo = 0;
    int32_t errorCode = 0;
    int64_t newSalt = 0;
    int64_t pingId = 0;
    int32_t disconnectDelay = 0;
    int64_t firstMsgId = 0;
    int64_t uniqueId = 0;
    int64_t answerMsgId = 0;
    int32_t byteCount = 0;
    int32_t status = 0;
    int32_t serverNow = 0;
    int32_t innerCount = 0;
    Bytes resultBytes;
    Bytes unpackedBytes;
    std::vector<int64_t> msgIds;
    std::vector<int64_t> resendMsgIds;
    std::vector<FutureSalt> salts;
    std::string info;
    std::string classification;
    std::string error;
};

// Injected clock: unix seconds plus the fractional part placed in
// the low 32 bits of a client msg_id (low two bits are cleared).
struct SessionClock {
    std::function<int64_t()> unixSeconds;
    std::function<uint32_t()> fraction;  // may be empty -> 0
};

class MtprotoSessionLayer {
public:
    // sessionId 0 -> drawn from `random` (forced non-zero).
    MtprotoSessionLayer(Bytes authKey, int64_t serverSalt, int64_t sessionId,
                        SessionClock clock, RandomFill random);

    int64_t sessionId() const { return sessionId_; }
    int64_t storedSalt() const { return serverSalt_; }
    const Bytes &authKey() const { return authKey_; }
    int32_t contentSeqCounter() const { return seqCounter_; }
    const std::vector<FutureSalt> &futureSalts() const { return futureSalts_; }
    const std::map<int64_t, PendingRpc> &pending() const { return pending_; }

    int64_t nowSeconds() const;
    // Salt for the injected clock: a future_salts entry whose
    // [validSince, validUntil) window contains now wins (latest
    // validSince among matches); otherwise the stored salt.
    int64_t currentSalt() const;

    // Next strictly-increasing client msg_id (low two bits zero),
    // even if the clock stands still or runs backwards.
    int64_t nextClientMsgId();

    // Wrap a TL body in envelope fields and record it as pending.
    // seq_no: content-related 2n+1 (n = content messages so far),
    // non-content 2n. Salt is currentSalt() at wrap time.
    EncryptedMessage wrap(const Bytes &body, bool contentRelated);
    // wrap() + stage-1 encodeEncrypted (client direction).
    bool encodeOutgoing(const Bytes &body, bool contentRelated, Bytes &wireOut,
                        std::string &error);

    // Dispatch a decrypted server envelope: validates server
    // msg_id (low bits, time bounds, replay), session id and
    // seq_no parity (violation surfaced, body still dispatched),
    // then parses the body. A rejected msg_id yields one Error
    // event and the body is NOT dispatched.
    std::vector<SessionEvent> parseEncrypted(const EncryptedMessage &msg);
    // decodeEncrypted (server direction) + parseEncrypted.
    std::vector<SessionEvent> decodeIncoming(const Bytes &wire);
    // Dispatch a bare TL body (no envelope validation). Used for
    // container/gzip inners and by tests.
    std::vector<SessionEvent> parse(const Bytes &body);

    // Pending bookkeeping.
    bool isPending(int64_t msgId) const;
    // Pending ids sent at or before now - ageSeconds, oldest first.
    std::vector<int64_t> pendingOlderThan(int64_t ageSeconds) const;
    // Ids marked resend-needed by the last bad_server_salt (still
    // pending then); bodies remain available via pending().
    const std::vector<int64_t> &resendNeeded() const { return resendNeeded_; }
    void clearResendNeeded() { resendNeeded_.clear(); }

    // ---- outgoing service-message body builders (TL bytes) ----
    static Bytes buildPing(int64_t pingId);
    static Bytes buildPingDelayDisconnect(int64_t pingId, int32_t disconnectDelay);
    static Bytes buildMsgsAck(const std::vector<int64_t> &msgIds);
    static Bytes buildGetFutureSalts(int32_t num);
    static Bytes buildMsgResendReq(const std::vector<int64_t> &msgIds);
    static Bytes buildRpcDropAnswer(int64_t reqMsgId);
    static Bytes buildMsgsStateReq(const std::vector<int64_t> &msgIds);

    // Content-related classification used for seq parity checks
    // (UNVERIFIED live): service/ack-style constructors are
    // non-content; everything else, including unknown ids, is
    // treated as content-related.
    static bool isContentRelatedConstructor(uint32_t constructorId);
    // Human-readable classification of bad_msg_notification /
    // bad_server_salt error codes (documented table).
    static std::string classifyBadMsgError(int32_t errorCode);

private:
    void dispatch(const Bytes &body, int64_t envelopeMsgId, int32_t envelopeSeqNo,
                  bool haveEnvelope, int depth,
                  std::vector<SessionEvent> &out);
    // Returns empty string when valid; records the id when valid.
    std::string validateServerMsgId(int64_t msgId);
    void pruneSeenServerMsgIds();

    Bytes authKey_;
    int64_t serverSalt_ = 0;
    int64_t sessionId_ = 0;
    int32_t seqCounter_ = 0;  // content messages sent so far
    int64_t lastClientMsgId_ = 0;
    SessionClock clock_;
    RandomFill random_;
    std::map<int64_t, PendingRpc> pending_;
    std::vector<FutureSalt> futureSalts_;
    std::vector<int64_t> resendNeeded_;
    std::set<int64_t> seenServerMsgIds_;
};

}  // namespace telim::mtproto
