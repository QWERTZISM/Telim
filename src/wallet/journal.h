// Telim wallet — persistent send journal.
//
// A send whose signed message was submitted but whose outcome is
// unknown must survive a restart and keep showing as pending, never
// as sent or failed (wallet.md §4 / §7 item 8, SendError::
// SubmissionUnknown). This module persists the journal entries the UI
// keeps in memory (walletui::PendingSend, mirrored here so the data
// layer does not depend on the UI) as one JSON file in the wallet
// data dir, written atomically (tmp file + rename in the same
// directory) so a crash mid-write can never leave a torn journal.
//
// NO SECRETS, by design: JournalEntry has no field that could hold a
// recovery phrase, a private key, a password or a signed BOC, and the
// serializer writes a fixed whitelist of fields. The comment text is
// deliberately not journalled either — only what reconciliation and
// the pending row need: operation id, recipient, amount, gasless
// flag, msg hash, tx id, resolved flag, creation time.
//
// Error model: loading a missing file is an empty journal; loading a
// corrupt file is an empty journal plus a Corrupt status the caller
// can surface honestly — never a crash, never a partial entry list
// presented as complete. Saving returns false on any I/O failure and
// leaves the previous file untouched.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace telim::wallet {

// One journalled send. Mirrors walletui::PendingSend field for field.
struct JournalEntry {
    std::string operationId;       // "op-<sendingId>"
    std::string recipientAddress;  // public address, not a secret
    int64_t amountNano = 0;
    bool gasless = false;
    std::string msgHashBase64;  // from TonWalletTransferResult
    std::string txId;           // filled when the transaction confirms
    bool resolved = false;      // true once the transaction confirms
    int64_t createdUnix = 0;    // seconds; 0 = unknown (old entries)
};

// Upper bound kept on disk / after reconcile (newest entries win).
inline constexpr size_t kJournalMaxEntries = 200;

// Default journal path: <dataDir>/wallet-journal.json. With an empty
// dataDir this follows the app's data-dir pattern (tdlib_client.cpp
// defaultDataDir): $TELIM_DATA_DIR, else ~/.local/share/telim/tdlib.
// The coordinator passes the active account's own data dir so each
// account's journal stays with that account.
[[nodiscard]] std::string defaultJournalPath(
    const std::string &dataDir = "");

// Serializes to the on-disk JSON shape:
// {"version":1,"entries":[{...whitelisted fields...}, ...]}
[[nodiscard]] std::string serializeJournal(
    const std::vector<JournalEntry> &entries);

// Parses the on-disk shape. False (entriesOut cleared) on anything
// malformed: not JSON, wrong version, entries not an array, or an
// entry with a missing/ill-typed required field. Unknown fields are
// ignored on read and dropped on the next write (whitelist above).
bool parseJournal(const std::string &text,
                  std::vector<JournalEntry> &entriesOut);

enum class JournalLoadStatus { Loaded, Missing, Corrupt };

// Loads the journal file. Missing and Corrupt both yield an empty
// entry list; the status distinguishes "first run" from "the file
// was there but unreadable" so the UI can say so honestly.
JournalLoadStatus loadJournalFile(const std::string &path,
                                  std::vector<JournalEntry> &entriesOut);

// Atomically replaces the journal file (tmp + fsync + rename, mode
// 0600, parent directories created). False on failure; the previous
// file, if any, is left as it was.
bool saveJournalFile(const std::string &path,
                     const std::vector<JournalEntry> &entries);

// Reconciles a loaded journal for display: resolved entries are
// pruned (a confirmed transaction is history's job to show, from
// TDLib), pending/unknown entries are kept in order, duplicate
// operation ids collapse to the newest copy, and the result is
// capped at kJournalMaxEntries newest entries.
[[nodiscard]] std::vector<JournalEntry> reconcileJournal(
    const std::vector<JournalEntry> &entries);

}  // namespace telim::wallet
