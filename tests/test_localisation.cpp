// Telim — batch 11 tests: localisation. String lookup and English
// fallback, plural rules (en, fa, ar, ru and more), placeholders, text
// direction detection, digits and number / date formatting, the pack
// disk cache, and the TDLib language-pack request / answer / update
// shapes. Pure logic; no display, no network, no Telegram account.
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <string>
#include <vector>

#include "json.h"
#include "ui/i18n.h"

static int failures = 0;
static int checks = 0;
#define CHECK(cond) do { \
    checks++; \
    if (!(cond)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } \
} while (0)
#define CHECK_EQ(a, b) do { \
    checks++; \
    std::string _a = (a), _b = (b); \
    if (_a != _b) { std::printf("FAIL %s:%d: \"%s\" != \"%s\"\n", __FILE__, __LINE__, _a.c_str(), _b.c_str()); failures++; } \
} while (0)

namespace {

using telim::Json;
namespace i18n = telim::i18n;
using i18n::Plural;

Json parse(const std::string &s) {
    Json j;
    telim::jsonParse(s, j);
    return j;
}

void testLookupAndFallback() {
    i18n::resetToEnglish();
    CHECK_EQ(i18n::tr("lng_message_ph"), "Write a message\xE2\x80\xA6");
    CHECK_EQ(i18n::tr("lng_settings_language"), "Language");
    // Unknown key: the key itself, never blank.
    CHECK_EQ(i18n::tr("lng_does_not_exist"), "lng_does_not_exist");
    // Bundled Persian pack.
    const i18n::Pack *fa = i18n::bundledPack("fa");
    CHECK(fa != nullptr);
    CHECK(fa->rtl);
    i18n::setCurrent(*fa);
    CHECK(i18n::rtl());
    CHECK_EQ(i18n::tr("lng_settings_language"), "زبان");
    // Missing in fa -> English.
    CHECK_EQ(i18n::tr("telim_title_credits"), "Credits");
    // An empty value in a pack falls back too.
    i18n::currentMutable().strings["lng_cancel"] = "";
    CHECK_EQ(i18n::tr("lng_cancel"), "Cancel");
    // trc pointer is stable and matches tr.
    CHECK_EQ(std::string(i18n::trc("lng_context_reply_msg")), "پاسخ");
    // Russian.
    i18n::setCurrent(*i18n::bundledPack("ru"));
    CHECK(!i18n::rtl());
    CHECK_EQ(i18n::tr("lng_context_reply_msg"), "Ответить");
    CHECK(i18n::bundledPack("de") == nullptr);
    uint64_t rev = i18n::revision();
    i18n::resetToEnglish();
    CHECK(i18n::revision() > rev);
    CHECK_EQ(i18n::tr("lng_context_reply_msg"), "Reply");
}

void testPlaceholders() {
    i18n::resetToEnglish();
    CHECK_EQ(i18n::tr("telim_forwarded_from", {{"name", "Ann"}}), "Forwarded from Ann");
    CHECK_EQ(i18n::fill("{a} and {b} and {c}", {{"a", "1"}, {"b", "2"}}), "1 and 2 and {c}");
    CHECK_EQ(i18n::fill("no braces", {{"a", "1"}}), "no braces");
    CHECK_EQ(i18n::fill("{unclosed", {{"unclosed", "x"}}), "{unclosed");
    CHECK_EQ(i18n::fill("{x}{x}", {{"x", "ab"}}), "abab");
}

void testPluralRules() {
    // English
    CHECK(i18n::pluralCategory("en", 1) == Plural::One);
    CHECK(i18n::pluralCategory("en", 0) == Plural::Other);
    CHECK(i18n::pluralCategory("en", 2) == Plural::Other);
    CHECK(i18n::pluralCategory("en", 21) == Plural::Other);
    // Persian: 0 and 1 are "one"
    CHECK(i18n::pluralCategory("fa", 0) == Plural::One);
    CHECK(i18n::pluralCategory("fa", 1) == Plural::One);
    CHECK(i18n::pluralCategory("fa", 5) == Plural::Other);
    CHECK(i18n::pluralCategory("fa-raw", 5) == Plural::Other);
    // Russian
    CHECK(i18n::pluralCategory("ru", 1) == Plural::One);
    CHECK(i18n::pluralCategory("ru", 21) == Plural::One);
    CHECK(i18n::pluralCategory("ru", 11) == Plural::Many);
    CHECK(i18n::pluralCategory("ru", 2) == Plural::Few);
    CHECK(i18n::pluralCategory("ru", 24) == Plural::Few);
    CHECK(i18n::pluralCategory("ru", 12) == Plural::Many);
    CHECK(i18n::pluralCategory("ru", 5) == Plural::Many);
    CHECK(i18n::pluralCategory("ru", 0) == Plural::Many);
    CHECK(i18n::pluralCategory("uk", 22) == Plural::Few);
    // Arabic
    CHECK(i18n::pluralCategory("ar", 0) == Plural::Zero);
    CHECK(i18n::pluralCategory("ar", 1) == Plural::One);
    CHECK(i18n::pluralCategory("ar", 2) == Plural::Two);
    CHECK(i18n::pluralCategory("ar", 3) == Plural::Few);
    CHECK(i18n::pluralCategory("ar", 110) == Plural::Few);
    CHECK(i18n::pluralCategory("ar", 11) == Plural::Many);
    CHECK(i18n::pluralCategory("ar", 99) == Plural::Many);
    CHECK(i18n::pluralCategory("ar", 100) == Plural::Other);
    // Others
    CHECK(i18n::pluralCategory("fr", 0) == Plural::One);
    CHECK(i18n::pluralCategory("pl", 22) == Plural::Few);
    CHECK(i18n::pluralCategory("pl", 25) == Plural::Many);
    CHECK(i18n::pluralCategory("he", 2) == Plural::Two);
    CHECK(i18n::pluralCategory("ja", 1) == Plural::Other);
    CHECK(i18n::pluralCategory("xx", 1) == Plural::One);
    CHECK_EQ(i18n::pluralSuffix(Plural::Few), "few");

    // trn in English / Russian / Persian
    i18n::resetToEnglish();
    CHECK_EQ(i18n::trn("lng_chat_status_members", 1), "1 member");
    CHECK_EQ(i18n::trn("lng_chat_status_members", 3), "3 members");
    CHECK_EQ(i18n::trn("lng_chat_status_members", 12345), "12,345 members");
    i18n::setCurrent(*i18n::bundledPack("ru"));
    CHECK_EQ(i18n::trn("lng_chat_status_members", 1), "1 участник");
    CHECK_EQ(i18n::trn("lng_chat_status_members", 3), "3 участника");
    CHECK_EQ(i18n::trn("lng_chat_status_members", 5), "5 участников");
    CHECK_EQ(i18n::trn("lng_chat_status_members", 21), "21 участник");
    // Plural key missing in ru -> English plural
    CHECK_EQ(i18n::trn("telim_new_messages", 2), "2 new messages");
    i18n::setPersianDigits(false);
    i18n::setCurrent(*i18n::bundledPack("fa"));
    CHECK_EQ(i18n::trn("lng_minutes_ago", 5), "5 دقیقه پیش");
    i18n::setPersianDigits(true);
    CHECK_EQ(i18n::trn("lng_minutes_ago", 5), "۵ دقیقه پیش");
    i18n::setPersianDigits(false);

    // Arabic pack via a cloud-shaped pluralized value
    i18n::Pack ar;
    ar.id = "ar";
    ar.pluralCode = "ar";
    i18n::applyLanguagePackStrings(ar, parse(R"({"@type":"languagePackStrings","strings":[
        {"@type":"languagePackString","key":"lng_chat_status_members","value":{
          "@type":"languagePackStringValuePluralized","zero_value":"لا أعضاء",
          "one_value":"عضو واحد","two_value":"عضوان","few_value":"{count} أعضاء",
          "many_value":"{count} عضوًا","other_value":"{count} عضو"}}]})"));
    i18n::setCurrent(ar);
    CHECK_EQ(i18n::trn("lng_chat_status_members", 0), "لا أعضاء");
    CHECK_EQ(i18n::trn("lng_chat_status_members", 2), "عضوان");
    CHECK_EQ(i18n::trn("lng_chat_status_members", 5), "5 أعضاء");
    CHECK_EQ(i18n::trn("lng_chat_status_members", 11), "11 عضوًا");
    CHECK_EQ(i18n::trn("lng_chat_status_members", 100), "100 عضو");
    // tdesktop-style "key#few" plain strings are understood too
    i18n::Pack ru2;
    ru2.id = "ru";
    ru2.strings["lng_hours_ago#one"] = "{count} час";
    ru2.strings["lng_hours_ago#few"] = "{count} часа";
    ru2.strings["lng_hours_ago#many"] = "{count} часов";
    CHECK_EQ(i18n::lookupPlural(ru2, "lng_hours_ago", 3), "{count} часа");
    CHECK_EQ(i18n::lookupPlural(ru2, "lng_hours_ago", 7), "{count} часов");
    i18n::resetToEnglish();
}

