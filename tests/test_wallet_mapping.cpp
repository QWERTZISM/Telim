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
#include <utility>
#include <cstdio>
#include <string>
#include <vector>

#include "json.h"
#include "ui/wallet.h"
#include "wallet/journal.h"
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


// Wallet tail worker C: NFT image download/render state machine.
// Fake download hook only — no network, no real file is fetched.
void testNftImageDownload() {
    beginSection("nft image: download / updateFile / retry bound");
    walletui::WalletUiState state;
    std::vector<std::pair<int32_t, int32_t>> downloads;
    int64_t nextExtra = 500;
    state.downloadWalletFile = [&](int32_t fileId, int32_t priority) {
        downloads.emplace_back(fileId, priority);
        return nextExtra++;
    };
    Collectible gift =
        telim::wallet::parseTonNft(parse(kNftGift));
    state.data.collectibles = {gift};
    const Collectible &c = state.data.collectibles[0];

    // Row thumbnail already downloaded in the fixture: Ready, and
    // no downloadFile is issued for it.
    CHECK(walletui::ensureCollectibleImage(state, c, false, false) ==
          walletui::NftImagePhase::Ready);
    CHECK(downloads.empty());
    CHECK(walletui::collectibleImagePath(state, c, false) ==
          "/tmp/thumb.jpg");

    // Detail image (file 101, not downloaded): one download at
    // detail priority; re-ensuring every frame does not re-issue.
    CHECK(walletui::ensureCollectibleImage(state, c, true, false) ==
          walletui::NftImagePhase::Downloading);
    CHECK(downloads.size() == 1 && downloads[0].first == 101 &&
          downloads[0].second == 16);
    CHECK(walletui::ensureCollectibleImage(state, c, true, false) ==
          walletui::NftImagePhase::Downloading);
    CHECK(downloads.size() == 1);
    CHECK(walletui::collectibleImagePath(state, c, true).empty());

    // updateFile progress (td_api.tl:12078/325): observed, NOT
    // consumed (Session mirror still needs it); the partial path is
    // never exposed as renderable.
    const char *progress =
        R"({"@type":"updateFile","file":{"@type":"file","id":101,)"
        R"("size":5000,"expected_size":5000,"local":{"@type":"localFile",)"
        R"("path":"/tmp/partial.jpg","can_be_downloaded":true,)"
        R"("can_be_deleted":false,"is_downloading_active":true,)"
        R"("is_downloading_completed":false,"download_offset":0,)"
        R"("downloaded_prefix_size":2500,"downloaded_size":2500},)"
        R"("remote":{"@type":"remoteFile","id":"r1","unique_id":"u1",)"
        R"("is_uploading_active":false,"is_uploading_completed":true,)"
        R"("uploaded_size":5000}}})";
    CHECK(!walletui::applyTonWalletUpdate(state, parse(progress)));
    const walletui::NftImageDownload *dl =
        walletui::nftImageDownload(state, 101);
    CHECK(dl && dl->phase == walletui::NftImagePhase::Downloading);
    CHECK(dl && dl->downloadedSize == 2500 && dl->totalSize == 5000);
    CHECK(walletui::collectibleImagePath(state, c, true).empty());
    CHECK(c.imageLocalPath.empty());

    // Completion lands the path in state + collectible.
    std::string done = progress;
    done.replace(done.find("/tmp/partial.jpg"), 16, "/tmp/nft101.jpg");
    done.replace(done.find("\"is_downloading_active\":true"), 28,
                 "\"is_downloading_active\":false");
    done.replace(done.find("\"is_downloading_completed\":false"), 32,
                 "\"is_downloading_completed\":true");
    CHECK(!walletui::applyTonWalletUpdate(state, parse(done.c_str())));
    dl = walletui::nftImageDownload(state, 101);
    CHECK(dl && dl->phase == walletui::NftImagePhase::Ready);
    CHECK(walletui::collectibleImagePath(state, c, true) ==
          "/tmp/nft101.jpg");
    CHECK(c.imageLocalPath == "/tmp/nft101.jpg");

    // An untracked file is not ours.
    CHECK(!walletui::applyWalletFileUpdate(
        state, parse(R"({"@type":"updateFile","file":{"@type":"file",)"
                     R"("id":999,"size":1,"expected_size":1,"local":)"
                     R"({"@type":"localFile","path":"/tmp/x.jpg",)"
                     R"("can_be_downloaded":true,"can_be_deleted":true,)"
                     R"("is_downloading_active":false,)"
                     R"("is_downloading_completed":true,)"
                     R"("download_offset":0,"downloaded_prefix_size":1,)"
                     R"("downloaded_size":1},"remote":null}})")));

    // Failure + bounded manual retry (ensure never loops on failure).
    Collectible failing;
    failing.name = "Failing NFT";
    failing.imageFileId = 201;
    state.data.collectibles.push_back(failing);
    const Collectible &f = state.data.collectibles.back();
    CHECK(walletui::ensureCollectibleImage(state, f, true, false) ==
          walletui::NftImagePhase::Downloading);
    for (int attempt = 1; attempt <= walletui::kNftImageMaxAttempts;
         attempt++) {
        const walletui::NftImageDownload *cur =
            walletui::nftImageDownload(state, 201);
        CHECK(cur && cur->attempts == attempt);
        std::string err =
            std::string(R"({"@type":"error","@extra":)") +
            std::to_string(cur->extra) +
            R"(,"code":400,"message":"FILE_DOWNLOAD_FAILED"})";
        CHECK(walletui::applyTonWalletResponse(state,
                                               parse(err.c_str())));
        cur = walletui::nftImageDownload(state, 201);
        CHECK(cur && cur->phase == walletui::NftImagePhase::Failed);
        CHECK(cur && cur->error == "FILE_DOWNLOAD_FAILED");
        size_t issued = downloads.size();
        CHECK(walletui::ensureCollectibleImage(state, f, true,
                                               false) ==
              walletui::NftImagePhase::Failed);
        CHECK(downloads.size() == issued);  // no frame-loop retry
        if (attempt < walletui::kNftImageMaxAttempts)
            CHECK(walletui::retryCollectibleImage(state, f, true));
    }
    CHECK(!walletui::retryCollectibleImage(state, f, true));

    // downloadFile `file` response also completes a download.
    Collectible direct;
    direct.name = "Direct NFT";
    direct.thumbnailFileId = 301;
    state.data.collectibles.push_back(direct);
    const Collectible &d = state.data.collectibles.back();
    CHECK(walletui::ensureCollectibleImage(state, d, false, false) ==
          walletui::NftImagePhase::Downloading);
    CHECK(downloads.back().first == 301 &&
          downloads.back().second == 8);  // row priority
    const walletui::NftImageDownload *directDl =
        walletui::nftImageDownload(state, 301);
    std::string fileFrame =
        std::string(R"({"@type":"file","@extra":)") +
        std::to_string(directDl->extra) +
        R"(,"id":301,"size":10,"expected_size":10,"local":)"
        R"({"@type":"localFile","path":"/tmp/nft301.jpg",)"
        R"("can_be_downloaded":true,"can_be_deleted":true,)"
        R"("is_downloading_active":false,)"
        R"("is_downloading_completed":true,"download_offset":0,)"
        R"("downloaded_prefix_size":10,"downloaded_size":10},)"
        R"("remote":null})";
    CHECK(walletui::applyTonWalletResponse(state,
                                           parse(fileFrame.c_str())));
    CHECK(walletui::collectibleImagePath(state, d, false) ==
          "/tmp/nft301.jpg");

    // No image at all / mock / no live transport: honest phases,
    // nothing issued.
    Collectible plain = telim::wallet::parseTonNft(parse(kNftPlain));
    size_t issued = downloads.size();
    CHECK(walletui::ensureCollectibleImage(state, plain, true,
                                           false) ==
          walletui::NftImagePhase::NoImage);
    Collectible mockItem;
    mockItem.imageFileId = 9001;
    CHECK(walletui::ensureCollectibleImage(state, mockItem, true,
                                           true) ==
          walletui::NftImagePhase::NotRequested);
    CHECK(downloads.size() == issued);
    walletui::WalletUiState bare;
    CHECK(walletui::ensureCollectibleImage(bare, mockItem, true,
                                           false) ==
          walletui::NftImagePhase::NotRequested);
    const walletui::NftImageDownload *bareDl =
        walletui::nftImageDownload(bare, 9001);
    CHECK(bareDl && !bareDl->error.empty());

    // Mapping: a local path without is_downloading_completed is a
    // partial file and must not be exposed (td_api.tl:325).
    std::string partial = kNftGift;
    partial.replace(partial.find("\"path\": \"\""), 10,
                    "\"path\": \"/tmp/partial.jpg\"");
    Collectible partialNft =
        telim::wallet::parseTonNft(parse(partial.c_str()));
    CHECK(partialNft.imageFileId == 101);
    CHECK(partialNft.imageLocalPath.empty());
    endSection("nft image: download / updateFile / retry bound");
}

