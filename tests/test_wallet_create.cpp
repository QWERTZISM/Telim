// Telim wallet tail C tests: passworded mnemonic import, wallet
// creation flow (createUserTonWallet -> getTonWalletSecretPhrase ->
// confirm-words quiz), mock creation, and collectible transfer via
// the TEP-62 NFT builder. Pure logic + fake hooks only — no
// network, no broadcast, no real funds, no live TDLib.
//
// Passworded vector: no published passworded vector exists in the
// review note/fixtures, so the vector below was computed
// independently in Python (hashlib HMAC-SHA512 + PBKDF2-HMAC-SHA512)
// from the documented TON algorithm in src/wallet/mnemonic.h
// (entropy = HMAC-SHA512(key = joined phrase, message = password);
// seed = PBKDF2(entropy, "TON default seed", 100000, 64); password
// marker = PBKDF2(passless entropy, "TON fast seed version", 1)[0]
// == 1; basic seed = PBKDF2(entropy, "TON seed version", 390)[0]
// == 0). The phrase was found by varying the last two words of the
// published ton-crypto vector 0 until all three checks held for the
// test password. It is test data only — never a real seed.

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "json.h"
#include "ui/wallet.h"
#include "wallet/boc.h"
#include "wallet/mnemonic.h"
#include "wallet/mnemonic_wordlist.h"
#include "wallet/secure_bytes.h"
#include "wallet/signer.h"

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
    if (failures == sectionStartFailures) {
        std::printf("PASS %s\n", name);
    } else {
        std::printf("FAIL %s\n", name);
    }
}

