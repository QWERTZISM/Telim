// Telim wallet tail A tests: tonWalletTransactions / tonNfts
// response mapping (src/wallet/wallet_mapping.cpp) + panel-open
// request / @extra response wiring (src/ui/wallet.cpp).
//
// Fixture JSON is built strictly from td_api.tl shapes:
// tonWalletTransaction:2718, TonWalletTransactionType:2610-2705,
// TonWalletTransactionState:2600-2605, tonWalletTransactions:2724,
// tonNft:2572, tonNfts:2577, photoSize:376, file:346,
// localFile:325, upgradedGift:1814 (subset fields the mapper reads,
// plus nulls for the nullable ones). TDLib JSON: int64 as strings,
// int32/int53 as numbers. Offline only — fake hooks, no network,
// no real TON.

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "json.h"
#include "ui/wallet.h"
#include "wallet/wallet_mapping.h"

static int failures = 0;
static int checks = 0;
static int sectionStartFailures = 0;
#define CHECK(cond)                                                    \
    do {                                                               \
        checks++;                                                      \
        if (!(cond)) {                                                 \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                \
        }                                                              \
    } while (0)

static void beginSection(const char *name) {
    sectionStartFailures = failures;
    std::printf("--- %s\n", name);
}
static void endSection(const char *name) {
    std::printf("%s %s\n",
                failures == sectionStartFailures ? "PASS" : "FAIL", name);
}

namespace {

using telim::Json;
using telim::jsonParse;
using telim::wallet::Collectible;
using telim::wallet::TxItem;
using telim::wallet::WalletHistoryPage;
using telim::wallet::WalletNftsPage;
using telim::wallet::parseTonNfts;
using telim::wallet::parseTonWalletTransaction;
using telim::wallet::parseTonWalletTransactions;
namespace walletui = telim::walletui;

Json parse(const char *text) {
    Json out;
    if (!jsonParse(text, out)) {
        std::printf("FAIL fixture JSON did not parse: %s\n", text);
        failures++;
    }
    return out;
}

// A tonNft with image+thumbnail+gift (nullable fields present).
const char *kNftGift = R"({
  "@type": "tonNft",
  "collection_address": "EQCollection111",
  "address": "EQNftItem111",
  "owner_address": "EQOwner111",
  "index": "42",
  "name": "Plush Pepe #42",
  "description": "A plush gift",
  "image": {"@type": "photoSize", "type": "x",
            "photo": {"@type": "file", "id": 101, "size": 5000,
                      "expected_size": 5000,
                      "local": {"@type": "localFile", "path": "",
                                "can_be_downloaded": true,
                                "can_be_deleted": false,
                                "is_downloading_active": false,
                                "is_downloading_completed": false,
                                "download_offset": 0,
                                "downloaded_prefix_size": 0,
                                "downloaded_size": 0},
                      "remote": {"@type": "remoteFile", "id": "r1",
                                 "unique_id": "u1",
                                 "is_uploading_active": false,
                                 "is_uploading_completed": true,
                                 "uploaded_size": 5000}},
            "width": 512, "height": 512, "progressive_sizes": [1000]},
  "thumbnail": {"@type": "photoSize", "type": "s",
                "photo": {"@type": "file", "id": 102, "size": 500,
                          "expected_size": 500,
                          "local": {"@type": "localFile",
                                    "path": "/tmp/thumb.jpg",
                                    "can_be_downloaded": true,
                                    "can_be_deleted": true,
                                    "is_downloading_active": false,
                                    "is_downloading_completed": true,
                                    "download_offset": 0,
                                    "downloaded_prefix_size": 500,
                                    "downloaded_size": 500},
                          "remote": {"@type": "remoteFile", "id": "r2",
                                     "unique_id": "u2",
                                     "is_uploading_active": false,
                                     "is_uploading_completed": true,
                                     "uploaded_size": 500}},
                "width": 100, "height": 100, "progressive_sizes": []},
  "content": null,
  "sticker": null,
  "attributes": [{"@type": "tonNftAttribute", "trait_type": "Model",
                  "value": "Plush"},
                 {"@type": "tonNftAttribute", "trait_type": "Backdrop",
                  "value": "Blue"}],
  "extra": null,
  "gift": {"@type": "upgradedGift", "id": "777", "name": "PlushPepe-42",
           "title": "Plush Pepe", "number": 42,
           "resale_parameters": {"@type": "giftResaleParameters",
                                 "star_count": 0, "gram_cent_count": 0,
                                 "gram_amount": "2500000000",
                                 "gram_only": true,
                                 "is_fixed_on_chain": true,
                                 "can_be_managed": true}}
})";