void testDirection() {
    using D = i18n::Direction;
    CHECK(i18n::detectDirection("Hello") == D::Ltr);
    CHECK(i18n::detectDirection("سلام دنیا") == D::Rtl);
    CHECK(i18n::detectDirection("שלום") == D::Rtl);
    CHECK(i18n::detectDirection("مرحبا") == D::Rtl);
    CHECK(i18n::detectDirection("Привет") == D::Ltr);
    CHECK(i18n::detectDirection("你好") == D::Ltr);
    // First strong character wins in mixed text.
    CHECK(i18n::detectDirection("سلام Telegram") == D::Rtl);
    CHECK(i18n::detectDirection("Telegram سلام") == D::Ltr);
    CHECK(i18n::detectDirection("123, (!) سلام") == D::Rtl);
    CHECK(i18n::detectDirection("\xF0\x9F\x98\x80 hi") == D::Ltr);  // emoji is neutral
    // Persian / Arabic-Indic digits are weak.
    CHECK(i18n::detectDirection("۱۲۳ abc") == D::Ltr);
    CHECK(i18n::detectDirection("123 456") == D::Neutral);
    CHECK(i18n::detectDirection("") == D::Neutral);
    CHECK(i18n::detectDirection("\xF0\x9F\x91\x8D") == D::Neutral);
    CHECK(i18n::isRtlText("123", true));
    CHECK(!i18n::isRtlText("123", false));
    CHECK(i18n::isRtlText("!! مرحبا", false));
    // RLM / LRM marks are strong.
    CHECK(i18n::detectDirection("\xE2\x80\x8F" "abc") == D::Rtl);
    // Invalid UTF-8 never crashes and is neutral.
    CHECK(i18n::detectDirection(std::string("\xC3", 1)) == D::Neutral);
    CHECK(i18n::detectDirection(std::string("\xE2\x80", 2)) == D::Neutral);
    // Languages
    CHECK(i18n::isRtlLanguage("fa"));
    CHECK(i18n::isRtlLanguage("ar"));
    CHECK(i18n::isRtlLanguage("he"));
    CHECK(i18n::isRtlLanguage("ur"));
    CHECK(i18n::isRtlLanguage("fa-raw"));
    CHECK(!i18n::isRtlLanguage("en"));
    CHECK(!i18n::isRtlLanguage("ru"));
    CHECK_EQ(i18n::baseCode("pt-BR"), "pt");
}