namespace {

using telim::Json;
using telim::wallet::ISigner;
using telim::wallet::KeyLoadResult;
using telim::wallet::SecureBytes;
using telim::wallet::SignResult;
using telim::wallet::SignerKeys;
using telim::walletui::GiftMoveState;
using telim::walletui::WalletCreateState;
using telim::walletui::WalletScreen;
using telim::walletui::WalletUiState;
using telim::walletui::applyImportWords;
using telim::walletui::applyTonWalletResponse;
using telim::walletui::applyTonWalletUpdate;
using telim::walletui::beginCreateConfirm;
using telim::walletui::checkConfirmAnswers;
using telim::walletui::closeWallet;
using telim::walletui::completeMockWalletCreation;
using telim::walletui::finishCreateConfirm;
using telim::walletui::loadStateSigner;
using telim::walletui::pickConfirmIndices;
using telim::walletui::requestCreatedPhrase;
using telim::walletui::startWalletCreation;
using telim::walletui::submitCollectibleTransfer;

bool parseFrame(const std::string &text, Json &out) {
    return telim::jsonParse(text, out);
}

std::string hexEncode(const uint8_t *data, size_t size) {
    static const char kHex[] = "0123456789abcdef";
    std::string out;
    for (size_t i = 0; i < size; ++i) {
        out += kHex[data[i] >> 4];
        out += kHex[data[i] & 0xf];
    }
    return out;
}

// Passworded test vector (see header). Password is test data.
const char *kPasswordedWords[24] = {
    "hospital", "stove", "relief", "fringe", "tongue", "always",
    "charge", "angry", "urge", "sentence", "again", "match", "nerve",
    "inquiry", "senior", "coconut", "label", "tumble", "carry",
    "category", "beauty", "bean", "acid", "luxury"};
const char *kTestPassword = "telim-test-password";
const char *kPasswordedEntropyHex =
    "c5535e0d7351436082f794e0716ca9211e7def45d1a81d4a28d320d49a9e20f"
    "6595caa57c1bbda45caff8816418ad70c8ea6cac2e59c17057416b9324fac0ce9";
const char *kPasswordedSeed32Hex =
    "4d4ac60bbf055bac2e45fd0d9a0eb95817347bf80b8bd89c74b9abf174a85bc6";

// Published ton-crypto vector 0 (passless), reused as the phrase
// Telegram "returns" in the creation-flow test.
const char *kVector0Words[24] = {
    "hospital", "stove", "relief", "fringe", "tongue", "always",
    "charge", "angry", "urge", "sentence", "again", "match", "nerve",
    "inquiry", "senior", "coconut", "label", "tumble", "carry",
    "category", "beauty", "bean", "road", "solution"};

std::vector<std::string> wordsOf(const char *const *w) {
    return std::vector<std::string>(w, w + 24);
}

std::string joined(const char *const *w) {
    std::string out;
    for (int i = 0; i < 24; i++) {
        if (i) out += ' ';
        out += w[i];
    }
    return out;
}

struct FakeSigner : ISigner {
    int calls = 0;
    SignResult sign(const std::string &bocBase64,
                    std::string &outSigned) override {
        calls++;
        outSigned = "SIGNED:" + bocBase64;
        return SignResult::Ok;
    }
};

const char *kValidRecipient =
    "EQCQqH256ZpSbHiVgQznxnScA0fc67PntxMZjQzAtFUssg5I";
const char *kValidRecipientRaw =
    "0:90a87db9e99a526c7895810ce7c6749c0347dcebb3e7b713198d0cc0b4552cb2";
const char *kZeroAddress =
    "EQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAM9c";

// ------------------------------------------------------ password vector
void testPasswordVector() {
    beginSection("passworded mnemonic vector");
    std::vector<std::string> words = wordsOf(kPasswordedWords);
    CHECK(telim::wallet::mnemonicNeedsPassword(words));
    CHECK(telim::wallet::validateMnemonic(words, kTestPassword));
    CHECK(!telim::wallet::validateMnemonic(words));
    CHECK(!telim::wallet::validateMnemonic(words, "wrong-password"));
    SecureBytes entropy;
    CHECK(telim::wallet::mnemonicToEntropy(words, kTestPassword,
                                           entropy));
    CHECK(entropy.size() == 64);
    if (entropy.size() == 64)
        CHECK(hexEncode(entropy.data(), 64) == kPasswordedEntropyHex);
    SecureBytes seed;
    CHECK(telim::wallet::mnemonicToSeed(words, kTestPassword, seed));
    CHECK(seed.size() == 64);
    if (seed.size() == 64)
        CHECK(hexEncode(seed.data(), 32) == kPasswordedSeed32Hex);
    // Passless vector 0 does not need a password.
    CHECK(!telim::wallet::mnemonicNeedsPassword(wordsOf(kVector0Words)));
    CHECK(!telim::wallet::mnemonicNeedsPassword({}));
    // Full key load with the password; refused without / wrong.
    SignerKeys keys;
    CHECK(telim::wallet::loadSignerKeys(words, kTestPassword, keys) ==
          KeyLoadResult::Ok);
    CHECK(keys.loaded());
    SignerKeys noPw;
    CHECK(telim::wallet::loadSignerKeys(words, "", noPw) ==
          KeyLoadResult::InvalidPhrase);
    CHECK(!noPw.loaded());
    SignerKeys wrongPw;
    CHECK(telim::wallet::loadSignerKeys(words, "wrong-password",
                                        wrongPw) ==
          KeyLoadResult::InvalidPhrase);
    endSection("passworded mnemonic vector");
}

// ------------------------------------------------------ password import
void testPasswordImport() {
    beginSection("passworded import UI state");
    std::vector<std::string> words = wordsOf(kPasswordedWords);
    std::string err;
    {
        // Without the password: refused with a specific error, and
        // nothing is stored.
        WalletUiState state;
        CHECK(!applyImportWords(state, words, err));
        CHECK(err.find("password-protected") != std::string::npos);
        CHECK(state.phraseWords[0][0] == '\0');
        CHECK(!state.phraseHasPassword);
    }
    {
        // Wrong password: refused; input buffer wiped.
        WalletUiState state;
        std::snprintf(state.importPasswordBuf,
                      sizeof state.importPasswordBuf, "wrong-password");
        CHECK(!applyImportWords(state, words, "wrong-password", err));
        CHECK(err.find("does not match") != std::string::npos);
        CHECK(state.importPasswordBuf[0] == '\0');
        CHECK(state.phraseWords[0][0] == '\0');
    }
    {
        // Correct password: stored in SecureBytes, buffer wiped,
        // signer loads from session state.
        WalletUiState state;
        std::snprintf(state.importPasswordBuf,
                      sizeof state.importPasswordBuf, "%s",
                      kTestPassword);
        std::snprintf(state.importBuf, sizeof state.importBuf, "%s",
                      joined(kPasswordedWords).c_str());
        CHECK(applyImportWords(state, words, kTestPassword, err));
        CHECK(err.empty());
        CHECK(state.phraseHasPassword);
        CHECK(state.phrasePassword.size() ==
              std::strlen(kTestPassword));
        CHECK(state.importPasswordBuf[0] == '\0');
        CHECK(state.importBuf[0] == '\0');
        std::string loadErr;
        auto signer = loadStateSigner(state, loadErr);
        CHECK(signer.has_value());
        CHECK(signer->loaded());
        // Closing the wallet wipes phrase + password.
        closeWallet(state);
        CHECK(state.phraseWords[0][0] == '\0');
        CHECK(state.phrasePassword.empty());
        CHECK(!state.phraseHasPassword);
        CHECK(!loadStateSigner(state, loadErr).has_value());
    }
    {
        // Demo phrase refused even with a password.
        WalletUiState state;
        std::vector<std::string> demo;
        for (int i = 0; i < 24; i++)
            demo.emplace_back(telim::wallet::kTonMnemonicWordlist[i]);
        CHECK(!applyImportWords(state, demo, kTestPassword, err));
        CHECK(err.find("demo") != std::string::npos);
    }
    {
        // Passless import still works and clears any old password.
        WalletUiState state;
        CHECK(applyImportWords(state, words, kTestPassword, err));
        CHECK(applyImportWords(state, wordsOf(kVector0Words), err));
        CHECK(!state.phraseHasPassword);
        CHECK(state.phrasePassword.empty());
    }
    endSection("passworded import UI state");
}

// ------------------------------------------------------ confirm indices
void testConfirmIndices() {
    beginSection("confirm-words logic");
    for (uint32_t seed : {1u, 2u, 42u, 0xDEADBEEFu, 123456789u}) {
        std::array<int, 3> idx = pickConfirmIndices(seed);
        CHECK(idx[0] >= 0 && idx[2] < 24);
        CHECK(idx[0] < idx[1] && idx[1] < idx[2]);
        // Deterministic for a given seed.
        CHECK(pickConfirmIndices(seed) == idx);
    }
    CHECK(pickConfirmIndices(0) == pickConfirmIndices(0));
    std::array<char[32], 24> words{};
    for (int i = 0; i < 24; i++)
        std::snprintf(words[i], sizeof words[i], "%s", kVector0Words[i]);
    std::array<int, 3> idx{0, 11, 23};
    CHECK(checkConfirmAnswers(words, idx,
                              {"hospital", "match", "solution"}));
    CHECK(checkConfirmAnswers(words, idx,
                              {" Hospital ", "MATCH", "solution"}));
    CHECK(!checkConfirmAnswers(words, idx,
                               {"hospital", "match", "wrong"}));
    CHECK(!checkConfirmAnswers(words, idx, {"hospital", "", "solution"}));
    CHECK(!checkConfirmAnswers(words, {0, 11, 24},
                               {"hospital", "match", "solution"}));
    endSection("confirm-words logic");
}

// ------------------------------------------------------ creation flow
void testCreationFlow() {
    beginSection("wallet creation flow (fake hooks)");
    WalletUiState state;
    state.panelOpen = true;
    state.screen = WalletScreen::CreateWallet;
    int createCalls = 0;
    int phraseCalls = 0;
    std::string lastPhrasePassword = "unset";
    state.createWallet = [&]() {
        createCalls++;
        return (int64_t)7001;
    };
    state.requestSecretPhrase = [&](const std::string &password) {
        phraseCalls++;
        lastPhrasePassword = password;
        return (int64_t)7002;
    };
    CHECK(startWalletCreation(state, false));
    CHECK(createCalls == 1);
    CHECK(state.createState == WalletCreateState::Creating);
    CHECK(state.createExtra == 7001);

    // createUserTonWallet answers with the address; phrase export
    // is not yet reported available, so no fetch yet.
    Json created;
    CHECK(parseFrame(
        R"({"@type":"userTonWalletAddress","@extra":7001,"user_id":42,"wallet_address":"EQAvCREATED","public_key":"AA=="})",
        created));
    CHECK(applyTonWalletResponse(state, created));
    CHECK(state.createdAddress == "EQAvCREATED");
    CHECK(state.createExtra == 0);
    CHECK(phraseCalls == 0);

    // Provisioning update, then Ready + can_export_phrase: the
    // phrase fetch starts automatically with an empty password.
    Json provisioning;
    CHECK(parseFrame(
        R"({"@type":"updateTonWalletState","state":{"@type":"tonWalletState","address":"","public_key":"","gram_amount":0,"is_being_created":true,"is_backup_enabled":false,"can_enable_backup":false,"can_export_phrase":false}})",
        provisioning));
    CHECK(applyTonWalletUpdate(state, provisioning));
    CHECK(state.data.presence == telim::wallet::Presence::Provisioning);
    CHECK(phraseCalls == 0);
    Json ready;
    CHECK(parseFrame(
        R"({"@type":"updateTonWalletState","state":{"@type":"tonWalletState","address":"EQAvCREATED","public_key":"AA==","gram_amount":0,"is_being_created":false,"is_backup_enabled":false,"can_enable_backup":true,"can_export_phrase":true}})",
        ready));
    CHECK(applyTonWalletUpdate(state, ready));
    CHECK(state.data.presence == telim::wallet::Presence::Ready);
    CHECK(state.canExportPhrase);
    CHECK(state.canEnableBackup);
    CHECK(phraseCalls == 1);
    CHECK(lastPhrasePassword.empty());
    CHECK(state.createState == WalletCreateState::FetchingPhrase);
    CHECK(state.phraseExtra == 7002);

    // PASSWORD_MISSING: cloud password asked, retry carries it.
    Json pwMissing;
    CHECK(parseFrame(
        R"({"@type":"error","@extra":7002,"code":401,"message":"PASSWORD_MISSING"})",
        pwMissing));
    CHECK(applyTonWalletResponse(state, pwMissing));
    CHECK(state.createNeedsCloudPassword);
    CHECK(state.createState == WalletCreateState::FetchingPhrase);
    CHECK(state.phraseExtra == 0);
    CHECK(requestCreatedPhrase(state, "cloud-pw"));
    CHECK(phraseCalls == 2);
    CHECK(lastPhrasePassword == "cloud-pw");
    CHECK(!state.createNeedsCloudPassword);

    // The phrase arrives: shown, session memory only.
    Json phrase;
    std::string phraseJson =
        std::string(
            R"({"@type":"tonWalletSecretPhrase","@extra":7002,"secret_phrase":")") +
        joined(kVector0Words) + "\"}";
    CHECK(parseFrame(phraseJson, phrase));
    CHECK(applyTonWalletResponse(state, phrase));
    CHECK(state.createState == WalletCreateState::PhraseReady);
    CHECK(std::string(state.createPhraseWords[0]) == "hospital");
    CHECK(std::string(state.createPhraseWords[23]) == "solution");
    CHECK(state.createCloudPasswordBuf[0] == '\0');

    // Quiz: wrong answers stay, right answers finish and move the
    // phrase into session signing memory, wiping the fetched copy.
    beginCreateConfirm(state, 42);
    CHECK(state.createState == WalletCreateState::Confirming);
    CHECK(state.screen == WalletScreen::CreateConfirm);
    for (int q = 0; q < 3; q++)
        std::snprintf(state.createConfirmAnswers[q],
                      sizeof state.createConfirmAnswers[q], "wrong");
    CHECK(!finishCreateConfirm(state));
    CHECK(state.createState == WalletCreateState::Confirming);
    CHECK(!state.createConfirmError.empty());
    for (int q = 0; q < 3; q++)
        std::snprintf(
            state.createConfirmAnswers[q],
            sizeof state.createConfirmAnswers[q], "%s",
            state.createPhraseWords[state.createConfirmIndices[q]]);
    CHECK(finishCreateConfirm(state));
    CHECK(state.createState == WalletCreateState::Done);
    CHECK(std::string(state.phraseWords[0]) == "hospital");
    CHECK(state.createPhraseWords[0][0] == '\0');
    std::string loadErr;
    CHECK(loadStateSigner(state, loadErr).has_value());
    endSection("wallet creation flow (fake hooks)");
}

void testCreationFailuresAndMock() {
    beginSection("creation failures + mock creation");
    {
        // No live hook: honest failure, nothing faked.
        WalletUiState state;
        CHECK(!startWalletCreation(state, false));
        CHECK(state.createState == WalletCreateState::Failed);
        CHECK(state.createError.find("No live transport") !=
              std::string::npos);
    }
    {
        // Server refusal surfaces verbatim.
        WalletUiState state;
        state.createWallet = []() { return (int64_t)8001; };
        CHECK(startWalletCreation(state, false));
        Json err;
        CHECK(parseFrame(
            R"({"@type":"error","@extra":8001,"code":400,"message":"NOT_ENOUGH_FUNDS"})",
            err));
        CHECK(applyTonWalletResponse(state, err));
        CHECK(state.createState == WalletCreateState::Failed);
        CHECK(state.createError.find("NOT_ENOUGH_FUNDS") !=
              std::string::npos);
    }
    {
        // An unusable (demo) phrase from the server is refused and
        // nothing is stored.
        WalletUiState state;
        state.createWallet = []() { return (int64_t)8002; };
        state.requestSecretPhrase =
            [](const std::string &) { return (int64_t)8003; };
        CHECK(startWalletCreation(state, false));
        CHECK(requestCreatedPhrase(state, ""));
        std::string demo;
        for (int i = 0; i < 24; i++) {
            if (i) demo += ' ';
            demo += telim::wallet::kTonMnemonicWordlist[i];
        }
        Json phrase;
        CHECK(parseFrame(
            std::string(
                R"({"@type":"tonWalletSecretPhrase","@extra":8003,"secret_phrase":")") +
                demo + "\"}",
            phrase));
        CHECK(applyTonWalletResponse(state, phrase));
        CHECK(state.createState == WalletCreateState::Failed);
        CHECK(state.createPhraseWords[0][0] == '\0');
        CHECK(state.phraseWords[0][0] == '\0');
    }
    {
        // Mock: simulated creation with the demo phrase; confirming
        // it never installs a signing phrase.
        WalletUiState state;
        CHECK(startWalletCreation(state, true));
        CHECK(state.createMock);
        CHECK(state.createState == WalletCreateState::Creating);
        completeMockWalletCreation(state);
        CHECK(state.createState == WalletCreateState::PhraseReady);
        CHECK(std::string(state.createPhraseWords[0]) == "abandon");
        beginCreateConfirm(state, 7);
        for (int q = 0; q < 3; q++)
            std::snprintf(
                state.createConfirmAnswers[q],
                sizeof state.createConfirmAnswers[q], "%s",
                state.createPhraseWords[state.createConfirmIndices[q]]);
        CHECK(finishCreateConfirm(state));
        CHECK(state.createState == WalletCreateState::Done);
        CHECK(state.phraseWords[0][0] == '\0');
        CHECK(state.createPhraseWords[0][0] == '\0');
    }
    endSection("creation failures + mock creation");
}

// ------------------------------------------------------ collectible transfer
WalletUiState collectibleState() {
    WalletUiState state;
    state.data.address = kZeroAddress;
    state.data.balanceNano = 10'000'000'000LL;
    state.data.presence = telim::wallet::Presence::Ready;
    state.hasData = true;
    state.data.collectibles.push_back(
        telim::wallet::Collectible{"Gift", "gift", kZeroAddress, false});
    state.selectedCollectible = 0;
    state.walletSeqnoKnown = true;
    state.walletSeqno = 7;
    std::snprintf(state.collectibleRecipient,
                  sizeof state.collectibleRecipient, "%s",
                  kValidRecipient);
    return state;
}

void testCollectibleTransfer() {
    beginSection("collectible transfer via NFT builder");
    {
        WalletUiState state = collectibleState();
        FakeSigner fake;
        std::string capturedTx;
        state.submitTransaction = [&](const std::string &regular,
                                      const std::string &gasless) {
            capturedTx = regular;
            CHECK(gasless.empty());
            return (int64_t)9001;
        };
        submitCollectibleTransfer(state, fake);
        CHECK(state.collectibleTransferState == GiftMoveState::Pending);
        CHECK(fake.calls == 1);
        CHECK(state.txExtra == 9001);
        CHECK(state.txIsCollectibleTransfer);
        CHECK(!state.walletSeqnoKnown);  // seqno single-use
        // Journalled like a send.
        CHECK(state.pendingSends.size() == 1);
        CHECK(state.pendingSends[0].recipientAddress ==
              kValidRecipient);
        CHECK(!state.pendingSends[0].resolved);
        // The built BOC is a TEP-62 NFT transfer whose new owner is
        // the entered recipient (decode like test_wallet_sign).
        CHECK(capturedTx.rfind("SIGNED:", 0) == 0);
        auto tree = telim::wallet::ParseBocTree(
            capturedTx.substr(std::strlen("SIGNED:")));
        CHECK(tree.has_value());
        bool foundBody = false;
        std::string ownerRaw;
        for (const auto &cell : tree->cells) {
            if (cell.bits < 363 || cell.data.size() < 46) continue;
            if (cell.data[0] != 0x5F || cell.data[1] != 0xCC ||
                cell.data[2] != 0x3D || cell.data[3] != 0x14)
                continue;
            foundBody = true;
            auto bitAt = [&cell](int n) {
                return (cell.data[n / 8] >> (7 - (n % 8))) & 1;
            };
            int wc = 0;
            for (int i = 0; i < 8; i++) wc = (wc << 1) | bitAt(99 + i);
            if (wc >= 128) wc -= 256;
            std::string hash;
            for (int w = 0; w < 4; w++) {
                uint64_t part = 0;
                for (int i = 0; i < 64; i++)
                    part = (part << 1) | (uint64_t)bitAt(107 + w * 64 + i);
                char buf[17];
                std::snprintf(buf, sizeof buf, "%016llx",
                              static_cast<unsigned long long>(part));
                hash += buf;
            }
            ownerRaw = std::to_string(wc) + ":" + hash;
            break;
        }
        CHECK(foundBody);
        CHECK(ownerRaw == kValidRecipientRaw);
        // Result confirms: journal resolved, state cleared.
        Json result;
        CHECK(parseFrame(
            R"({"@type":"tonWalletTransferResult","@extra":9001,"is_gasless":false,"msg_hash":"TU9DS0hBU0g=","transaction":{"@type":"tonWalletTransaction","id":"tx-nft-1"}})",
            result));
        CHECK(applyTonWalletResponse(state, result));
        CHECK(state.collectibleTransferState == GiftMoveState::None);
        CHECK(state.pendingSends[0].resolved);
        CHECK(state.pendingSends[0].txId == "tx-nft-1");
        CHECK(state.toast.find("Collectible transferred") !=
              std::string::npos);
    }
    {
        // Invalid recipient: refused before building/signing.
        WalletUiState state = collectibleState();
        std::snprintf(state.collectibleRecipient,
                      sizeof state.collectibleRecipient, "not-an-address");
        FakeSigner fake;
        int hookCalls = 0;
        state.submitTransaction =
            [&](const std::string &, const std::string &) {
                hookCalls++;
                return (int64_t)1;
            };
        submitCollectibleTransfer(state, fake);
        CHECK(state.collectibleTransferState == GiftMoveState::Refused);
        CHECK(fake.calls == 0);
        CHECK(hookCalls == 0);
        CHECK(state.pendingSends.empty());
    }
    {
        // Shortfall: refused, nothing signed.
        WalletUiState state = collectibleState();
        state.data.balanceNano = 10'000'000LL;  // 0.01 TON
        FakeSigner fake;
        submitCollectibleTransfer(state, fake);
        CHECK(state.collectibleTransferState ==
              GiftMoveState::Shortfall);
        CHECK(fake.calls == 0);
    }
    {
        // Error result: refused + journal row failed.
        WalletUiState state = collectibleState();
        FakeSigner fake;
        state.submitTransaction =
            [](const std::string &, const std::string &) {
                return (int64_t)9002;
            };
        submitCollectibleTransfer(state, fake);
        CHECK(state.collectibleTransferState == GiftMoveState::Pending);
        Json err;
        CHECK(parseFrame(
            R"({"@type":"error","@extra":9002,"code":400,"message":"TRANSFER_FAILED"})",
            err));
        CHECK(applyTonWalletResponse(state, err));
        CHECK(state.collectibleTransferState == GiftMoveState::Refused);
        CHECK(state.collectibleTransferError.find("TRANSFER_FAILED") !=
              std::string::npos);
        CHECK(state.data.history[0].status == "Failed");
    }
    endSection("collectible transfer via NFT builder");
}

}  // namespace

int main() {
    testPasswordVector();
    testPasswordImport();
    testConfirmIndices();
    testCreationFlow();
    testCreationFailuresAndMock();
    testCollectibleTransfer();
    std::printf("test_wallet_create: %d checks, %d failures\n", checks,
                failures);
    return failures ? 1 : 0;
}