// A plain tonNft: no image/thumbnail/content/sticker/gift.
const char *kNftPlain = R"({
  "@type": "tonNft", "collection_address": "", "address": "EQNftItem222",
  "owner_address": "EQOwner111", "index": "7", "name": "Plain NFT",
  "description": "", "image": null, "thumbnail": null, "content": null,
  "sticker": null, "attributes": [], "extra": null, "gift": null
})";

// Wraps one transaction type object into a tonWalletTransaction.
std::string txJson(const std::string &type, const std::string &state,
                   const std::string &id = "tx1") {
    return std::string(R"({"@type":"tonWalletTransaction","id":")") + id +
           R"(","peer_address":"EQPeer111","peer_user_id":12345,)"
           R"("peer_domain":"alice.ton","date":1765000000,)"
           R"("fee_amount":"12000000","is_suspected_spam":false,)"
           R"("state":)" +
           state + R"(,"type":)" + type + "}";
}

const char *kSucceeded =
    R"({"@type":"tonWalletTransactionStateSucceeded","tx_hash":"abc123"})";
const char *kFailed = R"({"@type":"tonWalletTransactionStateFailed"})";

TxItem mapOne(const std::string &type,
              const std::string &state = kSucceeded) {
    TxItem row;
    CHECK(parseTonWalletTransaction(parse(txJson(type, state).c_str()),
                                    row));
    return row;
}

void testTransferInOut() {
    beginSection("mapping: transfer in/out");
    TxItem in = mapOne(
        R"({"@type":"tonWalletTransactionTypeTransfer",)"
        R"("amount":"5000000000","is_gasless":false,)"
        R"("comment":"thanks","is_comment_encrypted":false})");
    CHECK(in.incoming);
    CHECK(in.amountNano == 5000000000LL);
    CHECK(in.feeNano == 12000000LL);
    CHECK(in.title == "Received");
    CHECK(in.kind == "tonWalletTransactionTypeTransfer");
    CHECK(in.comment == "thanks");
    CHECK(!in.commentEncrypted);
    CHECK(!in.isGasless);
    CHECK(in.status == "Success");
    CHECK(in.txHash == "abc123");
    CHECK(in.address == "EQPeer111");
    CHECK(in.peerUserId == 12345);
    CHECK(in.peerDomain == "alice.ton");
    CHECK(in.dateUnix == 1765000000LL);
    CHECK(!in.date.empty());
    CHECK(!in.isSuspectedSpam);
    CHECK(!in.isCollectible);

    TxItem out = mapOne(
        R"({"@type":"tonWalletTransactionTypeTransfer",)"
        R"("amount":"-1500000000","is_gasless":true,"comment":"",)"
        R"("is_comment_encrypted":true})");
    CHECK(!out.incoming);
    CHECK(out.amountNano == 1500000000LL);  // magnitude
    CHECK(out.title == "Sent");
    CHECK(out.isGasless);
    CHECK(out.commentEncrypted);
    endSection("mapping: transfer in/out");
}

void testFailedAndSpam() {
    beginSection("mapping: failed + spam + unknown state");
    TxItem failed = mapOne(
        R"({"@type":"tonWalletTransactionTypeTransfer",)"
        R"("amount":"-100000000","is_gasless":false,"comment":"",)"
        R"("is_comment_encrypted":false})",
        kFailed);
    CHECK(failed.status == "Failed");
    CHECK(failed.txHash.empty());
    CHECK(!failed.incoming);

    std::string spam = txJson(
        R"({"@type":"tonWalletTransactionTypeTransfer",)"
        R"("amount":"1000","is_gasless":false,"comment":"win!",)"
        R"("is_comment_encrypted":false})",
        kSucceeded);
    // Flip the spam flag in the fixture text.
    size_t pos = spam.find("\"is_suspected_spam\":false");
    CHECK(pos != std::string::npos);
    spam.replace(pos, 25, "\"is_suspected_spam\":true");
    TxItem row;
    CHECK(parseTonWalletTransaction(parse(spam.c_str()), row));
    CHECK(row.isSuspectedSpam);

    TxItem unknownState = mapOne(
        R"({"@type":"tonWalletTransactionTypeKeyChange"})",
        R"({"@type":"tonWalletTransactionStatePending"})");
    CHECK(unknownState.status == "Unknown");
    endSection("mapping: failed + spam + unknown state");
}