void testFormatting() {
    i18n::resetToEnglish();
    CHECK_EQ(i18n::formatNumber(0, "en"), "0");
    CHECK_EQ(i18n::formatNumber(999, "en"), "999");
    CHECK_EQ(i18n::formatNumber(1234, "en"), "1,234");
    CHECK_EQ(i18n::formatNumber(1234567, "en"), "1,234,567");
    CHECK_EQ(i18n::formatNumber(-1234567, "en"), "-1,234,567");
    CHECK_EQ(i18n::formatNumber(1234, "ru"), "1234");
    CHECK_EQ(i18n::formatNumber(12345, "ru"), "12\xE2\x80\xAF" "345");
    CHECK_EQ(i18n::formatNumber(1234567, "de"), "1.234.567");
    i18n::setPersianDigits(false);
    CHECK_EQ(i18n::formatNumber(1234567, "fa"), "1٬234٬567");
    i18n::setPersianDigits(true);
    CHECK_EQ(i18n::formatNumber(1234567, "fa"), "۱٬۲۳۴٬۵۶۷");
    CHECK_EQ(i18n::localizeDigits("12:05", "fa"), "۱۲:۰۵");
    CHECK_EQ(i18n::localizeDigits("12:05", "en"), "12:05");  // only fa
    CHECK_EQ(i18n::localizeDigits("12:05", "ar"), "12:05");
    i18n::setPersianDigits(false);
    CHECK_EQ(i18n::localizeDigits("12:05", "fa"), "12:05");
    CHECK_EQ(i18n::formatCompact(950, "en"), "950");
    CHECK_EQ(i18n::formatCompact(1200, "en"), "1.2K");
    CHECK_EQ(i18n::formatCompact(1000, "en"), "1K");
    CHECK_EQ(i18n::formatCompact(15300, "en"), "15K");
    CHECK_EQ(i18n::formatCompact(2500000, "en"), "2.5M");

    // Dates (local time; build the timestamps from local fields).
    auto at = [](int y, int mo, int d, int h, int mi) {
        std::tm tm{};
        tm.tm_year = y - 1900;
        tm.tm_mon = mo - 1;
        tm.tm_mday = d;
        tm.tm_hour = h;
        tm.tm_min = mi;
        tm.tm_isdst = -1;
        return (int64_t)std::mktime(&tm);
    };
    const int64_t now = at(2026, 12, 20, 15, 0);   // a Sunday
    CHECK_EQ(i18n::formatTime(at(2026, 12, 20, 9, 5)), "09:05");
    CHECK_EQ(i18n::formatListDate(at(2026, 12, 20, 9, 5), now), "09:05");
    CHECK_EQ(i18n::formatListDate(at(2026, 12, 19, 9, 5), now), "Yesterday");
    CHECK_EQ(i18n::formatListDate(at(2026, 12, 16, 9, 5), now), "Wed");
    CHECK_EQ(i18n::formatListDate(at(2026, 11, 2, 9, 5), now), "02.11.26");
    CHECK_EQ(i18n::formatDayPill(at(2026, 12, 20, 9, 5), now), "Today, December 20");
    CHECK_EQ(i18n::formatDayPill(at(2026, 12, 19, 9, 5), now), "Yesterday, December 19");
    CHECK_EQ(i18n::formatDayPill(at(2026, 12, 17, 9, 5), now), "Thursday");
    CHECK_EQ(i18n::formatDayPill(at(2026, 3, 8, 9, 5), now), "March 8");
    CHECK_EQ(i18n::formatDayPill(at(2025, 3, 8, 9, 5), now), "March 8, 2025");
    CHECK_EQ(i18n::formatRelative(now - 20, now), "just now");
    CHECK_EQ(i18n::formatRelative(now - 60, now), "1 minute ago");
    CHECK_EQ(i18n::formatRelative(now - 300, now), "5 minutes ago");
    CHECK_EQ(i18n::formatRelative(now - 7200, now), "2 hours ago");
    CHECK_EQ(i18n::formatRelative(at(2026, 12, 19, 14, 5), now), "yesterday at 14:05");
    CHECK_EQ(i18n::formatRelative(at(2026, 12, 8, 14, 5), now), "December 8 at 14:05");

    i18n::setCurrent(*i18n::bundledPack("ru"));
    CHECK_EQ(i18n::formatDayPill(at(2026, 3, 8, 9, 5), now), "8 марта");
    CHECK_EQ(i18n::formatRelative(now - 300, now), "5 минут назад");
    CHECK_EQ(i18n::formatRelative(now - 180, now), "3 минуты назад");
    CHECK_EQ(i18n::formatListDate(at(2026, 12, 16, 9, 5), now), "Ср");
    i18n::setCurrent(*i18n::bundledPack("fa"));
    i18n::setPersianDigits(true);
    CHECK_EQ(i18n::formatTime(at(2026, 12, 20, 9, 5)), "۰۹:۰۵");
    CHECK_EQ(i18n::formatDayPill(at(2026, 12, 20, 9, 5), now), "امروز، ۲۰ دسامبر");
    CHECK_EQ(i18n::weekdayName(0), "دوشنبه");
    i18n::setPersianDigits(false);
    i18n::resetToEnglish();
    CHECK_EQ(i18n::monthName(12), "December");
    CHECK_EQ(i18n::monthShort(1), "Jan");
    CHECK_EQ(i18n::monthName(13), "");
    CHECK_EQ(i18n::weekdayShort(6), "Sun");
}

