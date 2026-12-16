// Telim — MTProto auth-key exchange as pure builder/parser steps.
//
// Fresh implementation from the public MTProto documentation
// (core.telegram.org/mtproto/auth_key) and the constructor lines
// in mtproto.tl:
//   req_pq_multi#be7e8ef1 nonce:int128 = ResPQ
//   resPQ#05162463 nonce:int128 server_nonce:int128 pq:string
//       server_public_key_fingerprints:Vector<long> = ResPQ
//   p_q_inner_data#83c95aec pq:string p:string q:string
//       nonce:int128 server_nonce:int128 new_nonce:int256
//   req_DH_params#d712e4be nonce:int128 server_nonce:int128
//       p:string q:string public_key_fingerprint:long
//       encrypted_data:string = Server_DH_Params
//   server_DH_params_fail#79cb045d nonce:int128
//       server_nonce:int128 new_nonce_hash:int128
//   server_DH_params_ok#d0e8075c nonce:int128 server_nonce:int128
//       encrypted_answer:string
//   server_DH_inner_data#b5890dba nonce:int128 server_nonce:int128
//       g:int dh_prime:string g_a:string server_time:int
//   client_DH_inner_data#6643b654 nonce:int128 server_nonce:int128
//       retry_id:long g_b:string
//   set_client_DH_params#f5045f1f nonce:int128 server_nonce:int128
//       encrypted_data:string = Set_client_DH_params_answer
//   dh_gen_ok#3bcbf734 / dh_gen_retry#46dc1fb9 / dh_gen_fail#a69dae02
//       nonce:int128 server_nonce:int128 new_nonce_hash{1,2,3}:int128
//
// NO socket I/O: each step consumes/produces TL byte strings. The
// caller owns transport (see transport.h — loopback fake only in
// this tranche). Randomness (nonce, new_nonce, DH exponent b) is
// injected so tests are deterministic. UNVERIFIED against a live
// server; verified end-to-end against an in-test fake server
// implementing the documented server side.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "mtproto/crypto.h"
#include "mtproto/tl.h"

namespace telim::mtproto {

// Factor a 64-bit semiprime pq (p < q, both prime) with Pollard's
// rho. Returns false when no nontrivial factor is found.
bool factorSemiprime(uint64_t pq, uint64_t &pOut, uint64_t &qOut);

// Big-endian minimal byte string for a uint64 (pq / p / q fields).
Bytes uint64ToBE(uint64_t v);
bool beToUint64(const Bytes &be, uint64_t &out);

struct ResPq {
    Int128 nonce{};
    Int128 serverNonce{};
    Bytes pq;  // big-endian
    std::vector<int64_t> fingerprints;
};

struct ServerDhInner {
    Int128 nonce{};
    Int128 serverNonce{};
    int32_t g = 0;
    Bytes dhPrime;  // big-endian
    Bytes gA;       // big-endian
    int32_t serverTime = 0;
};

enum class DhGenResult { Ok, Retry, Fail, Error };

// Client-side state machine. Steps must be called in order; each
// validates nonces against the previous step and fails with a
// human-readable error instead of producing a malformed request.
class AuthKeyExchange {
public:
    // Step 1: build req_pq_multi with the caller-supplied nonce.
    Bytes buildReqPqMulti(const Int128 &nonce);
    // Step 2: parse resPQ; factors pq. On success p()/q() valid.
    bool parseResPq(const Bytes &tl, std::string &error);
    // Step 3: build req_DH_params. `newNonce` is caller-supplied
    // randomness; the p_q_inner_data is RSA_PAD-encrypted with the
    // chosen server key (fingerprint must be one the server
    // offered in resPQ — checked).
    bool buildReqDhParams(const Int256 &newNonce, int64_t fingerprint,
                          const Bytes &modulusBE, const Bytes &exponentBE,
                          const RandomFill &random, Bytes &outTl,
                          std::string &error);
    // Step 4: parse server_DH_params_ok/fail, decrypt the answer
    // with the documented tmp AES key/iv, verify the SHA-1 prefix
    // and nonces, validate DH parameters (g range, 2048-bit safe
    // prime, g_a range). On fail-constructor, returns false with
    // error mentioning server_DH_params_fail.
    bool parseServerDhParams(const Bytes &tl, std::string &error);
    // Step 5: pick exponent b (caller-supplied 256 random bytes),
    // compute g_b and the auth key, build set_client_DH_params.
    bool buildSetClientDhParams(const Bytes &bRandom, int64_t retryId,
                                const RandomFill &random, Bytes &outTl,
                                std::string &error);
    // Step 6: parse dh_gen_ok/retry/fail and verify the
    // new_nonce_hash against the derived auth key.
    DhGenResult parseDhGenAnswer(const Bytes &tl, std::string &error);

    uint64_t p() const { return p_; }
    uint64_t q() const { return q_; }
    const ResPq &resPq() const { return resPq_; }
    const ServerDhInner &serverDh() const { return serverDh_; }
    // Valid after buildSetClientDhParams: 256-byte auth key and
    // the initial server salt (new_nonce[0:8] XOR server_nonce[0:8]
    // per the documentation).
    const Bytes &authKey() const { return authKey_; }
    int64_t initialServerSalt() const { return initialSalt_; }
    int64_t authKeyId() const;

private:
    Int128 nonce_{};
    ResPq resPq_;
    uint64_t p_ = 0;
    uint64_t q_ = 0;
    Int256 newNonce_{};
    bool haveNewNonce_ = false;
    ServerDhInner serverDh_;
    bool haveServerDh_ = false;
    Bytes authKey_;
    int64_t initialSalt_ = 0;
};

// new_nonce_hash{1,2,3}: bytes 4..20 of
// SHA1(new_nonce || byte(kind) || auth_key_aux_hash), where
// auth_key_aux_hash is the first 8 bytes of SHA1(auth_key).
Int128 newNonceHash(const Int256 &newNonce, const Bytes &authKey, int kind);

}  // namespace telim::mtproto