void testCollectibleTypes() {
    beginSection("mapping: NFT/gift transfer, purchase, sale");
    std::string nft = kNftGift;
    TxItem nftIn = mapOne(
        R"({"@type":"tonWalletTransactionTypeNftTransfer","nft":)" + nft +
        R"(,"is_outgoing":false,"comment":"for you",)"
        R"("is_comment_encrypted":false})");
    CHECK(nftIn.incoming);
    CHECK(nftIn.amountNano == 0);
    CHECK(nftIn.isCollectible);
    CHECK(nftIn.giftName == "Plush Pepe #42");
    CHECK(nftIn.nftAddress == "EQNftItem111");
    CHECK(nftIn.title == "NFT received");
    CHECK(nftIn.comment == "for you");

    TxItem giftOut = mapOne(
        R"({"@type":"tonWalletTransactionTypeTelegramGiftTransfer",)"
        R"("nft":)" +
        nft + R"(,"is_outgoing":true,"is_saved":true})");
    CHECK(!giftOut.incoming);
    CHECK(giftOut.title == "Gift sent");
    CHECK(giftOut.comment == "Shown on profile");

    TxItem purchase = mapOne(
        R"({"@type":"tonWalletTransactionTypeTelegramGiftPurchase",)"
        R"("nft":)" +
        nft + R"(,"amount":"-2500000000"})");
    CHECK(!purchase.incoming);
    CHECK(purchase.amountNano == 2500000000LL);
    CHECK(purchase.title == "Gift purchased");
    CHECK(purchase.isCollectible);
    CHECK(purchase.giftName == "Plush Pepe #42");

    // nft may be null if unknown (scheme) — row still maps.
    TxItem sale = mapOne(
        R"({"@type":"tonWalletTransactionTypeTelegramGiftSale",)"
        R"("nft":null,"amount":"3000000000"})");
    CHECK(sale.incoming);
    CHECK(sale.amountNano == 3000000000LL);
    CHECK(sale.title == "Gift sold");
    CHECK(sale.giftName.empty());
    endSection("mapping: NFT/gift transfer, purchase, sale");
}