void testRequestShapes() {
    Json r = i18n::makeGetLocalizationTargetInfo(false);
    CHECK_EQ(r.tdType(), "getLocalizationTargetInfo");
    CHECK(r.find("only_local") && r.find("only_local")->boolean == false);

    r = i18n::makeGetLanguagePackStrings("fa", {});
    CHECK_EQ(r.tdType(), "getLanguagePackStrings");
    CHECK_EQ(r.find("language_pack_id")->asString(), "fa");
    CHECK(r.find("keys") && r.find("keys")->isArray() && r.find("keys")->arr.empty());
    r = i18n::makeGetLanguagePackStrings("ru", {"lng_a", "lng_b"});
    CHECK(r.find("keys")->arr.size() == 2);
    CHECK_EQ(r.find("keys")->arr[1].asString(), "lng_b");

    r = i18n::makeSetLanguagePackOption("fa");
    CHECK_EQ(r.tdType(), "setOption");
    CHECK_EQ(r.find("name")->asString(), "language_pack_id");
    CHECK_EQ(r.find("value")->tdType(), "optionValueString");
    CHECK_EQ(r.find("value")->find("value")->asString(), "fa");

    r = i18n::makeSynchronizeLanguagePack("ru");
    CHECK_EQ(r.tdType(), "synchronizeLanguagePack");
    CHECK_EQ(r.find("language_pack_id")->asString(), "ru");
    r = i18n::makeGetLanguagePackInfo("de");
    CHECK_EQ(r.tdType(), "getLanguagePackInfo");
}

