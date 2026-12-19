// Telim — localisation: keyed string table, language packs, plural
// rules, text direction and locale formatting (batch 11).
//
// Behaviour reference: tdesktop's lang/ module and Telegram's cloud
// language packs (getLanguagePackStrings & co. in td_api.tl). tdesktop
// is GPLv3 and is a behaviour reference only; nothing is copied. Keys
// follow the tdesktop-style names ("lng_…") where Telim knows the
// cloud key, so a pack for the "tdesktop" localization target fills
// them directly; Telim-only strings use "telim_…" keys and always fall
// back to the built-in English.
//
// Everything here is pure logic (no CUI), so it is unit tested
// (tests/test_localisation.cpp). The process-wide current pack is a
// singleton: tr() is called from every screen, and switching language
// swaps the pack between frames, which re-renders every string live.

#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <map>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "json.h"

namespace telim::i18n {

// ---------------------------------------------------------------- plurals
// CLDR plural categories.
enum class Plural { Zero = 0, One, Two, Few, Many, Other };
// The category of `n` in `lang` (CLDR cardinal rules for integers).
// Covers en/de/es/it/nl/pt/… (one/other), fr (0 and 1 are one),
// fa/hi (0 and 1 are one), ru/uk/be (one/few/many), pl, cs/sk,
// ar (zero/one/two/few/many/other), he (one/two/other),
// ja/ko/zh/tr/id/vi… (other only). Unknown codes use English.
Plural pluralCategory(const std::string &lang, int64_t n);
const char *pluralSuffix(Plural p);  // "zero" … "other"

// ---------------------------------------------------------------- packs
// One language pack: plain strings and pluralized strings by key.
struct Pack {
    std::string id;          // language pack id ("en", "fa", "ru", "fa-raw"…)
    std::string baseId;      // base pack for a custom / beta pack ("" = none)
    std::string pluralCode;  // CLDR code for plural rules ("" = id)
    std::string name;        // English name
    std::string nativeName;  // name in the language itself
    bool rtl = false;
    std::unordered_map<std::string, std::string> strings;
    std::unordered_map<std::string, std::array<std::string, 6>> plurals;
    bool empty() const { return strings.empty() && plurals.empty(); }
};

// Built-in English (every key Telim uses has an English value here).
const Pack &englishPack();
// Bundled sample packs used in mock mode (and as a first paint before
// the cloud pack arrives): "fa" and "ru". nullptr for other ids.
const Pack *bundledPack(const std::string &id);

// The current pack (English when none was set).
const Pack &current();
void setCurrent(Pack pack);
void resetToEnglish();
// Mutable access for live updates (updateLanguagePackStrings).
Pack &currentMutable();
// Bumped every time the current pack changes (caches key on it).
uint64_t revision();

// Is a language written right to left (fa, ar, he, ur, ps, ckb, yi, dv,
// and their -raw / -beta variants)?
bool isRtlLanguage(const std::string &code);
// The current UI is right to left.
bool rtl();
// Base language code of a pack id: "fa-raw" -> "fa", "pt-br" -> "pt".
std::string baseCode(const std::string &id);

// ---------------------------------------------------------------- lookup
using Args = std::initializer_list<std::pair<const char *, std::string>>;
// The string for `key` in the current pack, else built-in English,
// else the key itself (so a missing key is visible, never blank).
// The pointer stays valid until the current pack changes.
const char *trc(const char *key);
std::string tr(const char *key);
// With {placeholders}: tr("lng_x", {{"name", "Ann"}}).
std::string tr(const char *key, Args args);
// Plural: picks the category of `count` for the current language and
// fills {count} (with localized digits) plus any other placeholders.
std::string trn(const char *key, int64_t count, Args args = {});
// Lookup against an explicit pack (tests and the language screen).
std::string lookup(const Pack &pack, const std::string &key);
std::string lookupPlural(const Pack &pack, const std::string &key, int64_t count);
// Replace {name} placeholders (unknown placeholders are left as is).
std::string fill(const std::string &pattern, Args args);
std::string fill(const std::string &pattern,
                 const std::vector<std::pair<std::string, std::string>> &args);

// ---------------------------------------------------------------- direction
enum class Direction { Neutral, Ltr, Rtl };
// Unicode bidi class of the first strong character (L vs R/AL);
// digits, punctuation, spaces, emoji and symbols are not strong.
Direction detectDirection(const std::string &utf8);
// Strong-character class of one code point.
Direction charDirection(uint32_t cp);
// Resolve a message direction: the first strong character, falling
// back to `fallback` (the UI direction) for neutral text.
bool isRtlText(const std::string &utf8, bool fallback);

// ---------------------------------------------------------------- formatting
// Locale options (live in the settings store; mirrored here).
void setPersianDigits(bool on);  // use ۰۱۲ for fa (default off)
bool persianDigits();
// ASCII digits -> the locale's digits (Persian when enabled for fa,
// unchanged otherwise). `lang` "" = current.
std::string localizeDigits(const std::string &s, const std::string &lang = "");
// 1234567 -> "1,234,567" (en) / "1 234 567" (ru, narrow nbsp) /
// "1٬234٬567" (fa) with localized digits.
std::string formatNumber(int64_t n, const std::string &lang = "");
// Compact counts for badges: 999, 1.2K, 12K, 1.5M.
std::string formatCompact(int64_t n, const std::string &lang = "");
// Clock time "14:05" (localized digits).
std::string formatTime(int64_t unixSeconds);
// Month / weekday names from the current pack (1-based month, weekday
// 0 = Monday).
std::string monthName(int month);
std::string monthShort(int month);
std::string weekdayName(int weekday);
std::string weekdayShort(int weekday);
// "December 8" / "December 8, 2025" (other year).
std::string formatDate(int64_t unixSeconds, int64_t nowUnix);
// Chat-list date column: time today, weekday this week, else d.m.yy.
std::string formatListDate(int64_t unixSeconds, int64_t nowUnix);
// History day pill: "Today", "Yesterday", "Monday", "December 8".
std::string formatDayPill(int64_t unixSeconds, int64_t nowUnix);
// Relative: "just now", "5 minutes ago", "2 hours ago", "yesterday at
// 14:05", "December 8 at 14:05".
std::string formatRelative(int64_t unixSeconds, int64_t nowUnix);

// ---------------------------------------------------------------- cloud packs
// Telegram's official language list entry (languagePackInfo).
struct LanguageInfo {
    std::string id;
    std::string baseId;
    std::string name;
    std::string nativeName;
    std::string pluralCode;
    bool official = false;
    bool rtl = false;
    bool beta = false;
    bool installed = false;
    int totalCount = 0;
    int translatedCount = 0;
    int localCount = 0;
};

// Request builders (td_api.tl names).
Json makeGetLocalizationTargetInfo(bool onlyLocal);
Json makeGetLanguagePackStrings(const std::string &packId,
                                const std::vector<std::string> &keys = {});
Json makeSetLanguagePackOption(const std::string &packId);
Json makeSynchronizeLanguagePack(const std::string &packId);
Json makeGetLanguagePackInfo(const std::string &packId);

// Parsers.
std::vector<LanguageInfo> parseLocalizationTargetInfo(const Json &obj);
LanguageInfo parseLanguagePackInfo(const Json &obj);
// languagePackStrings -> pack strings (merged into `pack`).
void applyLanguagePackStrings(Pack &pack, const Json &strings);
// updateLanguagePackStrings for `target` ("tdesktop"): applies to
// `pack` when its id matches; returns true when the update was for it.
// An empty strings list means "the pack changed; re-fetch it" and sets
// *needsRefetch.
bool applyUpdateLanguagePackStrings(Pack &pack, const Json &update,
                                    const std::string &target,
                                    bool *needsRefetch);

// Disk cache: a small line format (key, kind, escaped values).
std::string serializePack(const Pack &pack);
bool deserializePack(const std::string &text, Pack &out);
std::string cacheDir();  // ~/.config/telim/langpacks
bool savePackToDisk(const Pack &pack, const std::string &dir = "");
bool loadPackFromDisk(const std::string &id, Pack &out, const std::string &dir = "");

// Static list of Telegram's official interface languages with native
// names, offered in mock mode and as the first paint before the
// server list arrives.
const std::vector<LanguageInfo> &officialLanguages();
// Language list search (name, native name or code; case-folded).
std::vector<const LanguageInfo *> searchLanguages(const std::vector<LanguageInfo> &list,
                                                  const std::string &query);

// ---------------------------------------------------------------- controller
using Sender = std::function<int64_t(const Json &request)>;

struct Controller {
    std::string localizationTarget = "tdesktop";
    std::vector<LanguageInfo> languages;  // server list (or the static one)
    bool listRequested = false;
    bool listLoaded = false;
    int64_t listExtra = 0;
    std::map<int64_t, std::string> pendingStrings;  // extra -> pack id
    std::string switchingTo;  // pack id being fetched ("" = none)
    std::string error;        // last switch error, shown on the screen
    std::string savedId;      // the id the user chose (persisted)
    std::function<void(const std::string &id)> onApplied;  // persist hook
};
Controller &controller();

// Apply a language now: bundled / cached pack first; in live mode also
// fetch the cloud pack (getLanguagePackStrings) and set the
// language_pack_id option. Returns false when the language cannot be
// shown (mock mode without a bundled pack).
bool switchLanguage(Controller &c, const std::string &id, const Sender &send, bool mock);
// Request the server language list once (live mode).
void requestLanguageList(Controller &c, const Sender &send);
// Route TDLib frames: answers to our requests and
// updateLanguagePackStrings. Returns true when the frame was consumed.
bool applyFrame(Controller &c, const Json &frame, const Sender &send);
// Map the pre-batch-11 settings value ("Persian (Farsi)") to a code.
std::string legacyLanguageCode(const std::string &stored);

}  // namespace telim::i18n