void testMarketAndOtherTypes() {
    beginSection("mapping: listing/delisting/offers/onramp/keychange");
    TxItem listing = mapOne(
        R"({"@type":"tonWalletTransactionTypeTelegramGiftListing",)"
        R"("nft":null,"old_price":"0","price":"4000000000",)"
        R"("amount":"-5000000"})");
    CHECK(listing.title == "Gift listed for sale");
    CHECK(!listing.incoming);
    CHECK(listing.amountNano == 5000000LL);
    CHECK(listing.comment == "Price: 4 TON");

    TxItem reprice = mapOne(
        R"({"@type":"tonWalletTransactionTypeTelegramGiftListing",)"
        R"("nft":null,"old_price":"4000000000","price":"3500000000",)"
        R"("amount":"1000000"})");
    CHECK(reprice.title == "Gift price changed");
    CHECK(reprice.incoming);  // refund exceeds cost

    TxItem delist = mapOne(
        R"({"@type":"tonWalletTransactionTypeTelegramGiftDelisting",)"
        R"("nft":null,"amount":"-2000000"})");
    CHECK(delist.title == "Gift removed from sale");
    CHECK(delist.amountNano == 2000000LL);

    TxItem offer = mapOne(
        R"({"@type":"tonWalletTransactionTypeTelegramGiftOfferCreation",)"
        R"("nft":null,"offer_address":"EQOffer","counterparty_address":)"
        R"("EQCounterparty","price":"2000000000",)"
        R"("amount":"2100000000","service_fee_amount":"50000000",)"
        R"("expiration_date":1766000000})");
    CHECK(offer.title == "Gift offer created");
    CHECK(!offer.incoming);
    CHECK(offer.amountNano == 2100000000LL);  // escrow total

    TxItem acceptedBuyer = mapOne(
        R"({"@type":"tonWalletTransactionTypeTelegramGiftOfferAcceptance",)"
        R"("nft":null,"is_buyer":true,"offer_address":"EQOffer",)"
        R"("counterparty_address":"EQCounterparty",)"
        R"("price":"2000000000","service_fee_amount":"50000000"})");
    CHECK(!acceptedBuyer.incoming);
    CHECK(acceptedBuyer.amountNano == 2000000000LL);
    CHECK(acceptedBuyer.comment == "Service fee: 0.05 TON");

    TxItem acceptedSeller = mapOne(
        R"({"@type":"tonWalletTransactionTypeTelegramGiftOfferAcceptance",)"
        R"("nft":null,"is_buyer":false,"offer_address":"EQOffer",)"
        R"("counterparty_address":"EQCounterparty",)"
        R"("price":"2000000000","service_fee_amount":"0"})");
    CHECK(acceptedSeller.incoming);

    TxItem canceled = mapOne(
        R"({"@type":"tonWalletTransactionTypeTelegramGiftOfferCancellation",)"
        R"("nft":null,"offer_address":"EQOffer",)"
        R"("counterparty_address":"","price":"2000000000",)"
        R"("refund_amount":"2050000000","fine_amount":"10000000"})");
    CHECK(canceled.title == "Gift offer canceled");
    CHECK(canceled.incoming);
    CHECK(canceled.amountNano == 2050000000LL);
    CHECK(canceled.comment == "Fine: 0.01 TON");

    TxItem declined = mapOne(
        R"({"@type":"tonWalletTransactionTypeTelegramGiftOfferDecline",)"
        R"("nft":null,"offer_address":"EQOffer",)"
        R"("counterparty_address":"EQCounterparty",)"
        R"("price":"0","refund_amount":"2100000000"})");
    CHECK(declined.title == "Gift offer declined");
    CHECK(declined.incoming);

    TxItem expired = mapOne(
        R"({"@type":"tonWalletTransactionTypeTelegramGiftOfferExpiration",)"
        R"("nft":null,"offer_address":"EQOffer",)"
        R"("counterparty_address":"","price":"0",)"
        R"("refund_amount":"2100000000"})");
    CHECK(expired.title == "Gift offer expired");
    CHECK(expired.incoming);

    TxItem onramp = mapOne(
        R"({"@type":"tonWalletTransactionTypeOnRampDeposit",)"
        R"("amount":"10000000000","provider_name":"ProviderX"})");
    CHECK(onramp.incoming);
    CHECK(onramp.amountNano == 10000000000LL);
    CHECK(onramp.title == "Deposit via ProviderX");

    TxItem key = mapOne(
        R"({"@type":"tonWalletTransactionTypeKeyChange"})");
    CHECK(key.title == "Wallet key changed");
    CHECK(key.amountNano == 0);
    endSection("mapping: listing/delisting/offers/onramp/keychange");
}

void testUnknownType() {
    beginSection("mapping: unknown type / malformed entry");
    TxItem row = mapOne(
        R"({"@type":"tonWalletTransactionTypeStakingDeposit",)"
        R"("amount":"-700000000"})");
    CHECK(row.title == "Unknown transaction");
    CHECK(row.kind == "tonWalletTransactionTypeStakingDeposit");
    CHECK(row.comment.find("tonWalletTransactionTypeStakingDeposit") !=
          std::string::npos);
    CHECK(!row.incoming);
    CHECK(row.amountNano == 700000000LL);
    CHECK(row.status == "Success");  // state still mapped

    TxItem bare;
    CHECK(!parseTonWalletTransaction(parse("42"), bare));
    CHECK(bare.title == "Unknown transaction");
    CHECK(bare.status == "Unknown");

    TxItem noType;
    CHECK(parseTonWalletTransaction(
        parse(R"({"@type":"tonWalletTransaction","id":"x"})"), noType));
    CHECK(noType.title == "Unknown transaction");
    endSection("mapping: unknown type / malformed entry");
}

