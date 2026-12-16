// Telim — wallet/ TON wallet UI (CUI).
//
// Behaviour reference: tdesktop `wallet/` as documented in
// ~/workspace/analysis/tdesktop-review/wallet.md (behaviour reference
// only — tdesktop is GPLv3, no code copied). The note's §2 layouts
// L1–L15 and §3 controls 1–62 are the spec; §4 is the state model;
// §5 is the Telim mapping (no TDLib wallet exists — custom track).
//
// Data layer: this UI codes against `src/wallet/wallet.h`
// (namespace telim::wallet) only — WalletState, TxItem, Collectible,
// formatTon/formatFiat/isValidTonAddress, ISigner/StubSigner,
// mockWalletState. It owns no keys, never generates or stores a real
// seed phrase, and never presents a transaction as sent: the send
// flow builds the unsigned transfer (Worker A, src/wallet/boc_build.h),
// signs it through ISigner (Worker B's WalletSigner in live mode),
// submits it through the TonWallet manager (state.submitTransfer /
// state.submitTransaction hooks, set by the coordinator), and models
// three outcomes — Submitted (transaction confirmed in the
// TonWalletTransferResult), Pending (signed + submitted, outcome
// unknown), NotSent (refused/failed). A send whose outcome is unknown
// is shown as pending, never sent or failed (wallet.md §4 /
// SendError::SubmissionUnknown). The transfer builder and signer are
// parallel work: while their headers are absent the UI compiles with
// the guarded-out path and refuses sends honestly instead of faking
// them (see submitSend in wallet.cpp).
//
// Wallet creation (wallet tail C): the Missing (no-wallet) panel
// offers Create, which calls TDLib createUserTonWallet through the
// state.createWallet hook (main.cpp supplies the current user's id;
// td_api.tl:17775 — note the scheme describes creating a wallet for
// a specified regular user and requires the current user to have a
// positive TON balance, so a server refusal is surfaced honestly,
// never hidden), tracks is_being_created provisioning from
// updateTonWalletState, then fetches the phrase with
// getTonWalletSecretPhrase (td_api.tl:17782; empty password first,
// cloud password only after a PASSWORD_MISSING error), shows it
// once, and quizzes 3 random word positions before finishing. The
// phrase lives in session memory only and is wiped on close.
//
// Passworded import (wallet tail C): the import box has an optional
// phrase-password field. The TON password is the HMAC message in
// the mnemonic derivation (src/wallet/mnemonic.h); it is held in a
// wallet::SecureBytes for the session, the input buffer is wiped
// after every import attempt, and it is never persisted or logged.
//
// NFT images + pending-tx polling (wallet tail worker C): collectible
// rows request the tonNft thumbnail file and the preview requests the
// image file (photoSize.photo, td_api.tl:2572/376) through the
// downloadWalletFile hook (FilesManager::downloadFile); updateFile /
// file frames are routed into state.nftImages by applyWalletFileUpdate
// (non-consuming for updateFile — the Session still gets the frame),
// and a downloaded path renders through the textureForPath hook
// (main.cpp's cached thumbnailTexture, the same path history uses).
// Loading / failed / no-image are shown as such; mock mode renders a
// generated, labelled placeholder and never downloads. Pending
// journal entries carrying a msg_hash are polled with
// getTonWalletTransactionByMsgHash (td_api.tl:17757 — errors until
// the transaction is finalized) on panel open and then on a bounded
// backoff while the panel stays open; a finalized transaction
// reconciles the journal entry (resolved, tx id, journal persisted)
// and stops its polling, an error keeps it honestly pending.
//
// Mock mode: draw/open functions take `mock`; when true, state is
// seeded from wallet::mockWalletState() and every value on screen is
// labelled mock. Creation in mock mode is simulated with the demo
// phrase, clearly labelled, and never enables signing.
//
// Screens are drawn as CUI dialogs from drawWalletDialogs(), the
// per-frame entry the coordinator calls (same pattern as
// payments::drawPaymentsDialog). Entry points below open one screen;
// TELIM_DEBUG_WALLET values are handled by openWalletDebug() — the
// coordinator wires getenv("TELIM_DEBUG_WALLET") to it in main.cpp.

#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include <cui/cui.h>

#include "json.h"
#include "ui/kit.h"
#include "wallet/secure_bytes.h"
#include "wallet/wallet.h"

#if __has_include("wallet/boc_build.h") && \
    __has_include("wallet/signer.h") && \
    __has_include("wallet/wallet_signer.h")
#include "wallet/wallet_signer.h"
#endif

