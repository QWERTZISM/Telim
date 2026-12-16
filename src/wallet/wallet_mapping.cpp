// Telim wallet — TDLib history/collectibles mapping. See
// wallet_mapping.h. Field names follow td_api.tl (tonNft:2572,
// tonNfts:2577, TonWalletTransactionState:2600-2605,
// TonWalletTransactionType:2610-2705, tonWalletTransaction:2718,
// tonWalletTransactions:2724).

#include "wallet/wallet_mapping.h"

#include <cstdio>
#include <ctime>

namespace telim::wallet {
namespace {

std::string strField(const Json &obj, const char *key) {
    const Json *v = obj.find(key);
    return v ? v->asString() : std::string();
}

int64_t intField(const Json &obj, const char *key, int64_t fallback = 0) {
    const Json *v = obj.find(key);
    return v ? v->asInt(fallback) : fallback;
}

bool boolField(const Json &obj, const char *key) {
    const Json *v = obj.find(key);
    return v ? v->asBool(false) : false;
}

const Json *objField(const Json &obj, const char *key) {
    const Json *v = obj.find(key);
    return (v && v->isObject()) ? v : nullptr;
}

// Magnitude without overflow on INT64_MIN.
int64_t magnitude(int64_t v) {
    if (v >= 0) return v;
    return v == INT64_MIN ? INT64_MAX : -v;
}

// Splits a signed amount into magnitude + direction.
void setSignedAmount(TxItem &row, int64_t signedNano) {
    row.incoming = signedNano >= 0;
    row.amountNano = magnitude(signedNano);
}

// Fills the NFT/gift annotation from a type's `nft` field, which the
// scheme marks "may be null if unknown" for the gift-market types.
void setNftAnnotation(TxItem &row, const Json &type) {
    row.isCollectible = true;
    const Json *nft = objField(type, "nft");
    if (!nft) return;
    row.nftAddress = strField(*nft, "address");
    row.giftName = strField(*nft, "name");
    if (row.giftName.empty()) {
        if (const Json *gift = objField(*nft, "gift")) {
            row.giftName = strField(*gift, "name");
            if (row.giftName.empty())
                row.giftName = strField(*gift, "title");
        }
    }
}

// photoSize (td_api.tl:376): {type, photo:file, width, height,
// progressive_sizes}; file (td_api.tl:346): {id, size, expected_size,
// local:localFile, remote}. localFile.path (td_api.tl:325) names the
// cache file even while the download is still running, so the path
// is only exposed once is_downloading_completed — a partial file is
// never presented as the downloaded image (wallet tail worker C).
void setFileIdAndPath(const Json *file, int32_t &fileId,
                      std::string &path) {
    if (!file) return;
    fileId = static_cast<int32_t>(intField(*file, "id"));
    if (const Json *local = objField(*file, "local")) {
        if (boolField(*local, "is_downloading_completed"))
            path = strField(*local, "path");
    }
}

void setPhotoSize(const Json *size, int32_t &fileId, std::string &path,
                  int32_t *width, int32_t *height) {
    if (!size) return;
    if (width) *width = static_cast<int32_t>(intField(*size, "width"));
    if (height) *height = static_cast<int32_t>(intField(*size, "height"));
    setFileIdAndPath(objField(*size, "photo"), fileId, path);
}

}  // namespace

std::string formatWalletTxDate(int64_t unixSeconds) {
    if (unixSeconds <= 0) return std::string();
    std::time_t t = static_cast<std::time_t>(unixSeconds);
    std::tm tm{};
    if (!localtime_r(&t, &tm)) return std::string();
    char buf[32];
    if (std::strftime(buf, sizeof buf, "%Y-%m-%d %H:%M", &tm) == 0)
        return std::string();
    return buf;
}

bool parseTonWalletTransaction(const Json &tx, TxItem &out) {
    out = TxItem{};
    if (!tx.isObject()) {
        out.title = "Unknown transaction";
        out.status = "Unknown";
        out.comment = "Malformed transaction entry";
        return false;
    }
    out.id = strField(tx, "id");
    out.address = strField(tx, "peer_address");
    out.peerUserId = intField(tx, "peer_user_id");
    out.peerDomain = strField(tx, "peer_domain");
    out.dateUnix = intField(tx, "date");
    out.date = formatWalletTxDate(out.dateUnix);
    out.feeNano = magnitude(intField(tx, "fee_amount"));
    out.isSuspectedSpam = boolField(tx, "is_suspected_spam");

    // State: tonWalletTransactionStateSucceeded{tx_hash} /
    // tonWalletTransactionStateFailed. Anything else is honestly
    // "Unknown", never guessed as success.
    out.status = "Unknown";
    if (const Json *state = objField(tx, "state")) {
        const std::string stateType = state->tdType();
        if (stateType == "tonWalletTransactionStateSucceeded") {
            out.status = "Success";
            out.txHash = strField(*state, "tx_hash");
        } else if (stateType == "tonWalletTransactionStateFailed") {
            out.status = "Failed";
        }
    }

    const Json *type = objField(tx, "type");
    if (!type) {
        out.title = "Unknown transaction";
        out.comment = "Transaction without a type";
        return true;
    }
    out.kind = type->tdType();
    const std::string &kind = out.kind;

    if (kind == "tonWalletTransactionTypeOnRampDeposit") {
        setSignedAmount(out, intField(*type, "amount"));
        const std::string provider = strField(*type, "provider_name");
        out.title = provider.empty()
                        ? "On-ramp deposit"
                        : "Deposit via " + provider;
    } else if (kind == "tonWalletTransactionTypeTransfer") {
        setSignedAmount(out, intField(*type, "amount"));
        out.isGasless = boolField(*type, "is_gasless");
        out.comment = strField(*type, "comment");
        out.commentEncrypted = boolField(*type, "is_comment_encrypted");
        out.title = out.incoming ? "Received" : "Sent";
    } else if (kind == "tonWalletTransactionTypeNftTransfer") {
        setNftAnnotation(out, *type);
        out.incoming = !boolField(*type, "is_outgoing");
        out.comment = strField(*type, "comment");
        out.commentEncrypted = boolField(*type, "is_comment_encrypted");
        out.title = out.incoming ? "NFT received" : "NFT sent";
    } else if (kind == "tonWalletTransactionTypeTelegramGiftTransfer") {
        setNftAnnotation(out, *type);
        out.incoming = !boolField(*type, "is_outgoing");
        if (boolField(*type, "is_saved"))
            out.comment = "Shown on profile";
        out.title = out.incoming ? "Gift received" : "Gift sent";
    } else if (kind == "tonWalletTransactionTypeTelegramGiftPurchase") {
        setNftAnnotation(out, *type);
        // amount is always negative (paid).
        setSignedAmount(out, intField(*type, "amount"));
        out.incoming = false;
        out.title = "Gift purchased";
    } else if (kind == "tonWalletTransactionTypeTelegramGiftSale") {
        setNftAnnotation(out, *type);
        setSignedAmount(out, intField(*type, "amount"));
        out.incoming = true;
        out.title = "Gift sold";
    } else if (kind == "tonWalletTransactionTypeTelegramGiftListing") {
        setNftAnnotation(out, *type);
        // amount is the signed cost incl. refunds; price is the new
        // listing price, old_price 0 when it was not on sale before.
        setSignedAmount(out, intField(*type, "amount"));
        out.title = intField(*type, "old_price") > 0
                        ? "Gift price changed"
                        : "Gift listed for sale";
        out.comment =
            "Price: " + formatTon(intField(*type, "price"));
    } else if (kind == "tonWalletTransactionTypeTelegramGiftDelisting") {
        setNftAnnotation(out, *type);
        setSignedAmount(out, intField(*type, "amount"));
        out.title = "Gift removed from sale";
    } else if (kind ==
               "tonWalletTransactionTypeTelegramGiftOfferCreation") {
        setNftAnnotation(out, *type);
        // amount is the total placed in escrow (outgoing).
        out.incoming = false;
        out.amountNano = magnitude(intField(*type, "amount"));
        out.title = "Gift offer created";
        out.comment =
            "Offer price: " + formatTon(intField(*type, "price"));
        if (out.address.empty())
            out.address = strField(*type, "counterparty_address");
    } else if (kind ==
               "tonWalletTransactionTypeTelegramGiftOfferAcceptance") {
        setNftAnnotation(out, *type);
        // No net amount field: price is shown, the service fee is
        // named in the comment rather than inventing a net figure.
        out.incoming = !boolField(*type, "is_buyer");
        out.amountNano = magnitude(intField(*type, "price"));
        out.title = out.incoming ? "Gift sold (offer accepted)"
                                 : "Gift bought (offer accepted)";
        const int64_t fee = intField(*type, "service_fee_amount");
        if (fee != 0)
            out.comment = "Service fee: " + formatTon(magnitude(fee));
        if (out.address.empty())
            out.address = strField(*type, "counterparty_address");
    } else if (kind ==
                   "tonWalletTransactionTypeTelegramGiftOfferCancellation" ||
               kind ==
                   "tonWalletTransactionTypeTelegramGiftOfferDecline" ||
               kind ==
                   "tonWalletTransactionTypeTelegramGiftOfferExpiration") {
        setNftAnnotation(out, *type);
        // refund_amount is returned to the buyer.
        out.incoming = true;
        out.amountNano = magnitude(intField(*type, "refund_amount"));
        if (kind ==
            "tonWalletTransactionTypeTelegramGiftOfferCancellation") {
            out.title = "Gift offer canceled";
            const int64_t fine = intField(*type, "fine_amount");
            if (fine > 0)
                out.comment = "Fine: " + formatTon(fine);
        } else if (kind ==
                   "tonWalletTransactionTypeTelegramGiftOfferDecline") {
            out.title = "Gift offer declined";
        } else {
            out.title = "Gift offer expired";
        }
        if (out.address.empty())
            out.address = strField(*type, "counterparty_address");
    } else if (kind == "tonWalletTransactionTypeKeyChange") {
        out.title = "Wallet key changed";
    } else {
        // Unknown/future type: honest generic row, raw type kept as
        // the trace. A generic signed `amount`, when present, is
        // still mapped so the row is not silently zeroed.
        out.title = "Unknown transaction";
        out.comment = kind.empty()
                          ? "Unrecognized transaction type"
                          : "Unrecognized transaction type: " + kind;
        if (type->find("amount"))
            setSignedAmount(out, intField(*type, "amount"));
        if (type->find("nft")) setNftAnnotation(out, *type);
    }
    return true;
}

bool parseTonWalletTransactions(const Json &frame,
                                WalletHistoryPage &out) {
    out = WalletHistoryPage{};
    if (frame.tdType() != "tonWalletTransactions") return false;
    const Json *txs = frame.find("transactions");
    if (!txs || !txs->isArray()) return false;
    if (frame.find("gram_amount")) {
        out.gramAmountNano = intField(frame, "gram_amount");
        out.hasGramAmount = true;
    }
    out.nextOffset = strField(frame, "next_offset");
    out.items.reserve(txs->arr.size());
    for (const Json &tx : txs->arr) {
        TxItem row;
        // Malformed entries become generic rows (see header): the
        // page keeps its length, nothing is dropped silently.
        (void)parseTonWalletTransaction(tx, row);
        out.items.push_back(std::move(row));
    }
    return true;
}

Collectible parseTonNft(const Json &nft) {
    Collectible out;
    out.kind = "NFT";
    out.name = "Unnamed NFT";
    if (!nft.isObject()) return out;
    out.collectionAddress = strField(nft, "collection_address");
    out.address = strField(nft, "address");
    out.ownerAddress = strField(nft, "owner_address");
    out.index = strField(nft, "index");
    out.description = strField(nft, "description");
    const std::string name = strField(nft, "name");
    if (!name.empty()) out.name = name;

    setPhotoSize(objField(nft, "image"), out.imageFileId,
                 out.imageLocalPath, &out.imageWidth, &out.imageHeight);
    setPhotoSize(objField(nft, "thumbnail"), out.thumbnailFileId,
                 out.thumbnailLocalPath, nullptr, nullptr);
    // Media fallbacks when there is no image: sticker{sticker:file}
    // then content document{document:file} (td_api.tl:636/618). The
    // file id lands in imageFileId so the preview can name it; the
    // download itself is not wired in the wallet UI yet.
    if (out.imageFileId == 0) {
        if (const Json *sticker = objField(nft, "sticker")) {
            if (const Json *file = objField(*sticker, "sticker")) {
                out.imageFileId =
                    static_cast<int32_t>(intField(*file, "id"));
                if (const Json *local = objField(*file, "local"))
                    out.imageLocalPath = strField(*local, "path");
            }
        }
    }
    if (out.imageFileId == 0) {
        if (const Json *content = objField(nft, "content")) {
            if (const Json *file = objField(*content, "document")) {
                out.imageFileId =
                    static_cast<int32_t>(intField(*file, "id"));
                if (const Json *local = objField(*file, "local"))
                    out.imageLocalPath = strField(*local, "path");
            }
        }
    }

    if (const Json *attrs = nft.find("attributes");
        attrs && attrs->isArray()) {
        for (const Json &attr : attrs->arr) {
            if (!attr.isObject()) continue;
            const std::string trait = strField(attr, "trait_type");
            const std::string value = strField(attr, "value");
            if (trait.empty() && value.empty()) continue;
            if (!out.attributes.empty()) out.attributes += "; ";
            out.attributes += trait.empty() ? value : trait + ": " + value;
        }
    }

    // Upgraded gift (td_api.tl:1814): kind, fallback name, and the
    // resale state. onSale when resale_parameters carries a price.
    if (const Json *gift = objField(nft, "gift")) {
        out.kind = "TelegramGift";
        if (name.empty()) {
            const std::string giftName = strField(*gift, "name");
            const std::string giftTitle = strField(*gift, "title");
            if (!giftName.empty())
                out.name = giftName;
            else if (!giftTitle.empty())
                out.name = giftTitle;
        }
        if (const Json *resale = objField(*gift, "resale_parameters")) {
            out.salePriceNano = intField(*resale, "gram_amount");
            out.onSale = out.salePriceNano > 0 ||
                         intField(*resale, "star_count") > 0;
        }
    }
    return out;
}

bool parseTonNfts(const Json &frame, WalletNftsPage &out) {
    out = WalletNftsPage{};
    if (frame.tdType() != "tonNfts") return false;
    const Json *nfts = frame.find("nfts");
    if (!nfts || !nfts->isArray()) return false;
    out.nextOffset = strField(frame, "next_offset");
    out.items.reserve(nfts->arr.size());
    for (const Json &nft : nfts->arr)
        out.items.push_back(parseTonNft(nft));
    return true;
}

}  // namespace telim::wallet