// Wallet tail worker C: getTonWalletTransactionByMsgHash polling.
// Fake poll hook + injected clock; schema fixtures only, no network.
std::string pollErrorFrame(int64_t extra, const char *message) {
    return std::string(R"({"@type":"error","@extra":)") +
           std::to_string(extra) + R"(,"code":400,"message":")" +
           message + "\"}";
}

void testTxPolling() {
    beginSection("tx polling: backoff / reconcile / bound");
    CHECK(walletui::txPollDelayMs(1) == 5000);
    CHECK(walletui::txPollDelayMs(2) == 10000);
    CHECK(walletui::txPollDelayMs(3) == 20000);
    CHECK(walletui::txPollDelayMs(4) == 40000);
    CHECK(walletui::txPollDelayMs(5) == 60000);
    CHECK(walletui::txPollDelayMs(9) == 60000);

    const std::string journalPath = "/tmp/telim-tailc-journal.json";
    std::remove(journalPath.c_str());
    walletui::WalletUiState state;
    state.panelOpen = true;
    state.journalPath = journalPath;
    state.journalLoaded = true;  // do not read a stale file
    std::vector<std::string> polled;
    int64_t nextExtra = 700;
    state.requestTxByMsgHash = [&](const std::string &msgHash) {
        polled.push_back(msgHash);
        return nextExtra++;
    };
    walletui::PendingSend pending;
    pending.operationId = "op-1";
    pending.recipientAddress = "EQPeer111";
    pending.amountNano = 1500000000LL;
    pending.msgHashBase64 = "TU9DS0hBU0g=";
    state.pendingSends.push_back(pending);
    walletui::PendingSend resolved = pending;
    resolved.operationId = "op-2";
    resolved.msgHashBase64 = "UkVTT0xWRUQ=";
    resolved.resolved = true;
    state.pendingSends.push_back(resolved);
    walletui::PendingSend noHash = pending;
    noHash.operationId = "op-3";
    noHash.msgHashBase64.clear();
    state.pendingSends.push_back(noHash);
    TxItem row;
    row.id = "op-1";
    row.status = "Pending";
    row.amountNano = pending.amountNano;
    state.data.history.push_back(row);
    state.sendOutcome = walletui::SendOutcome::Pending;
    state.sendMsgHash = pending.msgHashBase64;

    // Panel-open poll: only the unresolved entry with a msg_hash.
    CHECK(walletui::pollPendingTransactions(state, 1000) == 1);
    CHECK(polled.size() == 1 && polled[0] == "TU9DS0hBU0g=");
    CHECK(walletui::pollPendingTransactions(state, 1000) == 0);

    // Not finalized yet (the scheme's error): stays pending, backs
    // off 5s, and is not re-polled early.
    int64_t extra = walletui::txPollFor(state, "op-1")->extra;
    CHECK(walletui::applyTonWalletResponse(
        state, parse(pollErrorFrame(extra, "NOT_FINALIZED").c_str())));
    CHECK(!state.pendingSends[0].resolved);
    const walletui::TxPoll *poll = walletui::txPollFor(state, "op-1");
    CHECK(poll && poll->attempts == 1 && !poll->exhausted);
    CHECK(poll && poll->lastError == "NOT_FINALIZED");
    CHECK(poll && poll->nextPollMs == 6000);
    CHECK(walletui::pollPendingTransactions(state, 5999) == 0);
    CHECK(walletui::pollPendingTransactions(state, 6000) == 1);

    // Finalized success reconciles: resolved + tx id, history row
    // replaced by the mapped transaction, journal persisted, and
    // polling stops for the entry.
    extra = walletui::txPollFor(state, "op-1")->extra;
    std::string finalTx =
        std::string(R"({"@type":"tonWalletTransaction","@extra":)") +
        std::to_string(extra) +
        R"(,"id":"tx-final","peer_address":"EQPeer111",)"
        R"("peer_user_id":0,"peer_domain":"","date":1765000000,)"
        R"("fee_amount":"12000000","is_suspected_spam":false,)"
        R"("state":{"@type":"tonWalletTransactionStateSucceeded",)"
        R"("tx_hash":"hash-final"},)"
        R"("type":{"@type":"tonWalletTransactionTypeTransfer",)"
        R"("amount":"-1500000000","is_gasless":false,"comment":"",)"
        R"("is_comment_encrypted":false}})";
    CHECK(walletui::applyTonWalletResponse(state,
                                           parse(finalTx.c_str())));
    CHECK(state.pendingSends[0].resolved);
    CHECK(state.pendingSends[0].txId == "tx-final");
    CHECK(state.data.history.size() == 1);
    CHECK(state.data.history[0].id == "tx-final");
    CHECK(state.data.history[0].status == "Success");
    CHECK(state.data.history[0].txHash == "hash-final");
    CHECK(state.sendOutcome == walletui::SendOutcome::Submitted);
    CHECK(walletui::txPollFor(state, "op-1") == nullptr);
    CHECK(walletui::pollPendingTransactions(state, 999999) == 0);
    std::vector<telim::wallet::JournalEntry> saved;
    CHECK(telim::wallet::loadJournalFile(journalPath, saved) ==
          telim::wallet::JournalLoadStatus::Loaded);
    CHECK(saved.size() == 3 && saved[0].resolved &&
          saved[0].txId == "tx-final");
    std::remove(journalPath.c_str());

    // On-chain failure finalizes as Failed, never as sent.
    walletui::WalletUiState failedState;
    failedState.panelOpen = true;
    failedState.requestTxByMsgHash =
        [](const std::string &) { return int64_t{800}; };
    walletui::PendingSend failedSend = pending;
    failedSend.operationId = "op-9";
    failedState.pendingSends.push_back(failedSend);
    TxItem failedRow;
    failedRow.id = "op-9";
    failedRow.status = "Pending";
    failedState.data.history.push_back(failedRow);
    CHECK(walletui::pollPendingTransactions(failedState, 0) == 1);
    std::string failedTx =
        R"({"@type":"tonWalletTransaction","@extra":800,"id":"tx-f",)"
        R"("peer_address":"EQPeer111","peer_user_id":0,"peer_domain":"",)"
        R"("date":1765000000,"fee_amount":"0","is_suspected_spam":false,)"
        R"("state":{"@type":"tonWalletTransactionStateFailed"},)"
        R"("type":{"@type":"tonWalletTransactionTypeTransfer",)"
        R"("amount":"-1500000000","is_gasless":false,"comment":"",)"
        R"("is_comment_encrypted":false}})";
    CHECK(walletui::applyTonWalletResponse(failedState,
                                           parse(failedTx.c_str())));
    CHECK(failedState.pendingSends[0].resolved);
    CHECK(failedState.data.history[0].status == "Failed");
    CHECK(failedState.sendOutcome != walletui::SendOutcome::Submitted);

    // Unknown state: never guessed — stays pending on the backoff.
    walletui::WalletUiState unknownState;
    unknownState.panelOpen = true;
    unknownState.requestTxByMsgHash =
        [](const std::string &) { return int64_t{810}; };
    unknownState.pendingSends.push_back(pending);
    CHECK(walletui::pollPendingTransactions(unknownState, 0) == 1);
    std::string unknownTx = failedTx;
    unknownTx.replace(unknownTx.find("@extra\":800"), 11,
                      "@extra\":810");
    unknownTx.replace(
        unknownTx.find("tonWalletTransactionStateFailed"), 31,
        "tonWalletTransactionStatePending");
    CHECK(walletui::applyTonWalletResponse(unknownState,
                                           parse(unknownTx.c_str())));
    CHECK(!unknownState.pendingSends[0].resolved);
    CHECK(walletui::txPollFor(unknownState, "op-1")->attempts == 1);

    // Bound: kTxPollMaxAttempts unfinalized polls exhaust automatic
    // polling; manual retry re-arms it. A closed panel polls nothing.
    walletui::WalletUiState boundState;
    boundState.panelOpen = true;
    int64_t boundExtra = 900;
    boundState.requestTxByMsgHash =
        [&](const std::string &) { return boundExtra++; };
    boundState.pendingSends.push_back(pending);
    int64_t now = 0;
    for (int i = 0; i < walletui::kTxPollMaxAttempts; i++) {
        CHECK(walletui::pollPendingTransactions(boundState, now) == 1);
        int64_t e = walletui::txPollFor(boundState, "op-1")->extra;
        CHECK(walletui::applyTonWalletResponse(
            boundState,
            parse(pollErrorFrame(e, "NOT_FINALIZED").c_str())));
        const walletui::TxPoll *p =
            walletui::txPollFor(boundState, "op-1");
        now = p->nextPollMs;
    }
    const walletui::TxPoll *exhausted =
        walletui::txPollFor(boundState, "op-1");
    CHECK(exhausted && exhausted->exhausted);
    CHECK(exhausted &&
          exhausted->attempts == walletui::kTxPollMaxAttempts);
    CHECK(walletui::pollPendingTransactions(boundState, now + 3600000) ==
          0);
    CHECK(!boundState.pendingSends[0].resolved);
    CHECK(walletui::retryTxPoll(boundState, "op-1"));
    CHECK(walletui::pollPendingTransactions(boundState, now) == 1);
    boundState.panelOpen = false;
    // In-flight answer may still land, but no new poll is issued.
    int64_t e = walletui::txPollFor(boundState, "op-1")->extra;
    CHECK(walletui::applyTonWalletResponse(
        boundState, parse(pollErrorFrame(e, "NOT_FINALIZED").c_str())));
    CHECK(walletui::pollPendingTransactions(boundState, now + 3600000) ==
          0);
    endSection("tx polling: backoff / reconcile / bound");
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
    testNftImageDownload();
    testTxPolling();
    std::printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