void testHistoryPage() {
    beginSection("mapping: tonWalletTransactions page / empty");
    std::string page =
        std::string(
            R"({"@type":"tonWalletTransactions",)"
            R"("gram_amount":"12345000000","transactions":[)") +
        txJson(R"({"@type":"tonWalletTransactionTypeTransfer",)"
               R"("amount":"5000000000","is_gasless":false,)"
               R"("comment":"","is_comment_encrypted":false})",
               kSucceeded, "tx-a") +
        "," +
        txJson(R"({"@type":"tonWalletTransactionTypeKeyChange"})",
               kSucceeded, "tx-b") +
        R"(],"next_offset":"off2"})";
    WalletHistoryPage out;
    CHECK(parseTonWalletTransactions(parse(page.c_str()), out));
    CHECK(out.items.size() == 2);
    CHECK(out.hasGramAmount);
    CHECK(out.gramAmountNano == 12345000000LL);
    CHECK(out.nextOffset == "off2");
    CHECK(out.items[0].id == "tx-a");
    CHECK(out.items[1].title == "Wallet key changed");

    WalletHistoryPage empty;
    CHECK(parseTonWalletTransactions(
        parse(R"({"@type":"tonWalletTransactions","gram_amount":"0",)"
              R"("transactions":[],"next_offset":""})"),
        empty));
    CHECK(empty.items.empty());
    CHECK(empty.nextOffset.empty());
    CHECK(empty.hasGramAmount && empty.gramAmountNano == 0);

    WalletHistoryPage wrong;
    CHECK(!parseTonWalletTransactions(
        parse(R"({"@type":"tonNfts","nfts":[],"next_offset":""})"),
        wrong));
    CHECK(wrong.items.empty());
    endSection("mapping: tonWalletTransactions page / empty");
}

void testNftPage() {
    beginSection("mapping: tonNfts with/without image");
    std::string page = std::string(
                           R"({"@type":"tonNfts","nfts":[)") +
                       kNftGift + "," + kNftPlain +
                       R"(],"next_offset":"nft-off2"})";
    WalletNftsPage out;
    CHECK(parseTonNfts(parse(page.c_str()), out));
    CHECK(out.items.size() == 2);
    CHECK(out.nextOffset == "nft-off2");

    const Collectible &gift = out.items[0];
    CHECK(gift.name == "Plush Pepe #42");
    CHECK(gift.kind == "TelegramGift");
    CHECK(gift.address == "EQNftItem111");
    CHECK(gift.collectionAddress == "EQCollection111");
    CHECK(gift.ownerAddress == "EQOwner111");
    CHECK(gift.index == "42");
    CHECK(gift.description == "A plush gift");
    CHECK(gift.attributes == "Model: Plush; Backdrop: Blue");
    CHECK(gift.imageFileId == 101);
    CHECK(gift.imageWidth == 512 && gift.imageHeight == 512);
    CHECK(gift.imageLocalPath.empty());  // not downloaded yet
    CHECK(gift.thumbnailFileId == 102);
    CHECK(gift.thumbnailLocalPath == "/tmp/thumb.jpg");
    CHECK(gift.onSale);
    CHECK(gift.salePriceNano == 2500000000LL);

    const Collectible &plain = out.items[1];
    CHECK(plain.name == "Plain NFT");
    CHECK(plain.kind == "NFT");
    CHECK(plain.collectionAddress.empty());
    CHECK(plain.imageFileId == 0);
    CHECK(plain.thumbnailFileId == 0);
    CHECK(!plain.onSale);
    CHECK(plain.salePriceNano == 0);

    WalletNftsPage empty;
    CHECK(parseTonNfts(
        parse(R"({"@type":"tonNfts","nfts":[],"next_offset":""})"),
        empty));
    CHECK(empty.items.empty());
    CHECK(empty.nextOffset.empty());
    endSection("mapping: tonNfts with/without image");
}