void testParsers() {
    Json info = parse(R"({"@type":"localizationTargetInfo","language_packs":[
      {"@type":"languagePackInfo","id":"en","base_language_pack_id":"","name":"English",
       "native_name":"English","plural_code":"en","is_official":true,"is_rtl":false,
       "is_beta":false,"is_installable":true,"is_installed":true,"total_string_count":4000,
       "translated_string_count":4000,"local_string_count":0,"translation_url":""},
      {"@type":"languagePackInfo","id":"fa","base_language_pack_id":"","name":"Persian",
       "native_name":"فارسی","plural_code":"fa","is_official":true,"is_rtl":true,
       "is_beta":false,"is_installed":false,"total_string_count":4000,
       "translated_string_count":3900,"local_string_count":0},
      {"@type":"languagePackInfo","id":"fa-raw","base_language_pack_id":"fa","name":"Persian raw",
       "native_name":"فارسی","plural_code":"fa","is_official":false,"is_rtl":true,"is_beta":true}
    ]})");
    std::vector<i18n::LanguageInfo> l = i18n::parseLocalizationTargetInfo(info);
    CHECK(l.size() == 3);
    CHECK_EQ(l[1].id, "fa");
    CHECK(l[1].rtl && l[1].official && !l[1].installed);
    CHECK(l[1].translatedCount == 3900);
    CHECK_EQ(l[1].nativeName, "فارسی");
    CHECK_EQ(l[2].baseId, "fa");
    CHECK(l[2].beta);
    CHECK(l[0].installed);

    // Strings: ordinary, pluralized, deleted
    i18n::Pack p;
    p.id = "fa";
    p.strings["lng_old"] = "x";
    i18n::applyLanguagePackStrings(p, parse(R"({"@type":"languagePackStrings","strings":[
      {"@type":"languagePackString","key":"lng_settings_language","value":{"@type":"languagePackStringValueOrdinary","value":"زبان"}},
      {"@type":"languagePackString","key":"lng_old","value":{"@type":"languagePackStringValueDeleted"}},
      {"@type":"languagePackString","key":"lng_minutes_ago","value":{"@type":"languagePackStringValuePluralized","one_value":"{count} دقیقه","other_value":"{count} دقیقه"}}
    ]})"));
    CHECK_EQ(p.strings["lng_settings_language"], "زبان");
    CHECK(p.strings.find("lng_old") == p.strings.end());
    CHECK(p.plurals.count("lng_minutes_ago") == 1);

    // Update for the current pack: applied.
    bool refetch = true;
    CHECK(i18n::applyUpdateLanguagePackStrings(p, parse(R"({"@type":"updateLanguagePackStrings",
      "localization_target":"tdesktop","language_pack_id":"fa","strings":[
      {"@type":"languagePackString","key":"lng_cancel","value":{"@type":"languagePackStringValueOrdinary","value":"لغو"}}]})"),
      "tdesktop", &refetch));
    CHECK(!refetch);
    CHECK_EQ(p.strings["lng_cancel"], "لغو");
    // Another pack or another target: ignored.
    CHECK(!i18n::applyUpdateLanguagePackStrings(p, parse(R"({"@type":"updateLanguagePackStrings",
      "localization_target":"tdesktop","language_pack_id":"ru","strings":[]})"), "tdesktop", &refetch));
    CHECK(!i18n::applyUpdateLanguagePackStrings(p, parse(R"({"@type":"updateLanguagePackStrings",
      "localization_target":"android","language_pack_id":"fa","strings":[]})"), "tdesktop", &refetch));
    // Empty list: re-fetch.
    CHECK(i18n::applyUpdateLanguagePackStrings(p, parse(R"({"@type":"updateLanguagePackStrings",
      "localization_target":"tdesktop","language_pack_id":"fa","strings":[]})"), "tdesktop", &refetch));
    CHECK(refetch);
}

void testCache() {
    i18n::Pack p = *i18n::bundledPack("fa");
    p.strings["telim_weird"] = "tab\there\nnewline \\ back";
    std::string text = i18n::serializePack(p);
    i18n::Pack q;
    CHECK(i18n::deserializePack(text, q));
    CHECK_EQ(q.id, "fa");
    CHECK(q.rtl);
    CHECK_EQ(q.nativeName, "فارسی");
    CHECK(q.strings.size() == p.strings.size());
    CHECK_EQ(q.strings["telim_weird"], "tab\there\nnewline \\ back");
    CHECK(q.plurals.size() == p.plurals.size());
    CHECK_EQ(q.plurals["lng_minutes_ago"][(int)Plural::One], "{count} دقیقه پیش");
    CHECK(!i18n::deserializePack("garbage", q));

    std::string dir = (std::filesystem::temp_directory_path() / "telim_test_langpacks").string();
    std::filesystem::remove_all(dir);
    CHECK(i18n::savePackToDisk(p, dir));
    i18n::Pack r;
    CHECK(i18n::loadPackFromDisk("fa", r, dir));
    CHECK_EQ(r.strings["lng_settings_language"], "زبان");
    CHECK(!i18n::loadPackFromDisk("de", r, dir));
    i18n::Pack bad;
    bad.id = "../evil";
    CHECK(!i18n::savePackToDisk(bad, dir));
    CHECK(!i18n::loadPackFromDisk("../evil", r, dir));
    std::filesystem::remove_all(dir);
}

void testLanguageList() {
    const auto &list = i18n::officialLanguages();
    CHECK(list.size() >= 20);
    auto found = i18n::searchLanguages(list, "pers");
    CHECK(found.size() == 1 && found[0]->id == "fa");
    found = i18n::searchLanguages(list, "Рус");
    // Native-name search is byte-wise for non-ASCII
    CHECK(found.size() == 1 && found[0]->id == "ru");
    found = i18n::searchLanguages(list, "فار");
    CHECK(found.size() == 1 && found[0]->rtl);
    CHECK(i18n::searchLanguages(list, "").size() == list.size());
    CHECK(i18n::searchLanguages(list, "zzzz").empty());
    found = i18n::searchLanguages(list, "de");
    bool hasDe = false;
    for (auto *f : found) hasDe = hasDe || f->id == "de";
    CHECK(hasDe);
    CHECK_EQ(i18n::legacyLanguageCode("Persian (Farsi)"), "fa");
    CHECK_EQ(i18n::legacyLanguageCode("Russian"), "ru");
    CHECK_EQ(i18n::legacyLanguageCode("fa"), "fa");
    CHECK_EQ(i18n::legacyLanguageCode(""), "en");
}

void testController() {
    std::string dir = (std::filesystem::temp_directory_path() / "telim_test_cfg").string();
    std::filesystem::remove_all(dir);
    setenv("XDG_CONFIG_HOME", dir.c_str(), 1);
    i18n::Controller c;
    std::vector<Json> sent;
    int64_t nextExtra = 100;
    i18n::Sender send = [&](const Json &r) {
        sent.push_back(r);
        return ++nextExtra;
    };
    std::string applied;
    c.onApplied = [&](const std::string &id) { applied = id; };

    // Mock: bundled packs switch, others refuse honestly.
    CHECK(i18n::switchLanguage(c, "fa", send, true));
    CHECK(sent.empty());
    CHECK(i18n::rtl());
    CHECK_EQ(applied, "fa");
    CHECK(!i18n::switchLanguage(c, "de", send, true));
    CHECK(!c.error.empty());
    CHECK_EQ(i18n::current().id, "fa");  // unchanged
    CHECK(i18n::switchLanguage(c, "en", send, true));
    CHECK(!i18n::rtl());

    // Live: setOption localization_target, language_pack_id, fetch.
    sent.clear();
    CHECK(i18n::switchLanguage(c, "ru", send, false));
    CHECK(sent.size() == 3);
    CHECK_EQ(sent[0].find("name")->asString(), "localization_target");
    CHECK_EQ(sent[0].find("value")->find("value")->asString(), "tdesktop");
    CHECK_EQ(sent[1].find("name")->asString(), "language_pack_id");
    CHECK_EQ(sent[2].tdType(), "getLanguagePackStrings");
    CHECK_EQ(c.switchingTo, "ru");
    // Bundled ru painted first.
    CHECK_EQ(i18n::tr("lng_context_reply_msg"), "Ответить");
    // The answer replaces it and is cached to disk.
    Json ans = parse(R"({"@type":"languagePackStrings","@extra":103,"strings":[
      {"@type":"languagePackString","key":"lng_context_reply_msg","value":{"@type":"languagePackStringValueOrdinary","value":"Ответ"}}]})");
    CHECK(i18n::applyFrame(c, ans, send));
    CHECK(c.switchingTo.empty());
    CHECK_EQ(i18n::tr("lng_context_reply_msg"), "Ответ");
    CHECK_EQ(i18n::tr("lng_settings_language"), "Language");  // cloud pack lacks it -> English
    i18n::Pack cached;
    CHECK(i18n::loadPackFromDisk("ru", cached));
    // Unknown extra: not consumed.
    CHECK(!i18n::applyFrame(c, parse(R"({"@type":"ok","@extra":999})"), send));
    // Live update for the current pack.
    CHECK(i18n::applyFrame(c, parse(R"({"@type":"updateLanguagePackStrings","localization_target":"tdesktop",
      "language_pack_id":"ru","strings":[{"@type":"languagePackString","key":"lng_cancel",
      "value":{"@type":"languagePackStringValueOrdinary","value":"Отменить"}}]})"), send));
    CHECK_EQ(i18n::tr("lng_cancel"), "Отменить");
    // Empty update -> refetch request.
    sent.clear();
    CHECK(i18n::applyFrame(c, parse(R"({"@type":"updateLanguagePackStrings","localization_target":"tdesktop",
      "language_pack_id":"ru","strings":[]})"), send));
    CHECK(sent.size() == 1 && sent[0].tdType() == "getLanguagePackStrings");
    // Error answer keeps the pack and reports.
    sent.clear();
    CHECK(i18n::switchLanguage(c, "de", send, false));
    int64_t deExtra = nextExtra;
    std::string errFrame = "{\"@type\":\"error\",\"code\":400,\"message\":\"LANG_PACK_INVALID\",\"@extra\":" +
                           std::to_string(deExtra) + "}";
    CHECK(i18n::applyFrame(c, parse(errFrame), send));
    CHECK(c.error.find("LANG_PACK_INVALID") != std::string::npos);

    // Language list request + answer.
    sent.clear();
    i18n::requestLanguageList(c, send);
    i18n::requestLanguageList(c, send);  // once
    CHECK(sent.size() == 2);
    CHECK_EQ(sent[1].tdType(), "getLocalizationTargetInfo");
    std::string listFrame = "{\"@type\":\"localizationTargetInfo\",\"@extra\":" +
                            std::to_string(c.listExtra) +
                            ",\"language_packs\":[{\"@type\":\"languagePackInfo\",\"id\":\"it\",\"name\":\"Italian\",\"native_name\":\"Italiano\",\"plural_code\":\"it\",\"is_official\":true}]}";
    CHECK(i18n::applyFrame(c, parse(listFrame), send));
    CHECK(c.listLoaded && c.languages.size() == 1);
    i18n::resetToEnglish();
    std::filesystem::remove_all(dir);
}

}  // namespace

int main() {
    testLookupAndFallback();
    testPlaceholders();
    testPluralRules();
    testDirection();
    testFormatting();
    testRequestShapes();
    testParsers();
    testCache();
    testLanguageList();
    testController();
    std::printf("localisation: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
