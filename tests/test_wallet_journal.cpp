// Telim wallet tail B tests: persistent send journal + live fee
// quotes. Offline only: journal files live in a temp dir, the fee
// transport is a fake hook, fixture JSON stands in for toncenter.
// No real TON is ever sent and no network is touched.

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include <sys/stat.h>
#include <unistd.h>

#include "json.h"
#include "ui/wallet.h"
#include "wallet/journal.h"
#include "wallet/toncenter.h"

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

using telim::wallet::JournalEntry;
using telim::wallet::JournalLoadStatus;
using telim::walletui::PendingSend;
using telim::walletui::WalletUiState;

const char *kRecipient =
    "EQCQqH256ZpSbHiVgQznxnScA0fc67PntxMZjQzAtFUssg5I";

std::filesystem::path tempDir() {
    auto dir = std::filesystem::temp_directory_path() /
               ("telim-wallet-journal-" +
                std::to_string(static_cast<long long>(::getpid())));
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    return dir;
}

JournalEntry entry(const std::string &op, bool resolved = false) {
    JournalEntry e;
    e.operationId = op;
    e.recipientAddress = kRecipient;
    e.amountNano = 1'500'000'000LL;
    e.gasless = false;
    e.msgHashBase64 = "TU9DS0hBU0g=";
    e.txId = resolved ? "tx-1" : "";
    e.resolved = resolved;
    e.createdUnix = 1796800000;
    return e;
}

