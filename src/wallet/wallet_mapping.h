// Telim wallet — TDLib response mapping for history + collectibles.
//
// Parses tonWalletTransactions (td_api.tl:2724, the result of
// getTonWalletTransactions), a single tonWalletTransaction
// (td_api.tl:2718, getTonWalletTransaction /
// getTonWalletTransactionByMsgHash) and tonNfts (td_api.tl:2577, the
// result of getTonWalletNfts) into the wallet session model
// (wallet.h TxItem / Collectible). Fresh code; every field name
// follows td_api.tl.
//
// Honesty rules:
//   * Amounts are stored as magnitudes with `incoming` carrying the
//     direction; the signed TDLib amount is never shown signed twice.
//   * An unrecognized transaction type (or a malformed entry) still
//     produces a row — "Unknown transaction" with the raw type in
//     `kind`/`comment` as the trace — never a crash, never a silent
//     drop.
//   * Encrypted comments are carried verbatim with
//     commentEncrypted=true; the UI shows a locked cover, not the
//     ciphertext.
//   * int64 fields arrive as JSON strings in TDLib's JSON interface;
//     Json::asInt handles both forms.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "json.h"
#include "wallet/wallet.h"

namespace telim::wallet {

// One page of getTonWalletTransactions.
struct WalletHistoryPage {
    std::vector<TxItem> items;
    int64_t gramAmountNano = 0;  // tonWalletTransactions.gram_amount
    bool hasGramAmount = false;
    std::string nextOffset;  // "" = no more pages
};

// One page of getTonWalletNfts.
struct WalletNftsPage {
    std::vector<Collectible> items;
    std::string nextOffset;  // "" = no more pages
};

// "YYYY-MM-DD HH:MM" in local time, "" for a non-positive timestamp.
[[nodiscard]] std::string formatWalletTxDate(int64_t unixSeconds);

// Maps one tonWalletTransaction object. Returns false only when the
// value is not an object at all; `out` then holds a generic unknown
// row so callers can still show a trace.
bool parseTonWalletTransaction(const Json &tx, TxItem &out);

// Maps a tonWalletTransactions object. False when @type is not
// "tonWalletTransactions" or `transactions` is not an array; `out`
// is reset either way.
bool parseTonWalletTransactions(const Json &frame, WalletHistoryPage &out);

// Maps one tonNft object (td_api.tl:2572). A null/non-object value
// yields a generic "Unnamed NFT" collectible with no address.
[[nodiscard]] Collectible parseTonNft(const Json &nft);

// Maps a tonNfts object. False when @type is not "tonNfts" or `nfts`
// is not an array; `out` is reset either way.
bool parseTonNfts(const Json &frame, WalletNftsPage &out);

}  // namespace telim::wallet