namespace telim::walletui {

// ---------------------------------------------------------------- constants
// Minimum transfer, wallet.md §4 (kTransferMinNanosDefault).
inline constexpr int64_t kWalletMinTransferNano = 100'000'000;  // 0.1 TON
// Panel proportions, wallet.md L1/L3 (392 px wide; card 190 px high).
inline constexpr float kWalletPanelWidth = 392;
inline constexpr float kWalletWideWidth = 520;
// Comment length cap. UNVERIFIED: the note cites ApplyCommentLimit
// (wallet_content.cpp:5310) without a number; 1024 is Telim's cap
// until the value is verified against the reference.
inline constexpr size_t kWalletCommentMaxChars = 1024;
// Fixed TON attached to a collectible transfer, wallet.md L8
// (CollectibleTransferAttachedNanos, wallet_session.h:451 region).
// UNVERIFIED: the note gives no value; 0.05 TON is Telim's placeholder
// until the value is verified.
inline constexpr int64_t kCollectibleTransferAttachedNano = 50'000'000;
// Gas reserve kept back by "Stake all", wallet.md L9 (gas minimums).
// UNVERIFIED: the note gives no value; 0.05 TON is Telim's placeholder.
inline constexpr int64_t kStakingGasReserveNano = 50'000'000;
// Minimum stake. UNVERIFIED: the note names a too-small-stake error
// (lng_wallet_staking_error_*) without a value; 1 TON is Telim's
// placeholder until verified.
inline constexpr int64_t kStakingMinNano = 1'000'000'000;
// Mock staking APR (percent). Labelled mock wherever shown; the real
// APR is server-served (wallet.md §6 item 10, UNVERIFIED source).
inline constexpr double kMockStakingAprPercent = 5.0;

// ---------------------------------------------------------------- pure helpers
// Parses a TON amount typed by the user ("1.5", "0.1"). A comma is
// refused (wallet.md L4: OpenSendGramsLink refuses commas). Returns
// false + `error` when malformed; `nano` is untouched then.
bool parseTonAmount(const std::string &text, int64_t &nano,
                    std::string &error);
// "1.5" TON -> nano, for fiat-typed entry at the given rate (TON per
// 1 unit of fiat is 1/rate). False when malformed or rate unavailable.
bool parseFiatAmount(const std::string &text, double fiatRate,
                     int64_t &nano, std::string &error);
// Address printed in groups of 4 characters (wallet.md L6).
std::string groupAddress4(const std::string &address);
// Short address for list rows: first 6 + "..." + last 4.
std::string shortAddress(const std::string &address);
// "" when the send amount is usable, else the error text (minimum,
// insufficient balance incl. fee). feeNano < 0 means the fee quote is
// unavailable — the balance check then ignores the fee and the caller
// must show the fee as unavailable.
std::string sendAmountError(int64_t amountNano, int64_t balanceNano,
                            int64_t feeNano);
// Fee estimate used ONLY in mock mode, labelled "estimated (mock)" on
// screen. Live mode quotes the fee by emulating the unsigned transfer
// BOC through toncenter (requestFeeQuote below); until a quote lands
// feeNano stays -1 and the fee shows as unavailable — never faked.
int64_t estimateFeeNano(int64_t amountNano);
// Yearly staking return in nano at aprPercent.
int64_t stakingYearlyNano(int64_t stakedNano, double aprPercent);
// "" when the passcode is acceptable, else the error text.
std::string validatePasscode(const std::string &pass,
                             const std::string &confirm);
// "" when the 24 imported words are well-formed (count, letters,
// TON wordlist membership), else the error text. Full seed
// validation (incl. the password checks) happens in
// applyImportWords.
std::string validateImportWords(const std::vector<std::string> &words);
// Splits pasted phrase text on whitespace.
std::vector<std::string> splitPhraseWords(const std::string &text);
// True when the comment exceeds the length cap.
bool commentTooLong(const std::string &comment);

// Fiat currencies for the chooser (wallet.md L12). Names are the
// standard ISO 4217 English names.
struct FiatCurrency {
    const char *code;
    const char *name;
};
const std::vector<FiatCurrency> &fiatCurrencies();
// Substring filter (ASCII case-folded) over code + name.
std::vector<FiatCurrency> filterCurrencies(const std::string &query);

// ---------------------------------------------------------------- send outcome
// Three outcomes, never two (wallet.md §7 item 8): a refused send is
// NotSent, an unknown outcome is Pending, a confirmed transfer is
// Submitted. Submitted is set ONLY from a TonWalletTransferResult
// whose transaction field is present; a null transaction means the
// transfer is still pending (Pending), never Submitted.
enum class SendOutcome { None, NotSent, Pending, Submitted, SubmittedMock };
enum class SignOutcome { RefusedNoEngine, Locked, Invalid, Unknown };

// A signed transfer ready for TDLib submission. The BOCs are standard
// padded base64 (the form ISigner produces and the BOC builder
// produces); the TonWallet manager passes them to TDLib's `bytes`
// fields verbatim. userId 0 = unknown (address-only send).
struct SignedTransfer {
    int64_t userId = 0;
    std::string address;
    int64_t amountNano = 0;
    std::string comment;
    bool commentEncrypted = false;
    int32_t sendingId = 0;
    std::string regularSignedBase64;
    std::string gaslessSignedBase64;  // "" = regular-only
};

// Live submit hooks, set by the coordinator (main.cpp) in live mode.
// They call the TonWallet manager and return the @extra id, or 0 when
// no live transport is wired. Null in mock mode and in tests — the UI
// then refuses the submit honestly instead of faking a send.
using TonWalletSubmitFn =
    std::function<int64_t(const SignedTransfer &)>;
using TonWalletTxSubmitFn = std::function<int64_t(
    const std::string &regularSignedBase64,
    const std::string &gaslessSignedBase64)>;

// Live toncenter request hook, set by the coordinator (main.cpp) in
// live mode: calls the TonWallet manager's sendTonCenterApiRequest
// and returns the @extra id, or 0 when no live transport is wired.
// Null in mock mode and in tests — the UI then refuses seqno fetches
// honestly instead of faking a sequence number.
using TonCenterRequestFn = std::function<int64_t(
    const std::string &endpoint, bool isPost,
    const std::string &queryOrPayload)>;

// Live history/collectibles hooks, set by the coordinator (main.cpp)
// in live mode: they call the TonWallet manager's
// getTonWalletTransactions (direction null = all) / getTonWalletNfts
// and return the @extra id, or 0 when no live transport is wired.
// Null in mock mode and in tests — no request is issued then and the
// mock rows stay untouched. Responses are matched by @extra in
// applyTonWalletResponse and mapped by wallet/wallet_mapping.h.
using TonWalletHistoryFn =
    std::function<int64_t(const std::string &offset, int32_t limit)>;
using TonWalletNftsFn =
    std::function<int64_t(const std::string &offset, int32_t limit)>;
inline constexpr int32_t kWalletHistoryPageLimit = 50;
// getTonWalletNfts limit must be positive and <= 20 (td_api.tl:17836).
inline constexpr int32_t kWalletNftsPageLimit = 20;
// Live wallet-creation hooks, set by the coordinator (main.cpp) in
// live mode. createWallet calls TonWalletManager::createUserTonWallet
// with the current user's id; requestSecretPhrase calls
// getTonWalletSecretPhrase(password) — pass "" unless a
// PASSWORD_MISSING error asked for the cloud password. Both return
// the @extra id, or 0 when no live transport is wired. Null in mock
// mode and in tests.
using TonWalletCreateFn = std::function<int64_t()>;
using TonWalletSecretPhraseFn =
    std::function<int64_t(const std::string &password)>;
// Live pending-tx poll hook (wallet tail worker C): calls
// TonWalletManager::getTonWalletTransactionByMsgHash(msgHash) and
// returns the @extra id, or 0 when no live transport is wired. The
// msg_hash is passed verbatim as received in the
// tonWalletTransferResult (bytes field, base64 in TDLib JSON; the
// function parameter is msg_hash:string, td_api.tl:17757 — the live
// encoding is unverified, the value is never re-encoded here).
// Null in mock mode and in tests — no poll is issued then.
using TonWalletPollFn =
    std::function<int64_t(const std::string &msgHashBase64)>;
// Live file-download hook: FilesManager::downloadFile(fileId,
// priority, 0, 0, false); returns the @extra id or 0. Progress and
// completion arrive as updateFile frames (td_api.tl:12078).
using WalletDownloadFileFn =
    std::function<int64_t(int32_t fileId, int32_t priority)>;
// Cached-texture hook: main.cpp's thumbnailTexture (the history
// thumbnail path — cui_image_load + FFmpeg fallback, cached per
// path). Returns 0 when the file cannot be decoded. Null in tests.
using WalletTextureFn =
    std::function<cui_texture(cui_ctx *ui, const std::string &path)>;

// One collectible image/thumbnail download, keyed by TDLib file id.
// Ready only once updateFile reports is_downloading_completed with a
// local path — a partial file is never rendered as the image.
enum class NftImagePhase {
    NoImage,       // tonNft carries no image/thumbnail file
    NotRequested,  // file known, download not started (or mock)
    Downloading,   // downloadFile issued / updateFile active
    Ready,         // downloaded; localPath renderable
    Failed,        // error frame, or retry bound exhausted
};
struct NftImageDownload {
    int32_t fileId = 0;
    NftImagePhase phase = NftImagePhase::NotRequested;
    int64_t extra = 0;  // @extra of the in-flight downloadFile
    std::string localPath;
    std::string error;
    int attempts = 0;
    int64_t downloadedSize = 0;
    int64_t totalSize = 0;  // file.size / expected_size, 0 = unknown
};
// Bounded retries: at most this many download attempts per file;
// manual retry (retryCollectibleImage) is the only re-issue path and
// it stops at the bound.
inline constexpr int kNftImageMaxAttempts = 3;

// One pending journal entry's msg_hash poll schedule. attempts counts
// completed polls that did not finalize the transaction; exhausted
// stops automatic polling (manual retry via retryTxPoll).
struct TxPoll {
    std::string operationId;
    std::string msgHashBase64;
    int64_t extra = 0;  // @extra of the in-flight poll, 0 = none
    int attempts = 0;
    int64_t nextPollMs = 0;  // steady-clock ms; 0 = due now
    std::string lastError;
    bool exhausted = false;
};
// Bounded backoff while the panel is open: 5s, 10s, 20s, 40s, then
// 60s, at most kTxPollMaxAttempts automatic polls per entry.
// Exhaustion is sticky across panel close/reopen; only the manual
// retry (retryTxPoll) re-arms automatic polling.
inline constexpr int kTxPollMaxAttempts = 12;
inline constexpr int64_t kTxPollBaseDelayMs = 5000;
inline constexpr int64_t kTxPollMaxDelayMs = 60000;
// At most this many polls in flight at once.
inline constexpr size_t kTxPollMaxInFlight = 4;

// One journalled send (wallet.md §7 item 8: sends are journalled
// with operation ids and reconciled later). Persisted across
// restarts through src/wallet/journal.{h,cpp} when the coordinator
// sets WalletUiState::journalPath (live mode); mock mode and tests
// without a path keep it in memory only. No secret ever enters the
// journal — this struct has no phrase/key/password/BOC field.
// `resolved` flips true once the transaction confirms.
struct PendingSend {
    std::string operationId;  // "op-<sendingId>"
    std::string recipientAddress;
    int64_t amountNano = 0;
    bool gasless = false;
    bool collectible = false;  // NFT move/transfer, not a TON send
    std::string msgHashBase64;  // from TonWalletTransferResult
    std::string txId;           // filled when the transaction confirms
    bool resolved = false;
    int64_t createdUnix = 0;  // seconds; 0 = unknown
};

// Maps an ISigner result to the UI outcome + honest message text.
// RefusedNoEngine -> "signing engine not available — nothing was sent".
SignOutcome mapSignResult(wallet::SignResult r, std::string &message);

// ---------------------------------------------------------------- TON Connect
enum class TonConnectPhase {
    Loading,
    Locked,
    Restore,
    Confirm,
    Notice,
    Unhandled,
};
const char *tonConnectPhaseName(TonConnectPhase phase);

// ---------------------------------------------------------------- screens
// One value per wallet.md layout L1–L15 (plus Busy/KeyChanged from §3).
enum class WalletScreen {
    None,
    Panel,               // L1/L2 wallet home
    Receive,             // L6
    SendRecipient,       // L5 recipient picker
    Send,                // L5 send box
    SendConfirm,         // L5 confirm box
    SendComment,         // L5 comment box
    TxDetails,           // L7
    CollectiblePreview,  // L8
    CollectibleTransfer, // L8
    StakingIntro,        // L9
    StakingAmount,       // L9
    YourStake,           // L9
    StakingPending,      // L9
    PhraseWarning,       // L10
    PhraseReveal,        // L10
    BackupHub,           // L10
    BackupPhrase,        // L10
    BackupQuiz,          // L10
    BackupDisable,       // L10
    Import,              // L10
    CreateWallet,        // L10 creation progress / phrase display
    CreateConfirm,       // L10 confirm-words quiz (3 positions)
    Replace,             // L10
    Conflict,            // L10
    Unlock,              // L11
    PasscodeCreate,      // L11
    PasscodeChange,      // L11
    KeyProtection,       // L11
    Currency,            // L12
    TonConnect,          // L14 connect box
    TonConnectApps,      // L14 connected apps
    TonConnectRequest,   // L14 request box
    HowItWorks,          // L13
    FirstGrams,          // L13
    Busy,                // L15
    KeyChanged,          // L15
};

enum class TonNameState { Idle, Resolving, Resolved, NotFound, Error };
enum class VaultKind { Unknown, Passcode, Open, Hardware };
enum class GiftMoveState { None, Shortfall, Refused, Blocked, Pending };

// Wallet-creation flow state (wallet tail C). PhraseReady means the
// secret phrase arrived and is shown; Confirming is the 3-word quiz;
// Done only after the quiz passes (or, in mock, after the labelled
// mock quiz). Failed carries createError.
enum class WalletCreateState {
    Idle,
    Creating,        // createUserTonWallet sent / provisioning
    FetchingPhrase,  // getTonWalletSecretPhrase sent / needs password
    PhraseReady,     // phrase on screen, not yet confirmed
    Confirming,      // answering the 3-word quiz
    Done,
    Failed,
};

struct RecentRecipient {
    std::string name;
    std::string address;
    std::string tonName;  // "" when none
};

struct ConnectedApp {
    std::string name;
    std::string domain;
    std::string since;
};

struct WalletUiState {
    bool panelOpen = false;
    WalletScreen screen = WalletScreen::None;
    // Live snapshot from the data layer (mock-seeded when mock).
    wallet::WalletState data;
    bool hasData = false;  // false until seeded / loaded
    // Session preference (wallet.md L12: choice persists as a session
    // preference). In-memory for this build; the settings-store write
    // is coordinator follow-up — see the report.
    std::string currency = "USD";
    std::string toast;
    // Panel.
    int panelTab = 0;  // 0 Transactions, 1 Collectibles
    bool panelMenuOpen = false;
    bool protectRowDismissed = false;
    int selectedTx = -1;
    bool txOpenedFromOutside = false;
    int selectedCollectible = -1;
    bool showInGifts = false;
    GiftMoveState giftMoveState = GiftMoveState::None;
    // Send flow.
    char recipientSearch[128] = "";
    TonNameState tonNameState = TonNameState::Idle;
    std::string recipientName;
    std::string recipientAddress;
    std::string recipientTonName;
    char amountTonBuf[64] = "";
    char amountFiatBuf[64] = "";
    bool amountInFiat = false;
    int64_t amountNano = 0;
    int64_t feeNano = -1;  // -1 = fee quote unavailable
    std::string amountError;
    char commentBuf[kWalletCommentMaxChars + 1] = "";
    bool commentEncrypted = false;
    bool feeChanged = false;  // re-confirmation required (L5)
    int64_t confirmedFeeNano = -1;
    SendOutcome sendOutcome = SendOutcome::None;
    std::string sendMessage;  // honest outcome text (refusal, pending)
    std::vector<RecentRecipient> recentRecipients;
    // Live send wiring (wallet.md §7 item 8 — journal + reconcile).
    int64_t recipientUserId = 0;  // 0 = unknown (address-only send)
    int32_t lastSendingId = 0;    // sending_id counter (per transfer)
    int64_t sendExtra = 0;        // @extra of the in-flight transfer
    int64_t txExtra = 0;          // @extra of the in-flight move tx
    std::string sendMsgHash;      // base64 msg_hash from the result
    std::string sendTxId;         // transaction id once confirmed
    wallet::GaslessTerms gaslessTerms;  // from updateTonWalletGasless...
    bool hasGaslessTerms = false;
    int32_t gaslessResetDate = 0;  // unix time the free quota resets
    std::vector<PendingSend> pendingSends;  // journal, newest last
    // Journal persistence (src/wallet/journal.h). journalPath is set
    // by the coordinator in live mode to the active account's
    // <dataDir>/wallet-journal.json; empty = in-memory only (mock
    // mode, tests). journalLoaded latches the one panel-load read;
    // journalError carries an honest note when the file was corrupt
    // or a save failed ("" when neither happened).
    std::string journalPath;
    bool journalLoaded = false;
    std::string journalError;
    // Live fee quote (toncenter emulateTrace over the unsigned BOC,
    // see requestFeeQuote). feeFromLiveQuote labels the source on
    // screen; feeQuoteKey identifies the (recipient, amount, comment,
    // seqno) a quote was already attempted for, so the confirm box
    // asks once per distinct send instead of every frame.
    bool feeFromLiveQuote = false;
    bool feeFetching = false;
    int64_t feeExtra = 0;  // @extra of the in-flight quote request
    std::string feeError;  // last quote failure, "" when none
    std::string feeQuoteKey;
    TonWalletSubmitFn submitTransfer;       // live hook, null in mock
    TonWalletTxSubmitFn submitTransaction;  // live hook, null in mock
    TonCenterRequestFn requestTonCenter;    // live hook, null in mock
    // History + collectibles paging (getTonWalletTransactions /
    // getTonWalletNfts). nextOffset "" = no more pages. Loaded flips
    // true on the first successful page; errors are shown on the
    // panel, never silently swallowed.
    TonWalletHistoryFn requestHistory;  // live hook, null in mock
    TonWalletNftsFn requestNfts;        // live hook, null in mock
    int64_t historyExtra = 0;  // @extra of the in-flight history page
    int64_t nftsExtra = 0;     // @extra of the in-flight NFT page
    bool historyLoading = false;
    bool nftsLoading = false;
    bool historyLoaded = false;
    bool nftsLoaded = false;
    bool historyAppend = false;  // in-flight page is a load-more page
    bool nftsAppend = false;
    std::string historyNextOffset;
    std::string nftsNextOffset;
    std::string historyError;
    std::string nftsError;
    TonWalletCreateFn createWallet;         // live hook, null in mock
    TonWalletSecretPhraseFn requestSecretPhrase;  // live, null in mock
    // NFT image downloads + pending-tx polling (wallet tail worker
    // C). Hooks are live-only (null in mock/tests); nftImages is
    // keyed by file id, txPolls by journal operation id.
    TonWalletPollFn requestTxByMsgHash;     // live hook, null in mock
    WalletDownloadFileFn downloadWalletFile;  // live, null in mock
    WalletTextureFn textureForPath;  // main thumbnailTexture cache
    std::vector<NftImageDownload> nftImages;
    std::vector<TxPoll> txPolls;
    int64_t txPollNowMs = 0;  // last pollPendingTransactions clock
    cui_texture mockNftTexture = 0;  // generated mock placeholder
    // Wallet sequence number (replay protection): the v4R2 contract
    // accepts exactly the current seqno and increments it on
    // execution, so a send must be built with a freshly fetched one.
    // Fetched via toncenter getWalletInformation before a send
    // (docs.ton.org: "Call this before sending any transaction to
    // get the current seqno"); -1 / !known = not fetched yet. A seqno
    // is single-use: it is invalidated after every submit (the
    // in-flight message may consume it) and re-fetched for the next
    // send, so a stale value can never be reused. chainWalletId is
    // the wallet_id from the same response (default 698983191, the
    // v4R2 default) — the contract checks it.
    int32_t walletSeqno = -1;
    bool walletSeqnoKnown = false;
    bool walletSeqnoFetching = false;
    int64_t seqnoExtra = 0;  // @extra of the in-flight seqno request
    std::string seqnoError;  // last fetch failure, "" when none
    int32_t chainWalletId = 698983191;
    // Collectible transfer (NFT transfer to another address; same
    // build -> sign -> submit -> journal path as the gift move).
    char collectibleRecipient[128] = "";
    std::string collectibleTransferError;
    GiftMoveState collectibleTransferState = GiftMoveState::None;
    // True while state.txExtra is a collectible transfer (vs a gift
    // move) so the response routing words the outcome correctly.
    bool txIsCollectibleTransfer = false;
    // Staking.
    char stakeAmountBuf[64] = "";
    std::string stakeError;
    int64_t stakedNano = 0;  // mock staked amount
    bool stakePending = false;
    bool stakePendingStale = false;
    // Phrase / backup / import / replace / conflict.
    bool phraseWarningAccepted = false;
    std::array<char[32], 24> phraseWords{};
    int quizIndices[3] = {2, 6, 14};  // 0-based word positions asked
    char quizAnswers[3][32] = {};
    std::string quizError;
    bool backupEnabled = false;
    bool canEnableBackup = false;  // tonWalletState.can_enable_backup
    bool canExportPhrase = false;  // tonWalletState.can_export_phrase
    char importBuf[1024] = "";
    // Optional TON phrase password (import). Wiped after every
    // import attempt; the accepted password is held only in
    // phrasePassword (SecureBytes, session memory, wiped on close).
    char importPasswordBuf[128] = "";
    wallet::SecureBytes phrasePassword;
    bool phraseHasPassword = false;
    std::string importError;
    bool importWellFormed = false;
    // Wallet creation (wallet tail C). createPhraseWords holds the
    // fetched phrase until the quiz passes, then it moves into
    // phraseWords (session signing) and this copy is wiped. In mock
    // mode it holds the demo words, labelled mock, and is never
    // copied into phraseWords as a signing phrase.
    WalletCreateState createState = WalletCreateState::Idle;
    bool createMock = false;
    int64_t createExtra = 0;   // @extra of createUserTonWallet
    int64_t phraseExtra = 0;   // @extra of getTonWalletSecretPhrase
    std::string createError;
    std::string createdAddress;
    bool createNeedsCloudPassword = false;
    char createCloudPasswordBuf[128] = "";
    std::array<char[32], 24> createPhraseWords{};
    int createConfirmIndices[3] = {0, 0, 0};
    char createConfirmAnswers[3][32] = {};
    std::string createConfirmError;
    std::vector<std::string> parkedWallets;
    int selectedParked = -1;
    // Unlock / key protection.
    VaultKind vaultKind = VaultKind::Passcode;
    bool vaultUnlocked = false;
    bool vaultLocked = false;  // locked-vault state (L11)
    bool unlockReturnToSend = false;  // unlock was entered from Send
    char passcodeBuf[64] = "";
    char passcodeConfirmBuf[64] = "";
    std::string passcodeError;
    int passcodeAttempts = 0;
    bool forgotConfirm = false;
    int keyProtectionMode = 0;  // 0 passcode, 1 hardware
    bool hardwareAvailable = false;  // no OS provider on this Linux build
    // Currency chooser.
    char currencySearch[64] = "";
    int currencySelected = 0;
    // TON Connect.
    std::string connectAppName;
    std::string connectDomain;
    std::vector<std::string> connectPermissions;
    std::vector<ConnectedApp> connectedApps;
    TonConnectPhase requestPhase = TonConnectPhase::Loading;
    int64_t requestAmountNano = 0;
    int64_t requestFeeNano = -1;
    bool requestEmulationOk = false;
    bool requestBlindSigning = false;
    bool requestSignBinary = false;  // text vs binary sign-data view
    std::string requestSignData;
    std::string requestMessage;  // outcome text (refusal, decline)
    int disconnectIndex = -1;    // app awaiting disconnect confirm
    // Receive box QR cache (caller-owned, kit::QrCache).
    kit::QrCache qrCache;
    // Busy box.
    bool busyDismissed = false;
};

// ---------------------------------------------------------------- entry points
// Seeds mock data (wallet::mockWalletState + recent recipients,
// connected apps, parked wallets, demo staking). Labelled mock.
void seedMockWallet(WalletUiState &state);
void openWalletPanel(WalletUiState &state, bool mock);
void openWalletReceive(WalletUiState &state, bool mock);
void openWalletSend(WalletUiState &state, bool mock,
                    const std::string &recipientAddress = "",
                    int64_t amountNano = 0);
void openWalletSendToUser(WalletUiState &state, bool mock,
                          const std::string &userName,
                          const std::string &address);
void openWalletTxDetails(WalletUiState &state, bool mock, int txIndex);
void openWalletCollectible(WalletUiState &state, bool mock, int index);
void openWalletStaking(WalletUiState &state, bool mock);
void openWalletKeys(WalletUiState &state, bool mock);  // backup hub (L10)
void openWalletCurrency(WalletUiState &state, bool mock);
void openWalletTonConnect(WalletUiState &state, bool mock,
                          const std::string &appName,
                          const std::string &domain);
void openWalletTonConnectApps(WalletUiState &state, bool mock);
void openWalletTonConnectRequest(WalletUiState &state, bool mock);
void openWalletUnlock(WalletUiState &state, bool mock);
void openWalletHowItWorks(WalletUiState &state, bool mock);
void openWalletFirstGrams(WalletUiState &state, bool mock);
void openWalletImport(WalletUiState &state, bool mock);
void openWalletCreate(WalletUiState &state, bool mock);
void openWalletConflict(WalletUiState &state, bool mock);
void closeWallet(WalletUiState &state);

// TELIM_DEBUG_WALLET trigger (coordinator wires
// getenv("TELIM_DEBUG_WALLET") to this in main.cpp). Values:
//   "1" | "panel"        wallet panel (mock-seeded)
//   "receive"            receive box
//   "send"               send recipient picker
//   "send-confirm"       send box prefilled with a mock send
//   "send-submitted"     panel showing a submitted transfer (tx id)
//   "send-pending"       panel showing a pending transfer (msg hash)
//   "tx"                 transaction details (first history row)
//   "collectibles"       panel on the Collectibles tab
//   "collectible"        collectible preview (first item, mock image)
//   "collectible-no-image" collectible preview (no-image item)
//   "staking"            staking intro
//   "phrase"             phrase warning box
//   "backup"             backup hub
//   "import"             import box
//   "no-wallet"          panel in the Missing (no-wallet) state
//   "create"             wallet creation screen (mock simulation)
//   "create-phrase"      mock creation phrase display
//   "collectible-transfer" collectible transfer box (first item)
//   "replace"            replace box
//   "conflict"           conflict box
//   "unlock"             vault unlock box
//   "passcode"           passcode create box
//   "protection"         key-protection box
//   "currency"           currency chooser
//   "connect"            TON Connect connect box (mock dApp)
//   "apps"               connected-apps box
//   "request"            TON Connect request box (Confirm phase)
//   "how"                How-it-works box
//   "firstgrams"         first-grams box
//   "busy"               busy box
// Unknown values open the panel.
void openWalletDebug(WalletUiState &state, const char *value);

// Settings TON screen bridge: settings.cpp calls this when the user
// taps "Open wallet"; drawWalletDialogs() consumes the request and
// opens the panel. Lets settings.cpp stay decoupled from the wallet
// state object (it cannot own one — see settings.cpp).
void requestOpenWalletPanel();

// Per-frame draw. No-op while the wallet is closed. Returns true while
// any wallet screen is open. `mock` = mock data (no live requests).
// Consumes a pending requestOpenWalletPanel() request.
bool drawWalletDialogs(cui_ctx *ui, WalletUiState &state, bool mock);

// Runs one send attempt: confirm gate (fee must be confirmed, amount
// >= 0.1 TON, vault unlocked) -> build unsigned transfer (Worker A,
// src/wallet/boc_build.h) -> sign with `signer` (Worker B's
// WalletSigner in live mode) -> submit through state.submitTransfer.
// Sets state.sendOutcome / state.sendMessage and journals the send.
// Never marks a refused or unknown send as sent; never submits
// without the explicit confirm step (the confirm box is the only
// caller, and the fee gate re-checks here).
SendOutcome submitSend(WalletUiState &state, wallet::ISigner &signer);
// Signs already-built BOCs and submits them through
// state.submitTransfer. The sign -> submit -> journal path, factored
// out so tests can exercise it with a fake signer without the
// transfer builder. `regularBocBase64` / `gaslessBocBase64` are the
// unsigned BOCs; "" gasless means regular-only.
SendOutcome submitSignedTransfer(WalletUiState &state,
                                 wallet::ISigner &signer,
                                 const std::string &regularBocBase64,
                                 const std::string &gaslessBocBase64);
// Collectible "Move to My Gifts": same build -> sign -> submit path,
// but through state.submitTransaction (sendTonWalletTransaction — the
// generic signed-transaction call, no chat message). Sets
// state.giftMoveState (Pending on submit, Refused on any failure)
// and journals the operation like a send.
void submitCollectibleMove(WalletUiState &state, wallet::ISigner &signer);
// Collectible "Transfer collectible": the same TEP-62 NFT transfer
// (buildNftTransferBoc) with the entered recipient as new owner,
// signed by `signer` (the real WalletSigner in live mode) and
// submitted through state.submitTransaction. Sets
// state.collectibleTransferState / collectibleTransferError and
// journals the operation; Pending until the result confirms.
void submitCollectibleTransfer(WalletUiState &state,
                               wallet::ISigner &signer);
// Same refusal path for a TON Connect request confirmation.
SendOutcome submitTonConnectRequest(WalletUiState &state,
                                    wallet::ISigner &signer);

// Wallet sequence number (toncenter getWalletInformation, see the
// state fields above): requests a fresh seqno through
// state.requestTonCenter and returns false + state.seqnoError when
// no live transport is wired or the request could not be started.
// The response is matched by @extra in applyTonWalletResponse.
bool requestWalletSeqno(WalletUiState &state);
// Loads the persisted send journal (once) into state.pendingSends:
// resolved entries are pruned, pending/unknown entries are kept and
// mirrored into the history list as Pending rows, and lastSendingId
// is advanced past every loaded operation id so ids are never reused
// after a restart. No-op when journalPath is empty. A corrupt file
// yields an empty journal plus state.journalError — never a crash.
// Called on panel open in live mode.
void loadWalletJournal(WalletUiState &state);
// Writes state.pendingSends to journalPath atomically. No-op (true)
// when journalPath is empty; false + state.journalError on failure.
// Called after every journal mutation in the send flow.
bool persistWalletJournal(WalletUiState &state);
// Live fee quote: builds the UNSIGNED transfer BOC for the current
// send (zero signature placeholder — it can never be broadcast or
// executed, the same safety pattern as the reference's broken-
// signature rotation quote, gram.md §7 item 2) and asks toncenter to
// emulate it via state.requestTonCenter (POST
// /api/emulate/v1/emulateTrace, ignore_chksig). The response is
// matched by @extra in applyTonWalletResponse and parsed by
// parseFeeQuoteResponse; success sets feeNano + feeFromLiveQuote,
// failure leaves feeNano at -1 ("fee unavailable") and never blocks
// the send. Needs a known seqno (the BOC embeds it); returns false
// without sending when the seqno, transport or BOC is unavailable,
// or when this exact send was already quoted/attempted.
bool requestFeeQuote(WalletUiState &state);
// Pure parser for the emulateTrace response body: the root
// transaction's total_fees (wallet::ParseEmulatedTrace — not aborted,
// compute exit 0/1, action result 0). False + errorOut on an API
// error body or any failed-emulation shape; feeNanoOut untouched
// then. The emulated account is not identity-checked here: toncenter
// returns it unnormalised (raw form) while the wallet address is the
// user-friendly form, and no verified normalisation exists in this
// build — the BOC we sent names our own wallet as its source, so a
// successful emulation is already bound to this send.
bool parseFeeQuoteResponse(const std::string &text, int64_t &feeNanoOut,
                           std::string &errorOut);
// Pure parser for the getWalletInformation response body (the
// toncenter v2 JSON: {"ok":true,"result":{"wallet":true,
// "wallet_type":"wallet v4 r2","seqno":N,"wallet_id":M,...}}).
// Returns false + errorOut when the body is not a usable wallet
// response (not ok, not a wallet, no/invalid seqno, or a non-v4
// wallet type — the send builder only speaks v4R2). walletIdOut is
// the response wallet_id, or the v4R2 default 698983191 when the
// response carries none.
bool parseWalletSeqnoResponse(const std::string &text, int32_t &seqnoOut,
                              int32_t &walletIdOut, std::string &errorOut);
// Pure query builder for the same request: "address=<url-encoded>".
std::string buildWalletInfoQuery(const std::string &address);
// Stores validated import words into state.phraseWords (session
// memory only — never persisted) so the send flow can load signing
// keys from them. The phrase must pass full TON validation
// (wallet::validateMnemonic) with `password` ("" for a passless
// phrase); a password-protected phrase imported without its
// password, or with a wrong one, is refused with a specific error.
// The accepted password is kept only in state.phrasePassword
// (SecureBytes); state.importPasswordBuf is wiped either way.
// Returns false + errorOut when the words are not well-formed, are
// the public demo phrase (test words that can never hold funds), or
// fail seed/password validation.
bool applyImportWords(WalletUiState &state,
                      const std::vector<std::string> &words,
                      const std::string &password,
                      std::string &errorOut);
bool applyImportWords(WalletUiState &state,
                      const std::vector<std::string> &words,
                      std::string &errorOut);

// ---------------------------------------------------------------- creation
// Starts wallet creation. Live mode calls state.createWallet
// (createUserTonWallet for the current user) and enters Creating;
// the phrase is fetched automatically once updateTonWalletState
// reports a ready wallet with can_export_phrase, or manually via
// requestCreatedPhrase. Mock mode only arms the simulation
// (Creating + createMock); completeMockWalletCreation finishes it
// with the labelled demo phrase. Returns false + createError when
// no live hook is wired or the request could not start.
bool startWalletCreation(WalletUiState &state, bool mock);
// Mock only: completes the simulated creation with the demo phrase
// (labelled mock wherever shown; never a signing phrase).
void completeMockWalletCreation(WalletUiState &state);
// Requests the created wallet's secret phrase
// (getTonWalletSecretPhrase). Pass "" first; pass the cloud
// password only after createNeedsCloudPassword. The password is
// used for this request only and never stored.
bool requestCreatedPhrase(WalletUiState &state,
                          const std::string &password);
// Picks 3 distinct confirm-word positions (0-based, sorted) from a
// seed — pure and testable; the UI seeds it from random_device.
std::array<int, 3> pickConfirmIndices(uint32_t seed);
// True when every answer matches the word at its position
// (case-insensitive, surrounding whitespace ignored).
bool checkConfirmAnswers(
    const std::array<char[32], 24> &words,
    const std::array<int, 3> &indices,
    const std::array<std::string, 3> &answers);
// Moves from PhraseReady to the confirm quiz (fresh indices).
void beginCreateConfirm(WalletUiState &state, uint32_t seed);
// Checks the quiz answers in state; on success finishes creation
// (phrase into session signing memory unless mock, fetched copy
// wiped, Done). On failure stays Confirming with createConfirmError.
bool finishCreateConfirm(WalletUiState &state);
// Wipes all session phrase material (imported/created words,
// phrase password, password input buffers, quiz answers). Called
// by closeWallet: signing is enabled until the wallet closes.
void wipeSessionPhrase(WalletUiState &state);

#if __has_include("wallet/boc_build.h") && \
    __has_include("wallet/signer.h") && \
    __has_include("wallet/wallet_signer.h")
// Loads the real signer from the recovery phrase imported into this
// session (state.phraseWords, via wallet::loadSignerKeys). Returns
// nullopt + errorOut when no usable phrase is loaded (absent phrase,
// demo phrase, or a phrase that fails TON validation) — the send
// then refuses and submits nothing.
std::optional<wallet::WalletSigner> loadStateSigner(
    WalletUiState &state, std::string &errorOut);
#endif

// Issues a history / collectibles page request through the live
// hooks. loadMore=false (re)loads the first page (panel open /
// refresh); loadMore=true pages with the stored next_offset and is
// a no-op when there is no next page. Returns false + state error
// when no live transport is wired or a page is already in flight.
bool requestWalletHistory(WalletUiState &state, bool loadMore = false);
bool requestWalletNfts(WalletUiState &state, bool loadMore = false);

// ---------------------------------------------------------------- NFT images
// Ensures the collectible's image is on its way: detail=true picks
// the tonNft image file (thumbnail as fallback), detail=false the
// thumbnail (image as fallback). Issues downloadFile once per file
// id (rows priority 8, detail 16) when live; mock mode and a missing
// hook issue nothing and report NotRequested/NoImage honestly. A
// file already downloaded (local path mapped from tonNfts) reports
// Ready without a request. Safe to call every frame.
NftImagePhase ensureCollectibleImage(WalletUiState &state,
                                     const wallet::Collectible &c,
                                     bool detail, bool mock);
// Manual retry after a failure; false when the retry bound is spent
// or there is nothing to retry. The only path that re-issues a
// failed download — ensureCollectibleImage never loops on failure.
bool retryCollectibleImage(WalletUiState &state,
                           const wallet::Collectible &c, bool detail);
// Renderable local path for the collectible ("" unless Ready).
std::string collectibleImagePath(const WalletUiState &state,
                                 const wallet::Collectible &c,
                                 bool detail);
// Tracked download for a file id, or nullptr. (Tests / panel notes.)
const NftImageDownload *nftImageDownload(const WalletUiState &state,
                                         int32_t fileId);
// Routes an updateFile frame (td_api.tl:12078) or a downloadFile
// `file` response into state.nftImages + the matching collectibles'
// local paths. Returns true when the file id is tracked. Callers
// must NOT consume updateFile on true — the Session's file-progress
// mirror still needs it (applyTonWalletUpdate returns false for it).
bool applyWalletFileUpdate(WalletUiState &state, const Json &frame);

// ---------------------------------------------------------------- tx polling
// Backoff after `attempts` unfinalized polls (pure; attempts>=1).
int64_t txPollDelayMs(int attempts);
// Issues due msg_hash polls for unresolved journal entries. Called
// on panel open and per frame while the panel is open (live only);
// a closed panel polls nothing. nowMs is a steady-clock millisecond
// reading (injected for tests). Returns polls issued. Entries with
// no msg_hash (submit result not back yet) and resolved entries are
// never polled; exhausted entries wait for retryTxPoll.
int pollPendingTransactions(WalletUiState &state, int64_t nowMs);
// Manual retry: clears the exhausted bound for one entry and makes
// it due immediately. False when no such poll exists.
bool retryTxPoll(WalletUiState &state, const std::string &operationId);
// Tracked poll for an operation id, or nullptr. (Tests / panel.)
const TxPoll *txPollFor(const WalletUiState &state,
                        const std::string &operationId);

// TDLib routing (called from main.cpp's update pump, same pattern as
// calls::applyUpdateCall). Returns true when the frame was consumed.
// applyTonWalletUpdate: updateTonWalletState (address / balance /
// backup state into state.data) and
// updateTonWalletGaslessTransfersInfo (relayer / remaining free
// transfers / reset date into state.gaslessTerms).
// applyTonWalletResponse: TonWalletTransferResult / error frames
// matched by @extra against state.sendExtra (user send) or
// state.txExtra (collectible move) — reconciles the journal entry
// and sets the tx hash + outcome (Submitted only when the
// transaction object is present; null transaction stays Pending).
// Also tonWalletTransactions / tonNfts pages matched against
// state.historyExtra / state.nftsExtra, mapped into state.data
// (first page replaces, load-more appends deduped).
// state.txExtra (collectible move/transfer) — reconciles the
// journal entry and sets the tx hash + outcome (Submitted only
// when the transaction object is present; null transaction stays
// Pending). Also consumes the creation responses matched by
// state.createExtra (userTonWalletAddress) and state.phraseExtra
// (tonWalletSecretPhrase / PASSWORD_MISSING error).
bool applyTonWalletUpdate(WalletUiState &state, const Json &frame);
bool applyTonWalletResponse(WalletUiState &state, const Json &frame);

}  // namespace telim::walletui