std::string readFile(const std::filesystem::path &path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

void testRoundTrip(const std::filesystem::path &dir) {
    beginSection("journal: round-trip + whitelist");
    std::vector<JournalEntry> entries = {entry("op-1"), entry("op-2", true)};
    entries[1].gasless = true;
    std::string text = telim::wallet::serializeJournal(entries);
    // Whitelist: no secret-shaped field can appear on disk.
    for (const char *bad : {"phrase", "private", "password", "secret",
                            "comment", "boc", "key"})
        CHECK(text.find(bad) == std::string::npos);
    std::vector<JournalEntry> back;
    CHECK(telim::wallet::parseJournal(text, back));
    CHECK(back.size() == 2);
    CHECK(back[0].operationId == "op-1");
    CHECK(back[0].recipientAddress == kRecipient);
    CHECK(back[0].amountNano == 1'500'000'000LL);
    CHECK(back[0].msgHashBase64 == "TU9DS0hBU0g=");
    CHECK(!back[0].resolved);
    CHECK(back[0].createdUnix == 1796800000);
    CHECK(back[1].resolved && back[1].gasless && back[1].txId == "tx-1");

    auto path = dir / "wallet-journal.json";
    CHECK(telim::wallet::saveJournalFile(path.string(), entries));
    std::vector<JournalEntry> loaded;
    CHECK(telim::wallet::loadJournalFile(path.string(), loaded) ==
          JournalLoadStatus::Loaded);
    CHECK(loaded.size() == 2);
    // Owner-only permissions (recipients/amounts, even with no secrets).
    struct stat st {};
    CHECK(::stat(path.c_str(), &st) == 0);
    CHECK((st.st_mode & 0777) == 0600);
    // No tmp file is left behind after a successful atomic save.
    CHECK(!std::filesystem::exists(path.string() + ".tmp"));

    // Unknown fields on read are dropped on the next write.
    std::vector<JournalEntry> withJunk;
    CHECK(telim::wallet::parseJournal(
        R"({"version":1,"entries":[{"operation_id":"op-9",)"
        R"("recipient_address":"EQx","amount_nano":100000000,)"
        R"("phrase":"should never persist"}]})",
        withJunk));
    CHECK(withJunk.size() == 1);
    CHECK(telim::wallet::serializeJournal(withJunk)
              .find("phrase") == std::string::npos);
    endSection("journal: round-trip + whitelist");
}

void testCorruptAndAtomic(const std::filesystem::path &dir) {
    beginSection("journal: missing/corrupt/atomicity");
    std::vector<JournalEntry> out = {entry("op-1")};
    auto missing = dir / "nope" / "wallet-journal.json";
    CHECK(telim::wallet::loadJournalFile(missing.string(), out) ==
          JournalLoadStatus::Missing);
    CHECK(out.empty());

    auto path = dir / "corrupt.json";
    for (const char *bad :
         {"", "not json", "[]", R"({"version":2,"entries":[]})",
          R"({"version":1})", R"({"version":1,"entries":{}})",
          R"({"version":1,"entries":[{"operation_id":"op-1"}]})",
          R"({"version":1,"entries":[{"operation_id":"","recipient_address":"EQx","amount_nano":1}]})",
          R"({"version":1,"entries":[{"operation_id":"op-1","recipient_address":"EQx","amount_nano":0}]})",
          R"({"version":1,"entries":[{"operation_id":"op-1","recipient_address":"EQx","amount_nano":"12x"}]})"}) {
        { std::ofstream f(path); f << bad; }
        out = {entry("op-1")};
        CHECK(telim::wallet::loadJournalFile(path.string(), out) ==
              JournalLoadStatus::Corrupt);
        CHECK(out.empty());  // honest empty, never partial, no crash
    }

    // Atomicity: a torn tmp file next to a good journal changes
    // nothing; the next save replaces the journal whole.
    auto good = dir / "good.json";
    CHECK(telim::wallet::saveJournalFile(good.string(), {entry("op-1")}));
    { std::ofstream f(good.string() + ".tmp"); f << "{\"version\":1,\"ent"; }
    CHECK(telim::wallet::loadJournalFile(good.string(), out) ==
          JournalLoadStatus::Loaded);
    CHECK(out.size() == 1 && out[0].operationId == "op-1");
    CHECK(telim::wallet::saveJournalFile(
        good.string(), {entry("op-1"), entry("op-2")}));
    CHECK(telim::wallet::loadJournalFile(good.string(), out) ==
          JournalLoadStatus::Loaded);
    CHECK(out.size() == 2);
    CHECK(readFile(good).find("op-2") != std::string::npos);
    // Save creates parent directories (fresh data dir).
    auto nested = dir / "a" / "b" / "wallet-journal.json";
    CHECK(telim::wallet::saveJournalFile(nested.string(), {}));
    CHECK(telim::wallet::loadJournalFile(nested.string(), out) ==
          JournalLoadStatus::Loaded);
    CHECK(out.empty());
    CHECK(!telim::wallet::saveJournalFile("", {}));
    endSection("journal: missing/corrupt/atomicity");
}

void testReconcile() {
    beginSection("journal: reconcile states");
    std::vector<JournalEntry> in = {entry("op-1"), entry("op-2", true),
                                    entry("op-3")};
    auto out = telim::wallet::reconcileJournal(in);
    CHECK(out.size() == 2);  // resolved pruned, pending kept in order
    CHECK(out[0].operationId == "op-1");
    CHECK(out[1].operationId == "op-3");
    // Duplicate id: newest copy wins, in the newest position.
    JournalEntry newer = entry("op-1");
    newer.msgHashBase64 = "TkVX";
    out = telim::wallet::reconcileJournal({entry("op-1"), entry("op-2"),
                                           newer});
    CHECK(out.size() == 2);
    CHECK(out[0].operationId == "op-2");
    CHECK(out[1].operationId == "op-1");
    CHECK(out[1].msgHashBase64 == "TkVX");
    // Cap: newest kJournalMaxEntries survive.
    std::vector<JournalEntry> many;
    for (size_t i = 0; i < telim::wallet::kJournalMaxEntries + 5; i++)
        many.push_back(entry("op-" + std::to_string(i)));
    out = telim::wallet::reconcileJournal(many);
    CHECK(out.size() == telim::wallet::kJournalMaxEntries);
    CHECK(out.front().operationId == "op-5");
    endSection("journal: reconcile states");
}

WalletUiState liveState(const std::string &journalPath) {
    WalletUiState state;
    state.data.address = kRecipient;
    state.data.balanceNano = 10'000'000'000LL;
    state.data.presence = telim::wallet::Presence::Ready;
    state.data.mode = telim::wallet::DeviceMode::Full;
    state.hasData = true;
    state.journalPath = journalPath;
    return state;
}

void testUiWiring(const std::filesystem::path &dir) {
    beginSection("journal: UI load/persist wiring");
    auto path = (dir / "ui" / "wallet-journal.json").string();
    // Previous run left a pending + a resolved entry.
    CHECK(telim::wallet::saveJournalFile(
        path, {entry("op-3"), entry("op-4", true)}));
    WalletUiState state = liveState(path);
    telim::walletui::openWalletPanel(state, false);
    CHECK(state.pendingSends.size() == 1);  // resolved pruned
    CHECK(state.pendingSends[0].operationId == "op-3");
    CHECK(state.lastSendingId == 4);  // ids never reused
    CHECK(!state.data.history.empty());
    CHECK(state.data.history[0].id == "op-3");
    CHECK(state.data.history[0].status == "Pending");
    // Loading again is latched (no duplicates).
    telim::walletui::loadWalletJournal(state);
    CHECK(state.pendingSends.size() == 1);

    // A submitted send persists before its outcome is known, and a
    // fresh state (restart) restores it as pending.
    state.recipientAddress = kRecipient;
    state.amountNano = 1'500'000'000LL;
    state.feeNano = -1;
    state.confirmedFeeNano = -1;
    state.vaultUnlocked = true;
    telim::wallet::StubSigner stub;
    // StubSigner refuses; use a fake through submitSignedTransfer's
    // signer seam instead.
    struct FakeSigner : telim::wallet::ISigner {
        telim::wallet::SignResult sign(
            const std::string &boc, std::string &out) override {
            out = "SIGNED:" + boc;
            return telim::wallet::SignResult::Ok;
        }
    } fake;
    (void)stub;
    state.submitTransfer = [](const telim::walletui::SignedTransfer &) {
        return (int64_t)777;
    };
    auto outcome = telim::walletui::submitSignedTransfer(state, fake,
                                                         "UkVH", "");
    CHECK(outcome == telim::walletui::SendOutcome::Pending);
    CHECK(state.pendingSends.size() == 2);
    CHECK(state.pendingSends[1].operationId == "op-5");  // not reused
    CHECK(state.pendingSends[1].createdUnix > 0);
    WalletUiState restarted = liveState(path);
    telim::walletui::openWalletPanel(restarted, false);
    CHECK(restarted.pendingSends.size() == 2);
    CHECK(restarted.pendingSends[1].operationId == "op-5");
    CHECK(!restarted.pendingSends[1].resolved);

    // Corrupt file: honest empty + error note, panel still opens.
    { std::ofstream f(path); f << "garbage{"; }
    WalletUiState corrupt = liveState(path);
    telim::walletui::openWalletPanel(corrupt, false);
    CHECK(corrupt.pendingSends.empty());
    CHECK(!corrupt.journalError.empty());

    // No path (mock/tests): in-memory only, nothing written.
    WalletUiState mock;
    telim::walletui::openWalletPanel(mock, true);
    CHECK(mock.journalPath.empty());
    CHECK(telim::walletui::persistWalletJournal(mock));
    endSection("journal: UI load/persist wiring");
}

// Fixture emulateTrace body (shape: gram.md §3.7 / toncenter.cpp).
std::string emulateFixture(const std::string &fee, bool aborted = false,
                           int computeExit = 0, int actionResult = 0) {
    return std::string(
               R"({"trace":{"tx_hash":"HASH1"},"transactions":{"HASH1":)"
               R"({"account":"0:90a87db9","total_fees":")") +
           fee + R"(","description":{"aborted":)" +
           (aborted ? "true" : "false") +
           R"(,"compute_ph":{"success":true,"exit_code":)" +
           std::to_string(computeExit) +
           R"(},"action":{"success":true,"result_code":)" +
           std::to_string(actionResult) + "}}}}}";
}

void testFeeParser() {
    beginSection("fee: emulateTrace response parser");
    int64_t fee = -1;
    std::string err;
    CHECK(telim::walletui::parseFeeQuoteResponse(emulateFixture("123456"),
                                                 fee, err));
    CHECK(fee == 123456);
    CHECK(err.empty());
    CHECK(telim::walletui::parseFeeQuoteResponse(
        emulateFixture("7000", false, 1, 0), fee, err));
    CHECK(fee == 7000);
    for (const std::string &bad :
         {emulateFixture("1", true), emulateFixture("1", false, 2),
          emulateFixture("1", false, 0, 1), emulateFixture("-5"),
          emulateFixture("12x"), std::string(""),
          std::string("not json"),
          std::string(R"({"error":"endpoint not supported","code":404})"),
          std::string(R"({"trace":{}})")}) {
        fee = -42;
        CHECK(!telim::walletui::parseFeeQuoteResponse(bad, fee, err));
        CHECK(fee == -42);  // untouched on failure
        CHECK(!err.empty());
    }
    // Request shape: POST emulateTrace, ignore_chksig, unsigned BOC
    // passed through verbatim.
    auto req = telim::wallet::EmulateTraceRequest("dW5zaWduZWQ=");
    CHECK(req.post);
    CHECK(req.endpoint == "/api/emulate/v1/emulateTrace");
    telim::Json body;
    CHECK(telim::jsonParse(req.payload, body));
    CHECK(body.find("boc")->asString() == "dW5zaWduZWQ=");
    CHECK(body.find("ignore_chksig")->asBool(false));
    endSection("fee: emulateTrace response parser");
}

WalletUiState confirmState() {
    WalletUiState state = liveState("");
    state.recipientAddress = kRecipient;
    state.amountNano = 1'500'000'000LL;
    state.feeNano = -1;
    state.confirmedFeeNano = -1;
    state.walletSeqnoKnown = true;
    state.walletSeqno = 7;
    state.screen = telim::walletui::WalletScreen::SendConfirm;
    return state;
}

bool applyFrame(WalletUiState &state, const std::string &text) {
    telim::Json frame;
    if (!telim::jsonParse(text, frame)) return false;
    return telim::walletui::applyTonWalletResponse(state, frame);
}

std::string textFrame(int64_t extra, const std::string &body) {
    telim::Json frame = telim::Json::makeObj();
    frame.set("@type", telim::Json::makeStr("text"));
    frame.set("@extra", telim::Json::makeInt(extra));
    frame.set("text", telim::Json::makeStr(body));
    return frame.dump();
}

void testFeeQuoteFlow() {
    beginSection("fee: quote request + routing (fake transport)");
    WalletUiState state = confirmState();
    std::string gotEndpoint, gotPayload;
    bool gotPost = false;
    int calls = 0;
    state.requestTonCenter = [&](const std::string &endpoint, bool post,
                                 const std::string &payload) {
        calls++;
        gotEndpoint = endpoint;
        gotPost = post;
        gotPayload = payload;
        return (int64_t)555;
    };
    CHECK(telim::walletui::requestFeeQuote(state));
    CHECK(calls == 1);
    CHECK(gotPost);
    CHECK(gotEndpoint == "/api/emulate/v1/emulateTrace");
    telim::Json payload;
    CHECK(telim::jsonParse(gotPayload, payload));
    CHECK(!payload.find("boc")->asString().empty());
    CHECK(payload.find("ignore_chksig")->asBool(false));
    CHECK(state.feeFetching);
    // Once per distinct send: no re-ask while in flight or after.
    CHECK(!telim::walletui::requestFeeQuote(state));
    CHECK(calls == 1);
    // Success: fee lands, labelled live, confirm gate satisfied.
    CHECK(applyFrame(state, textFrame(555, emulateFixture("2500000"))));
    CHECK(state.feeNano == 2500000);
    CHECK(state.feeFromLiveQuote);
    CHECK(state.confirmedFeeNano == 2500000);
    CHECK(!state.feeChanged);
    CHECK(!state.feeFetching);
    CHECK(!telim::walletui::requestFeeQuote(state));
    CHECK(calls == 1);

    // Failure: fee stays unavailable, send is not blocked
    // (feeNano == confirmedFeeNano == -1 passes the confirm gate).
    WalletUiState failed = confirmState();
    failed.requestTonCenter = [](const std::string &, bool,
                                 const std::string &) {
        return (int64_t)556;
    };
    CHECK(telim::walletui::requestFeeQuote(failed));
    CHECK(applyFrame(
        failed, textFrame(556, R"({"error":"not supported","code":404})")));
    CHECK(failed.feeNano == -1);
    CHECK(!failed.feeFromLiveQuote);
    CHECK(!failed.feeError.empty());
    CHECK(failed.feeNano == failed.confirmedFeeNano);
    CHECK(!failed.feeChanged);

    // Transport error frame: same honest unavailable state.
    WalletUiState errored = confirmState();
    errored.requestTonCenter = [](const std::string &, bool,
                                  const std::string &) {
        return (int64_t)557;
    };
    CHECK(telim::walletui::requestFeeQuote(errored));
    CHECK(applyFrame(errored,
                     R"({"@type":"error","@extra":557,"code":400,)"
                     R"("message":"Bad endpoint"})"));
    CHECK(errored.feeNano == -1);
    CHECK(errored.feeError == "Bad endpoint");

    // No seqno yet: no request, not latched — quotes once it lands.
    WalletUiState noSeqno = confirmState();
    noSeqno.walletSeqnoKnown = false;
    int seqnoCalls = 0;
    noSeqno.requestTonCenter = [&](const std::string &, bool,
                                   const std::string &) {
        seqnoCalls++;
        return (int64_t)558;
    };
    CHECK(!telim::walletui::requestFeeQuote(noSeqno));
    CHECK(seqnoCalls == 0);
    noSeqno.walletSeqnoKnown = true;
    CHECK(telim::walletui::requestFeeQuote(noSeqno));
    CHECK(seqnoCalls == 1);

    // No transport wired: honest error, fee unavailable.
    WalletUiState noTransport = confirmState();
    CHECK(!telim::walletui::requestFeeQuote(noTransport));
    CHECK(noTransport.feeNano == -1);
    CHECK(!noTransport.feeError.empty());

    // Stale quote (comment edited in flight) is discarded, and the
    // next request re-quotes the current send.
    WalletUiState stale = confirmState();
    int staleCalls = 0;
    stale.requestTonCenter = [&](const std::string &, bool,
                                 const std::string &) {
        staleCalls++;
        return (int64_t)(600 + staleCalls);
    };
    CHECK(telim::walletui::requestFeeQuote(stale));
    std::snprintf(stale.commentBuf, sizeof stale.commentBuf, "hi");
    CHECK(applyFrame(stale, textFrame(601, emulateFixture("2500000"))));
    CHECK(stale.feeNano == -1);  // discarded, not applied
    CHECK(telim::walletui::requestFeeQuote(stale));
    CHECK(staleCalls == 2);
    endSection("fee: quote request + routing (fake transport)");
}

}  // namespace

int main() {
    auto dir = tempDir();
    testRoundTrip(dir);
    testCorruptAndAtomic(dir);
    testReconcile();
    testUiWiring(dir);
    testFeeParser();
    testFeeQuoteFlow();
    std::filesystem::remove_all(dir);
    std::printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