void testWiring() {
    beginSection("wiring: panel open / responses / load-more / error");
    walletui::WalletUiState state;
    std::vector<std::string> historyOffsets;
    std::vector<std::string> nftOffsets;
    int64_t nextExtra = 100;
    state.requestHistory = [&](const std::string &offset, int32_t limit) {
        CHECK(limit == walletui::kWalletHistoryPageLimit);
        historyOffsets.push_back(offset);
        return nextExtra++;
    };
    state.requestNfts = [&](const std::string &offset, int32_t limit) {
        CHECK(limit == 20);  // td_api.tl:17836 max
        nftOffsets.push_back(offset);
        return nextExtra++;
    };

    // Mock panel open issues nothing and keeps mock rows.
    walletui::openWalletPanel(state, true);
    CHECK(historyOffsets.empty());
    CHECK(nftOffsets.empty());
    CHECK(state.data.history.size() == 3);  // mock rows untouched

    // Live panel open requests both first pages.
    walletui::openWalletPanel(state, false);
    CHECK(historyOffsets.size() == 1 && historyOffsets[0].empty());
    CHECK(nftOffsets.size() == 1 && nftOffsets[0].empty());
    CHECK(state.historyLoading && state.nftsLoading);
    // A second request while in flight is refused.
    CHECK(!walletui::requestWalletHistory(state));
    CHECK(historyOffsets.size() == 1);

    // Unmatched @extra is not consumed.
    std::string stray =
        R"({"@type":"tonWalletTransactions","@extra":999,)"
        R"("gram_amount":"1","transactions":[],"next_offset":""})";
    CHECK(!walletui::applyTonWalletResponse(state, parse(stray.c_str())));
    CHECK(state.historyLoading);

    // History page 1 replaces mock rows, sets balance + next offset.
    std::string page1 =
        std::string(R"({"@type":"tonWalletTransactions","@extra":)") +
        std::to_string(state.historyExtra) +
        R"(,"gram_amount":"9000000000","transactions":[)" +
        txJson(R"({"@type":"tonWalletTransactionTypeTransfer",)"
               R"("amount":"5000000000","is_gasless":false,)"
               R"("comment":"","is_comment_encrypted":false})",
               kSucceeded, "tx-a") +
        R"(],"next_offset":"off2"})";
    CHECK(walletui::applyTonWalletResponse(state, parse(page1.c_str())));
    CHECK(!state.historyLoading);
    CHECK(state.historyLoaded);
    CHECK(state.data.history.size() == 1);
    CHECK(state.data.history[0].id == "tx-a");
    CHECK(state.data.balanceNano == 9000000000LL);
    CHECK(state.historyNextOffset == "off2");

    // Load-more appends with the stored offset, deduped by id.
    CHECK(walletui::requestWalletHistory(state, true));
    CHECK(historyOffsets.back() == "off2");
    std::string page2 =
        std::string(R"({"@type":"tonWalletTransactions","@extra":)") +
        std::to_string(state.historyExtra) +
        R"(,"gram_amount":"9000000000","transactions":[)" +
        txJson(R"({"@type":"tonWalletTransactionTypeTransfer",)"
               R"("amount":"5000000000","is_gasless":false,)"
               R"("comment":"","is_comment_encrypted":false})",
               kSucceeded, "tx-a") +
        "," +
        txJson(R"({"@type":"tonWalletTransactionTypeKeyChange"})",
               kSucceeded, "tx-b") +
        R"(],"next_offset":""})";
    CHECK(walletui::applyTonWalletResponse(state, parse(page2.c_str())));
    CHECK(state.data.history.size() == 2);  // tx-a deduped
    CHECK(state.historyNextOffset.empty());
    CHECK(!walletui::requestWalletHistory(state, true));  // no next page

    // NFT page replaces mock collectibles.
    std::string nftPage =
        std::string(R"({"@type":"tonNfts","@extra":)") +
        std::to_string(state.nftsExtra) + R"(,"nfts":[)" + kNftGift +
        R"(],"next_offset":""})";
    CHECK(walletui::applyTonWalletResponse(state, parse(nftPage.c_str())));
    CHECK(state.nftsLoaded);
    CHECK(state.data.collectibles.size() == 1);
    CHECK(state.data.collectibles[0].name == "Plush Pepe #42");

    // Error frame for a refresh lands in historyError, rows kept.
    CHECK(walletui::requestWalletHistory(state));
    std::string err =
        std::string(R"({"@type":"error","@extra":)") +
        std::to_string(state.historyExtra) +
        R"(,"code":400,"message":"WALLET_NOT_READY"})";
    CHECK(walletui::applyTonWalletResponse(state, parse(err.c_str())));
    CHECK(!state.historyLoading);
    CHECK(state.historyError == "WALLET_NOT_READY");
    CHECK(state.data.history.size() == 2);

    // No live transport: honest error, no crash.
    walletui::WalletUiState bare;
    CHECK(!walletui::requestWalletHistory(bare));
    CHECK(!bare.historyError.empty());
    CHECK(!walletui::requestWalletNfts(bare));
    CHECK(!bare.nftsError.empty());
    endSection("wiring: panel open / responses / load-more / error");
}

}  // namespace

int main() {
    testTransferInOut();
    testFailedAndSpam();
    testCollectibleTypes();
    testMarketAndOtherTypes();
    testUnknownType();
    testHistoryPage();
    testNftPage();
    testWiring();
    std::printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
