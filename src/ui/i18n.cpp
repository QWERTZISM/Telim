// Telim — localisation (batch 11). See i18n.h.
#include "ui/i18n.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>

namespace telim::i18n {

#include "ui/i18n_en.inc"

namespace {

std::string lowerAscii(std::string s) {
    for (char &c : s)
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    return s;
}

struct Global {
    Pack current;
    bool hasCurrent = false;
    uint64_t revision = 1;
    bool persianDigits = false;
};
Global &g() {
    static Global gl;
    return gl;
}

std::string strField(const Json &j, const char *k) {
    const Json *v = j.find(k);
    return v ? v->asString() : std::string();
}
bool boolField(const Json &j, const char *k) {
    const Json *v = j.find(k);
    return v && v->type == Json::Type::Bool && v->boolean;
}
int64_t intField(const Json &j, const char *k) {
    const Json *v = j.find(k);
    return v ? v->asInt() : 0;
}

// Decode one UTF-8 code point at s[i]; advances i. Invalid bytes are
// decode as U+FFFD (neutral).
uint32_t nextCodePoint(const std::string &s, size_t &i) {
    unsigned char c = (unsigned char)s[i];
    if (c < 0x80) { i++; return c; }
    int n = (c >> 5) == 0x6 ? 1 : (c >> 4) == 0xE ? 2 : (c >> 3) == 0x1E ? 3 : 0;
    if (n == 0 || i + (size_t)n >= s.size()) { i++; return 0xFFFD; }
    uint32_t cp = c & (n == 1 ? 0x1F : n == 2 ? 0x0F : 0x07);
    for (int k = 1; k <= n; k++) {
        unsigned char cc = (unsigned char)s[i + k];
        if ((cc & 0xC0) != 0x80) { i++; return 0xFFFD; }
        cp = (cp << 6) | (cc & 0x3F);
    }
    i += (size_t)n + 1;
    return cp;
}

void appendUtf8(std::string &out, uint32_t cp) {
    if (cp < 0x80) out += (char)cp;
    else if (cp < 0x800) {
        out += (char)(0xC0 | (cp >> 6));
        out += (char)(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += (char)(0xE0 | (cp >> 12));
        out += (char)(0x80 | ((cp >> 6) & 0x3F));
        out += (char)(0x80 | (cp & 0x3F));
    } else {
        out += (char)(0xF0 | (cp >> 18));
        out += (char)(0x80 | ((cp >> 12) & 0x3F));
        out += (char)(0x80 | ((cp >> 6) & 0x3F));
        out += (char)(0x80 | (cp & 0x3F));
    }
}

std::tm localTm(int64_t unixSeconds) {
    std::time_t t = (std::time_t)unixSeconds;
    std::tm tm{};
    localtime_r(&t, &tm);
    return tm;
}

long dayIndex(int64_t unixSeconds) {
    std::tm tm = localTm(unixSeconds);
    tm.tm_hour = 12;
    tm.tm_min = 0;
    tm.tm_sec = 0;
    tm.tm_isdst = -1;
    std::time_t noon = std::mktime(&tm);
    return (long)((noon + 43200) / 86400);
}

std::string currentLang() {
    const Pack &p = current();
    std::string code = p.pluralCode.empty() ? p.id : p.pluralCode;
    return baseCode(code.empty() ? "en" : code);
}

}  // namespace

// ---------------------------------------------------------------- plurals
Plural pluralCategory(const std::string &langIn, int64_t nIn) {
    const std::string lang = baseCode(lowerAscii(langIn));
    const int64_t n = nIn < 0 ? -nIn : nIn;
    const int64_t m10 = n % 10, m100 = n % 100;
    if (lang == "ru" || lang == "uk" || lang == "be") {
        if (m10 == 1 && m100 != 11) return Plural::One;
        if (m10 >= 2 && m10 <= 4 && !(m100 >= 12 && m100 <= 14)) return Plural::Few;
        return Plural::Many;
    }
    if (lang == "pl") {
        if (n == 1) return Plural::One;
        if (m10 >= 2 && m10 <= 4 && !(m100 >= 12 && m100 <= 14)) return Plural::Few;
        return Plural::Many;
    }
    if (lang == "cs" || lang == "sk") {
        if (n == 1) return Plural::One;
        if (n >= 2 && n <= 4) return Plural::Few;
        return Plural::Other;
    }
    if (lang == "ar") {
        if (n == 0) return Plural::Zero;
        if (n == 1) return Plural::One;
        if (n == 2) return Plural::Two;
        if (m100 >= 3 && m100 <= 10) return Plural::Few;
        if (m100 >= 11 && m100 <= 99) return Plural::Many;
        return Plural::Other;
    }
    if (lang == "he" || lang == "iw") {
        if (n == 1) return Plural::One;
        if (n == 2) return Plural::Two;
        return Plural::Other;
    }
    if (lang == "fa" || lang == "hi" || lang == "bn" || lang == "fr" ||
        lang == "pt") {
        return n <= 1 ? Plural::One : Plural::Other;
    }
    if (lang == "ja" || lang == "ko" || lang == "zh" || lang == "id" ||
        lang == "ms" || lang == "vi" || lang == "th")
        return Plural::Other;
    return n == 1 ? Plural::One : Plural::Other;
}

const char *pluralSuffix(Plural p) {
    switch (p) {
        case Plural::Zero: return "zero";
        case Plural::One: return "one";
        case Plural::Two: return "two";
        case Plural::Few: return "few";
        case Plural::Many: return "many";
        case Plural::Other: return "other";
    }
    return "other";
}

// ---------------------------------------------------------------- packs
const Pack &englishPack() {
    static const Pack en = [] {
        Pack p;
        p.id = "en";
        p.pluralCode = "en";
        p.name = "English";
        p.nativeName = "English";
        for (const auto &kv : kEnglish) p.strings[kv[0]] = kv[1];
        for (const auto &pl : kEnglishPlurals) {
            std::array<std::string, 6> f;
            f[(int)Plural::One] = pl[1];
            f[(int)Plural::Other] = pl[2];
            p.plurals[pl[0]] = f;
        }
        return p;
    }();
    return en;
}

const Pack &current() {
    return g().hasCurrent ? g().current : englishPack();
}

Pack &currentMutable() {
    if (!g().hasCurrent) {
        g().current = englishPack();
        g().hasCurrent = true;
    }
    g().revision++;
    return g().current;
}

void setCurrent(Pack pack) {
    if (pack.pluralCode.empty()) pack.pluralCode = baseCode(pack.id);
    if (!pack.rtl) pack.rtl = isRtlLanguage(pack.id);
    g().current = std::move(pack);
    g().hasCurrent = true;
    g().revision++;
}

void resetToEnglish() {
    g().hasCurrent = false;
    g().current = Pack();
    g().revision++;
}

uint64_t revision() { return g().revision; }

std::string baseCode(const std::string &id) {
    std::string s = lowerAscii(id);
    size_t dash = s.find_first_of("-_");
    return dash == std::string::npos ? s : s.substr(0, dash);
}

bool isRtlLanguage(const std::string &code) {
    static const char *const kRtl[] = {"fa", "ar", "he", "iw", "ur", "ps",
                                       "ckb", "yi", "dv", "ug", "sd"};
    const std::string b = baseCode(code);
    for (const char *r : kRtl)
        if (b == r) return true;
    return false;
}

bool rtl() {
    const Pack &p = current();
    return p.rtl || isRtlLanguage(p.id);
}

// ---------------------------------------------------------------- lookup
std::string lookup(const Pack &pack, const std::string &key) {
    auto it = pack.strings.find(key);
    if (it != pack.strings.end() && !it->second.empty()) return it->second;
    const Pack &en = englishPack();
    auto e = en.strings.find(key);
    if (e != en.strings.end()) return e->second;
    return key;
}

std::string lookupPlural(const Pack &pack, const std::string &key, int64_t count) {
    std::string lang = pack.pluralCode.empty() ? baseCode(pack.id) : pack.pluralCode;
    auto it = pack.plurals.find(key);
    if (it != pack.plurals.end()) {
        Plural c = pluralCategory(lang, count);
        const std::string &v = it->second[(int)c];
        if (!v.empty()) return v;
        if (!it->second[(int)Plural::Other].empty()) return it->second[(int)Plural::Other];
    }
    // A pack may carry the tdesktop "key#one" plain form.
    {
        Plural c = pluralCategory(lang, count);
        auto s = pack.strings.find(key + "#" + pluralSuffix(c));
        if (s != pack.strings.end() && !s->second.empty()) return s->second;
        auto o = pack.strings.find(key + "#other");
        if (o != pack.strings.end() && !o->second.empty()) return o->second;
    }
    const Pack &en = englishPack();
    auto e = en.plurals.find(key);
    if (e != en.plurals.end()) {
        Plural c = pluralCategory("en", count);
        return e->second[(int)c].empty() ? e->second[(int)Plural::Other]
                                         : e->second[(int)c];
    }
    return lookup(pack, key);
}

const char *trc(const char *key) {
    const Pack &pack = current();
    auto it = pack.strings.find(key);
    if (it != pack.strings.end() && !it->second.empty()) return it->second.c_str();
    const Pack &en = englishPack();
    auto e = en.strings.find(key);
    if (e != en.strings.end()) return e->second.c_str();
    return key;
}

std::string tr(const char *key) { return trc(key); }

std::string fill(const std::string &pattern,
                 const std::vector<std::pair<std::string, std::string>> &args) {
    std::string out;
    out.reserve(pattern.size() + 16);
    for (size_t i = 0; i < pattern.size();) {
        if (pattern[i] == '{') {
            size_t close = pattern.find('}', i + 1);
            if (close != std::string::npos) {
                std::string name = pattern.substr(i + 1, close - i - 1);
                bool done = false;
                for (const auto &a : args)
                    if (a.first == name) {
                        out += a.second;
                        done = true;
                        break;
                    }
                if (done) {
                    i = close + 1;
                    continue;
                }
            }
        }
        out += pattern[i++];
    }
    return out;
}

std::string fill(const std::string &pattern, Args args) {
    std::vector<std::pair<std::string, std::string>> v;
    for (const auto &a : args) v.emplace_back(a.first, a.second);
    return fill(pattern, v);
}

std::string tr(const char *key, Args args) { return fill(trc(key), args); }

std::string trn(const char *key, int64_t count, Args args) {
    std::string pat = lookupPlural(current(), key, count);
    std::vector<std::pair<std::string, std::string>> v;
    v.emplace_back("count", formatNumber(count));
    for (const auto &a : args) v.emplace_back(a.first, a.second);
    return fill(pat, v);
}

// ---------------------------------------------------------------- direction
Direction charDirection(uint32_t cp) {
    if ((cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z')) return Direction::Ltr;
    if (cp < 0xAA) return Direction::Neutral;
    // Arabic-Indic / extended Arabic-Indic digits and Arabic marks are weak.
    if ((cp >= 0x0660 && cp <= 0x0669) || (cp >= 0x06F0 && cp <= 0x06F9) ||
        (cp >= 0x064B && cp <= 0x065F) || cp == 0x0670 ||
        (cp >= 0x0610 && cp <= 0x061A) || cp == 0x060C || cp == 0x066B ||
        cp == 0x066C || (cp >= 0x06D6 && cp <= 0x06ED && cp != 0x06E5 && cp != 0x06E6) ||
        (cp >= 0x0591 && cp <= 0x05BD))
        return Direction::Neutral;
    if ((cp >= 0x0590 && cp <= 0x08FF) || (cp >= 0xFB1D && cp <= 0xFDFF) ||
        (cp >= 0xFE70 && cp <= 0xFEFF) || (cp >= 0x10800 && cp <= 0x10FFF) ||
        (cp >= 0x1E800 && cp <= 0x1EFFF))
        return Direction::Rtl;
    if (cp == 0xAA || cp == 0xB5 || cp == 0xBA) return Direction::Ltr;
    if (cp >= 0xC0 && cp <= 0x2B8 && cp != 0xD7 && cp != 0xF7) return Direction::Ltr;
    if (cp >= 0x0300 && cp <= 0x036F) return Direction::Neutral;  // combining marks
    if (cp >= 0x0370 && cp <= 0x058F) {
        if (cp == 0x0374 || cp == 0x0375 || cp == 0x037E || cp == 0x0384 ||
            cp == 0x0385 || cp == 0x0387 || (cp >= 0x0483 && cp <= 0x0489))
            return Direction::Neutral;
        return Direction::Ltr;
    }
    if (cp >= 0x0900 && cp <= 0x1FFF) return Direction::Ltr;   // Indic … Greek ext.
    if (cp >= 0x2000 && cp <= 0x2BFF) {
        if (cp == 0x200E) return Direction::Ltr;   // LRM
        if (cp == 0x200F) return Direction::Rtl;   // RLM
        return Direction::Neutral;                 // punctuation, symbols, arrows
    }
    if (cp >= 0x2C00 && cp <= 0x2DFF) return Direction::Ltr;
    if (cp >= 0x2E00 && cp <= 0x303F) return Direction::Neutral;
    if (cp >= 0x3040 && cp <= 0xD7FF) return Direction::Ltr;   // kana, CJK, Hangul
    if (cp >= 0xF900 && cp <= 0xFAFF) return Direction::Ltr;
    if ((cp >= 0xFF21 && cp <= 0xFF3A) || (cp >= 0xFF41 && cp <= 0xFF5A) ||
        (cp >= 0xFF66 && cp <= 0xFFDC))
        return Direction::Ltr;
    if (cp >= 0x10000 && cp < 0x1F000) return Direction::Ltr;
    if (cp >= 0x20000 && cp <= 0x3FFFF) return Direction::Ltr;  // CJK ext.
    return Direction::Neutral;  // emoji, variation selectors, specials
}

Direction detectDirection(const std::string &s) {
    for (size_t i = 0; i < s.size();) {
        uint32_t cp = nextCodePoint(s, i);
        Direction d = charDirection(cp);
        if (d != Direction::Neutral) return d;
    }
    return Direction::Neutral;
}

bool isRtlText(const std::string &s, bool fallback) {
    Direction d = detectDirection(s);
    if (d == Direction::Neutral) return fallback;
    return d == Direction::Rtl;
}

// ---------------------------------------------------------------- formatting
void setPersianDigits(bool on) {
    if (g().persianDigits != on) {
        g().persianDigits = on;
        g().revision++;
    }
}
bool persianDigits() { return g().persianDigits; }

std::string localizeDigits(const std::string &s, const std::string &langIn) {
    const std::string lang = langIn.empty() ? currentLang() : baseCode(langIn);
    if (!(lang == "fa" && g().persianDigits)) return s;
    std::string out;
    out.reserve(s.size() * 2);
    for (char c : s) {
        if (c >= '0' && c <= '9') appendUtf8(out, 0x06F0 + (uint32_t)(c - '0'));
        else out += c;
    }
    return out;
}

std::string formatNumber(int64_t n, const std::string &langIn) {
    const std::string lang = langIn.empty() ? currentLang() : baseCode(langIn);
    std::string sep = ",";
    if (lang == "ru" || lang == "uk" || lang == "be" || lang == "fr" ||
        lang == "pl" || lang == "cs" || lang == "sk" || lang == "sv" ||
        lang == "fi" || lang == "nb" || lang == "kk" || lang == "uz")
        sep = "\xE2\x80\xAF";  // narrow no-break space
    else if (lang == "de" || lang == "es" || lang == "it" || lang == "pt" ||
             lang == "nl" || lang == "tr" || lang == "id")
        sep = ".";
    else if (lang == "fa" || lang == "ar")
        sep = "\xD9\xAC";  // ARABIC THOUSANDS SEPARATOR
    std::string digits = std::to_string(n < 0 ? -n : n);
    // 4-digit numbers stay ungrouped in Spanish/Polish-style locales, as
    // Telegram's apps do; keep it simple: group from 10 000 for ru/es/pl.
    bool groupFour = !(lang == "ru" || lang == "es" || lang == "pl" ||
                       lang == "uk" || lang == "be");
    std::string out;
    if (digits.size() > 3 && (groupFour || digits.size() > 4)) {
        int lead = (int)(digits.size() % 3);
        if (lead == 0) lead = 3;
        out = digits.substr(0, (size_t)lead);
        for (size_t i = (size_t)lead; i < digits.size(); i += 3)
            out += sep + digits.substr(i, 3);
    } else {
        out = digits;
    }
    if (n < 0) out = "-" + out;
    return localizeDigits(out, lang);
}

std::string formatCompact(int64_t n, const std::string &lang) {
    char buf[32];
    if (n < 1000) return formatNumber(n, lang);
    if (n < 10000) std::snprintf(buf, sizeof buf, "%.1fK", n / 1000.0);
    else if (n < 1000000) std::snprintf(buf, sizeof buf, "%lldK", (long long)(n / 1000));
    else std::snprintf(buf, sizeof buf, "%.1fM", n / 1000000.0);
    std::string s = buf;
    size_t z = s.find(".0");
    if (z != std::string::npos) s.erase(z, 2);
    return localizeDigits(s, lang);
}

std::string formatTime(int64_t unixSeconds) {
    std::tm tm = localTm(unixSeconds);
    char buf[16];
    std::snprintf(buf, sizeof buf, "%02d:%02d", tm.tm_hour, tm.tm_min);
    return localizeDigits(buf);
}

std::string monthName(int month) {
    if (month < 1 || month > 12) return "";
    std::string key = "lng_month" + std::to_string(month);
    return trc(key.c_str());
}
std::string monthShort(int month) {
    if (month < 1 || month > 12) return "";
    std::string key = "lng_month" + std::to_string(month) + "_small";
    return trc(key.c_str());
}
std::string weekdayName(int weekday) {
    if (weekday < 0 || weekday > 6) return "";
    std::string key = "lng_weekday" + std::to_string(weekday + 1) + "_full";
    return trc(key.c_str());
}
std::string weekdayShort(int weekday) {
    if (weekday < 0 || weekday > 6) return "";
    std::string key = "lng_weekday" + std::to_string(weekday + 1);
    return trc(key.c_str());
}

std::string formatDate(int64_t unixSeconds, int64_t nowUnix) {
    std::tm tm = localTm(unixSeconds);
    std::tm now = localTm(nowUnix);
    std::string day = localizeDigits(std::to_string(tm.tm_mday));
    if (tm.tm_year == now.tm_year)
        return tr("telim_date", {{"month", monthName(tm.tm_mon + 1)}, {"day", day}});
    return tr("telim_date_year", {{"month", monthName(tm.tm_mon + 1)},
                                  {"day", day},
                                  {"year", localizeDigits(std::to_string(tm.tm_year + 1900))}});
}

std::string formatListDate(int64_t unixSeconds, int64_t nowUnix) {
    if (unixSeconds <= 0) return "";
    long ago = dayIndex(nowUnix) - dayIndex(unixSeconds);
    if (ago <= 0) return formatTime(unixSeconds);
    if (ago == 1) return trc("lng_dialogs_yesterday");
    std::tm tm = localTm(unixSeconds);
    if (ago < 7) return weekdayShort((tm.tm_wday + 6) % 7);
    char buf[32];
    std::snprintf(buf, sizeof buf, "%02d.%02d.%02d", tm.tm_mday, tm.tm_mon + 1,
                  tm.tm_year % 100);
    return localizeDigits(buf);
}

std::string formatDayPill(int64_t unixSeconds, int64_t nowUnix) {
    if (unixSeconds <= 0) return "";
    long ago = dayIndex(nowUnix) - dayIndex(unixSeconds);
    std::tm tm = localTm(unixSeconds);
    std::string md = tr("telim_date", {{"month", monthName(tm.tm_mon + 1)},
                                       {"day", localizeDigits(std::to_string(tm.tm_mday))}});
    if (ago == 0) return tr("telim_day_pill", {{"day", trc("lng_today")}, {"date", md}});
    if (ago == 1) return tr("telim_day_pill", {{"day", trc("lng_yesterday")}, {"date", md}});
    if (ago > 1 && ago < 7) return weekdayName((tm.tm_wday + 6) % 7);
    return formatDate(unixSeconds, nowUnix);
}

std::string formatRelative(int64_t unixSeconds, int64_t nowUnix) {
    int64_t d = nowUnix - unixSeconds;
    if (d < 60) return trc("lng_just_now");
    if (d < 3600) return trn("lng_minutes_ago", d / 60);
    long ago = dayIndex(nowUnix) - dayIndex(unixSeconds);
    if (ago == 0) return trn("lng_hours_ago", d / 3600);
    if (ago == 1) return tr("telim_yesterday_at", {{"time", formatTime(unixSeconds)}});
    return tr("telim_at_time", {{"date", formatDate(unixSeconds, nowUnix)},
                                {"time", formatTime(unixSeconds)}});
}

// ---------------------------------------------------------------- cloud packs
Json makeGetLocalizationTargetInfo(bool onlyLocal) {
    Json r = Json::makeObj();
    r.set("@type", Json::makeStr("getLocalizationTargetInfo"));
    r.set("only_local", Json::makeBool(onlyLocal));
    return r;
}

Json makeGetLanguagePackStrings(const std::string &packId,
                                const std::vector<std::string> &keys) {
    Json r = Json::makeObj();
    r.set("@type", Json::makeStr("getLanguagePackStrings"));
    r.set("language_pack_id", Json::makeStr(packId));
    Json arr = Json::makeArr();
    for (const std::string &k : keys) arr.push(Json::makeStr(k));
    r.set("keys", arr);
    return r;
}

static Json makeSetStringOption(const char *name, const std::string &value) {
    Json r = Json::makeObj();
    r.set("@type", Json::makeStr("setOption"));
    r.set("name", Json::makeStr(name));
    Json v = Json::makeObj();
    v.set("@type", Json::makeStr("optionValueString"));
    v.set("value", Json::makeStr(value));
    r.set("value", v);
    return r;
}

Json makeSetLanguagePackOption(const std::string &packId) {
    return makeSetStringOption("language_pack_id", packId);
}

Json makeSynchronizeLanguagePack(const std::string &packId) {
    Json r = Json::makeObj();
    r.set("@type", Json::makeStr("synchronizeLanguagePack"));
    r.set("language_pack_id", Json::makeStr(packId));
    return r;
}

Json makeGetLanguagePackInfo(const std::string &packId) {
    Json r = Json::makeObj();
    r.set("@type", Json::makeStr("getLanguagePackInfo"));
    r.set("language_pack_id", Json::makeStr(packId));
    return r;
}

LanguageInfo parseLanguagePackInfo(const Json &o) {
    LanguageInfo li;
    li.id = strField(o, "id");
    li.baseId = strField(o, "base_language_pack_id");
    li.name = strField(o, "name");
    li.nativeName = strField(o, "native_name");
    li.pluralCode = strField(o, "plural_code");
    li.official = boolField(o, "is_official");
    li.rtl = boolField(o, "is_rtl");
    li.beta = boolField(o, "is_beta");
    li.installed = boolField(o, "is_installed");
    li.totalCount = (int)intField(o, "total_string_count");
    li.translatedCount = (int)intField(o, "translated_string_count");
    li.localCount = (int)intField(o, "local_string_count");
    return li;
}

std::vector<LanguageInfo> parseLocalizationTargetInfo(const Json &obj) {
    std::vector<LanguageInfo> out;
    if (const Json *arr = obj.find("language_packs"))
        for (const Json &p : arr->arr) {
            LanguageInfo li = parseLanguagePackInfo(p);
            if (!li.id.empty()) out.push_back(std::move(li));
        }
    return out;
}

static void applyOneString(Pack &pack, const Json &s) {
    std::string key = strField(s, "key");
    if (key.empty()) return;
    const Json *v = s.find("value");
    if (!v) return;
    const std::string t = v->tdType();
    if (t == "languagePackStringValueOrdinary") {
        pack.strings[key] = strField(*v, "value");
        pack.plurals.erase(key);
    } else if (t == "languagePackStringValuePluralized") {
        std::array<std::string, 6> f;
        f[(int)Plural::Zero] = strField(*v, "zero_value");
        f[(int)Plural::One] = strField(*v, "one_value");
        f[(int)Plural::Two] = strField(*v, "two_value");
        f[(int)Plural::Few] = strField(*v, "few_value");
        f[(int)Plural::Many] = strField(*v, "many_value");
        f[(int)Plural::Other] = strField(*v, "other_value");
        pack.plurals[key] = f;
        pack.strings.erase(key);
    } else if (t == "languagePackStringValueDeleted") {
        pack.strings.erase(key);
        pack.plurals.erase(key);
    }
}

void applyLanguagePackStrings(Pack &pack, const Json &strings) {
    if (const Json *arr = strings.find("strings"))
        for (const Json &s : arr->arr) applyOneString(pack, s);
}

bool applyUpdateLanguagePackStrings(Pack &pack, const Json &update,
                                    const std::string &target, bool *needsRefetch) {
    if (needsRefetch) *needsRefetch = false;
    if (update.tdType() != "updateLanguagePackStrings") return false;
    if (!target.empty() && strField(update, "localization_target") != target) return false;
    if (strField(update, "language_pack_id") != pack.id) return false;
    const Json *arr = update.find("strings");
    if (!arr || arr->arr.empty()) {
        if (needsRefetch) *needsRefetch = true;
        return true;
    }
    for (const Json &s : arr->arr) applyOneString(pack, s);
    return true;
}

// ---------------------------------------------------------------- disk cache
namespace {
std::string esc(const std::string &s) {
    std::string o;
    for (char c : s) {
        if (c == '\\') o += "\\\\";
        else if (c == '\t') o += "\\t";
        else if (c == '\n') o += "\\n";
        else if (c == '\r') o += "\\r";
        else o += c;
    }
    return o;
}
std::string unesc(const std::string &s) {
    std::string o;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            char n = s[++i];
            o += n == 't' ? '\t' : n == 'n' ? '\n' : n == 'r' ? '\r' : n;
        } else {
            o += s[i];
        }
    }
    return o;
}
std::vector<std::string> splitTabs(const std::string &line) {
    std::vector<std::string> v;
    size_t st = 0;
    for (size_t i = 0; i <= line.size(); i++)
        if (i == line.size() || line[i] == '\t') {
            v.push_back(unesc(line.substr(st, i - st)));
            st = i + 1;
        }
    return v;
}
}  // namespace

std::string serializePack(const Pack &p) {
    std::ostringstream o;
    o << "TELIMPACK\t1\n";
    o << "id\t" << esc(p.id) << "\n";
    o << "base\t" << esc(p.baseId) << "\n";
    o << "plural\t" << esc(p.pluralCode) << "\n";
    o << "name\t" << esc(p.name) << "\n";
    o << "native\t" << esc(p.nativeName) << "\n";
    o << "rtl\t" << (p.rtl ? "1" : "0") << "\n";
    std::vector<std::string> keys;
    for (const auto &kv : p.strings) keys.push_back(kv.first);
    std::sort(keys.begin(), keys.end());
    for (const std::string &k : keys) o << "S\t" << esc(k) << "\t" << esc(p.strings.at(k)) << "\n";
    keys.clear();
    for (const auto &kv : p.plurals) keys.push_back(kv.first);
    std::sort(keys.begin(), keys.end());
    for (const std::string &k : keys) {
        o << "P\t" << esc(k);
        for (const std::string &f : p.plurals.at(k)) o << "\t" << esc(f);
        o << "\n";
    }
    return o.str();
}

bool deserializePack(const std::string &text, Pack &out) {
    std::istringstream in(text);
    std::string line;
    if (!std::getline(in, line) || line.rfind("TELIMPACK\t", 0) != 0) return false;
    Pack p;
    while (std::getline(in, line)) {
        if (line.empty()) continue;
        std::vector<std::string> f = splitTabs(line);
        const std::string &tag = f[0];
        if (tag == "id" && f.size() >= 2) p.id = f[1];
        else if (tag == "base" && f.size() >= 2) p.baseId = f[1];
        else if (tag == "plural" && f.size() >= 2) p.pluralCode = f[1];
        else if (tag == "name" && f.size() >= 2) p.name = f[1];
        else if (tag == "native" && f.size() >= 2) p.nativeName = f[1];
        else if (tag == "rtl" && f.size() >= 2) p.rtl = f[1] == "1";
        else if (tag == "S" && f.size() >= 3) p.strings[f[1]] = f[2];
        else if (tag == "P" && f.size() >= 8) {
            std::array<std::string, 6> a;
            for (int i = 0; i < 6; i++) a[(size_t)i] = f[(size_t)i + 2];
            p.plurals[f[1]] = a;
        }
    }
    if (p.id.empty()) return false;
    out = std::move(p);
    return true;
}

std::string cacheDir() {
    const char *xdg = std::getenv("XDG_CONFIG_HOME");
    std::string base;
    if (xdg && *xdg) base = xdg;
    else if (const char *h = std::getenv("HOME")) base = std::string(h) + "/.config";
    else base = "/tmp";
    return base + "/telim/langpacks";
}

static bool safeId(const std::string &id) {
    if (id.empty() || id.size() > 64) return false;
    for (char c : id)
        if (!(std::isalnum((unsigned char)c) || c == '-' || c == '_')) return false;
    return true;
}

bool savePackToDisk(const Pack &pack, const std::string &dirIn) {
    if (!safeId(pack.id)) return false;
    std::string dir = dirIn.empty() ? cacheDir() : dirIn;
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    std::string path = dir + "/" + pack.id + ".pack";
    std::string tmp = path + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f << serializePack(pack);
        if (!f) return false;
    }
    std::filesystem::rename(tmp, path, ec);
    return !ec;
}

bool loadPackFromDisk(const std::string &id, Pack &out, const std::string &dirIn) {
    if (!safeId(id)) return false;
    std::string dir = dirIn.empty() ? cacheDir() : dirIn;
    std::ifstream f(dir + "/" + id + ".pack", std::ios::binary);
    if (!f) return false;
    std::stringstream ss;
    ss << f.rdbuf();
    Pack p;
    if (!deserializePack(ss.str(), p) || p.id != id) return false;
    out = std::move(p);
    return true;
}

// ---------------------------------------------------------------- language list
const std::vector<LanguageInfo> &officialLanguages() {
    static const std::vector<LanguageInfo> list = [] {
        struct L { const char *id, *name, *native, *plural; bool rtl; };
        static const L kList[] = {
            {"en", "English", "English", "en", false},
            {"ar", "Arabic", "\xD8\xA7\xD9\x84\xD8\xB9\xD8\xB1\xD8\xA8\xD9\x8A\xD8\xA9", "ar", true},
            {"be", "Belarusian", "\xD0\x91\xD0\xB5\xD0\xBB\xD0\xB0\xD1\x80\xD1\x83\xD1\x81\xD0\xBA\xD0\xB0\xD1\x8F", "be", false},
            {"ca", "Catalan", "Catal\xC3\xA0", "ca", false},
            {"hr", "Croatian", "Hrvatski", "hr", false},
            {"cs", "Czech", "\xC4\x8C" "e\xC5\xA1tina", "cs", false},
            {"nl", "Dutch", "Nederlands", "nl", false},
            {"fi", "Finnish", "Suomi", "fi", false},
            {"fr", "French", "Fran\xC3\xA7" "ais", "fr", false},
            {"de", "German", "Deutsch", "de", false},
            {"he", "Hebrew", "\xD7\xA2\xD7\x91\xD7\xA8\xD7\x99\xD7\xAA", "he", true},
            {"hu", "Hungarian", "Magyar", "hu", false},
            {"id", "Indonesian", "Bahasa Indonesia", "id", false},
            {"it", "Italian", "Italiano", "it", false},
            {"kk", "Kazakh", "\xD2\x9A\xD0\xB0\xD0\xB7\xD0\xB0\xD2\x9B\xD1\x88\xD0\xB0", "kk", false},
            {"ko", "Korean", "\xED\x95\x9C\xEA\xB5\xAD\xEC\x96\xB4", "ko", false},
            {"ms", "Malay", "Bahasa Melayu", "ms", false},
            {"nb", "Norwegian (Bokm\xC3\xA5l)", "Norsk (Bokm\xC3\xA5l)", "nb", false},
            {"fa", "Persian", "\xD9\x81\xD8\xA7\xD8\xB1\xD8\xB3\xDB\x8C", "fa", true},
            {"pl", "Polish", "Polski", "pl", false},
            {"pt-br", "Portuguese (Brazil)", "Portugu\xC3\xAAs (Brasil)", "pt", false},
            {"ru", "Russian", "\xD0\xA0\xD1\x83\xD1\x81\xD1\x81\xD0\xBA\xD0\xB8\xD0\xB9", "ru", false},
            {"sr", "Serbian", "\xD0\xA1\xD1\x80\xD0\xBF\xD1\x81\xD0\xBA\xD0\xB8", "sr", false},
            {"sk", "Slovak", "Sloven\xC4\x8Dina", "sk", false},
            {"es", "Spanish", "Espa\xC3\xB1ol", "es", false},
            {"sv", "Swedish", "Svenska", "sv", false},
            {"tr", "Turkish", "T\xC3\xBCrk\xC3\xA7" "e", "tr", false},
            {"uk", "Ukrainian", "\xD0\xA3\xD0\xBA\xD1\x80\xD0\xB0\xD1\x97\xD0\xBD\xD1\x81\xD1\x8C\xD0\xBA\xD0\xB0", "uk", false},
            {"uz", "Uzbek", "O\xCA\xBBzbek", "uz", false},
        };
        std::vector<LanguageInfo> v;
        for (const L &l : kList) {
            LanguageInfo li;
            li.id = l.id;
            li.name = l.name;
            li.nativeName = l.native;
            li.pluralCode = l.plural;
            li.rtl = l.rtl;
            li.official = true;
            v.push_back(li);
        }
        return v;
    }();
    return list;
}

std::vector<const LanguageInfo *> searchLanguages(const std::vector<LanguageInfo> &list,
                                                  const std::string &query) {
    std::vector<const LanguageInfo *> out;
    std::string q = lowerAscii(query);
    while (!q.empty() && q.back() == ' ') q.pop_back();
    while (!q.empty() && q.front() == ' ') q.erase(q.begin());
    for (const LanguageInfo &l : list) {
        if (q.empty() || lowerAscii(l.name).find(q) != std::string::npos ||
            lowerAscii(l.nativeName).find(q) != std::string::npos ||
            lowerAscii(l.id).rfind(q, 0) == 0)
            out.push_back(&l);
    }
    return out;
}

// ---------------------------------------------------------------- controller
Controller &controller() {
    static Controller c;
    return c;
}

static const LanguageInfo *findInfo(const Controller &c, const std::string &id) {
    for (const LanguageInfo &l : c.languages)
        if (l.id == id) return &l;
    for (const LanguageInfo &l : officialLanguages())
        if (l.id == id) return &l;
    return nullptr;
}

static void stampMeta(Pack &p, const LanguageInfo *li, const std::string &id) {
    p.id = id;
    if (li) {
        p.baseId = li->baseId;
        p.pluralCode = li->pluralCode;
        p.name = li->name;
        p.nativeName = li->nativeName;
        p.rtl = li->rtl || isRtlLanguage(id);
    } else {
        p.rtl = isRtlLanguage(id);
    }
    if (p.pluralCode.empty()) p.pluralCode = baseCode(id);
}

bool switchLanguage(Controller &c, const std::string &id, const Sender &send, bool mock) {
    c.error.clear();
    if (id.empty() || id == "en") {
        resetToEnglish();
        c.savedId = "en";
        c.switchingTo.clear();
        if (!mock && send) send(makeSetLanguagePackOption("en"));
        if (c.onApplied) c.onApplied("en");
        return true;
    }
    const LanguageInfo *li = findInfo(c, id);
    Pack cached;
    bool have = loadPackFromDisk(id, cached);
    if (!have) {
        if (const Pack *b = bundledPack(id)) {
            cached = *b;
            have = true;
        }
    }
    if (mock) {
        if (!have) {
            c.error = tr("telim_language_needs_connection");
            return false;
        }
        stampMeta(cached, li, id);
        setCurrent(std::move(cached));
        c.savedId = id;
        if (c.onApplied) c.onApplied(id);
        return true;
    }
    if (have) {
        stampMeta(cached, li, id);
        setCurrent(std::move(cached));
    }
    if (send) {
        send(makeSetStringOption("localization_target", c.localizationTarget));
        send(makeSetLanguagePackOption(id));
        int64_t ex = send(makeGetLanguagePackStrings(id));
        if (ex) c.pendingStrings[ex] = id;
        if (li && !li->baseId.empty()) {
            int64_t bx = send(makeGetLanguagePackStrings(li->baseId));
            if (bx) c.pendingStrings[bx] = li->baseId + "|base-of|" + id;
        }
        c.switchingTo = id;
    }
    c.savedId = id;
    if (c.onApplied) c.onApplied(id);
    return true;
}

void requestLanguageList(Controller &c, const Sender &send) {
    if (c.listRequested || !send) return;
    c.listRequested = true;
    send(makeSetStringOption("localization_target", c.localizationTarget));
    c.listExtra = send(makeGetLocalizationTargetInfo(false));
}

bool applyFrame(Controller &c, const Json &frame, const Sender &send) {
    const std::string type = frame.tdType();
    if (type == "updateLanguagePackStrings") {
        Pack &cur = currentMutable();
        bool refetch = false;
        if (applyUpdateLanguagePackStrings(cur, frame, c.localizationTarget, &refetch)) {
            if (refetch && send) {
                int64_t ex = send(makeGetLanguagePackStrings(cur.id));
                if (ex) c.pendingStrings[ex] = cur.id;
            } else {
                savePackToDisk(cur);
            }
        }
        return true;
    }
    const Json *ex = frame.find("@extra");
    if (!ex) return false;
    const int64_t extra = ex->asInt();
    if (extra == 0) return false;
    if (extra == c.listExtra) {
        c.listExtra = 0;
        if (type == "localizationTargetInfo") {
            c.languages = parseLocalizationTargetInfo(frame);
            c.listLoaded = true;
        } else {
            c.error = strField(frame, "message");
        }
        return true;
    }
    auto it = c.pendingStrings.find(extra);
    if (it == c.pendingStrings.end()) return false;
    std::string id = it->second;
    c.pendingStrings.erase(it);
    size_t baseMark = id.find("|base-of|");
    if (baseMark != std::string::npos) {
        // Base pack strings: fill keys the custom pack lacks.
        std::string target = id.substr(baseMark + 9);
        if (type == "languagePackStrings" && current().id == target) {
            Pack base;
            applyLanguagePackStrings(base, frame);
            Pack &cur = currentMutable();
            for (auto &kv : base.strings) cur.strings.emplace(kv.first, kv.second);
            for (auto &kv : base.plurals) cur.plurals.emplace(kv.first, kv.second);
            savePackToDisk(cur);
        }
        return true;
    }
    if (type == "languagePackStrings") {
        Pack p;
        stampMeta(p, findInfo(c, id), id);
        applyLanguagePackStrings(p, frame);
        if (c.savedId == id) {
            setCurrent(p);
            savePackToDisk(p);
        }
        if (c.switchingTo == id) c.switchingTo.clear();
    } else {
        const LanguageInfo *li = findInfo(c, id);
        c.error = tr("telim_language_failed",
                     {{"name", li ? li->name : id}, {"error", strField(frame, "message")}});
        if (c.switchingTo == id) c.switchingTo.clear();
    }
    return true;
}

std::string legacyLanguageCode(const std::string &stored) {
    static const char *const kMap[][2] = {
        {"English", "en"}, {"Persian (Farsi)", "fa"}, {"Russian", "ru"},
        {"German", "de"},  {"French", "fr"},          {"Spanish", "es"},
        {"Arabic", "ar"},  {"Turkish", "tr"},         {"Ukrainian", "uk"},
        {"Italian", "it"},
    };
    for (const auto &m : kMap)
        if (stored == m[0]) return m[1];
    return stored.empty() ? "en" : stored;
}

}  // namespace telim::i18n
