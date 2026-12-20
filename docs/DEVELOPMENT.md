# Telim — development notes

This file is the development log and status record for Telim. The
user-facing overview is the [README](../README.md).

- [Working on Telim](#working-on-telim) — build, tests, dev overrides,
  conventions
- [Premium batch 13](#premium-batch-13--premium-stars-boosts-business-payments-21-dec-2026)
  — the latest tranche; batches 12 to 1 follow it
- [Development history](#development-history) — the earlier phase
  reports, moved here verbatim from the README (16 Dec 2026), with
  correction notes where a claim turned out to be wrong

## Working on Telim

### Ground rules

- tdesktop (telegramdesktop/tdesktop, GPLv3) is a **behaviour reference
  only**. Nothing from it is copied; Telim is written fresh in its own
  conventions (`src/` layout below, `ui/fluid/` for Fluid components,
  `api/managers` + `apiwrap/` for TDLib requests, pure logic separated
  from CUI drawing so it can be unit-tested).
- UI follows the Telegram Fluid design kit (tokens, DESIGN_SYSTEM,
  COMPONENT_ACTIONS). New UI uses Fluid tokens through the CUI theme
  (`src/ui/fluid/theme.cpp`), never raw colours.
- Work lands as pull requests from feature branches.
- Code comments cite review notes such as `dialogs.md §5` or
  `history.md §2`. Those notes (`~/workspace/analysis/tdesktop-review/`)
  and the long-form `Telim-roadmap.md` live outside this repository.

### Build and test

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release          # add -DTDLIB_ROOT=... for live mode
cmake --build build -j
cd build && ctest -j2
```

Every test is a CTest target (`tests/test_*.cpp`); they are pure logic
tests and need no display or network. Each test target compiles the
sources it needs, so a full build recompiles shared sources several
times.

### Headless runs and screenshots

```sh
xvfb-run -a -s "-screen 0 1440x900x24" env CUI_SCREENSHOT=shot.png ./build/telim --mock
```

`--mock` seeds local demo chats (no network). Mock-only overrides open a
specific screen at startup for screenshots, e.g.
`TELIM_LOGIN_SCREEN=qr|phone|code|email|password|registration`,
`TELIM_DEBUG_COMPLETION=search|react|schedule|mute|…`,
`TELIM_DEBUG_CHATLIST=demo|menu|delete|leave|deletegroup`,
`TELIM_LANG=fa|ru|en` (see `main()`
in `src/main.cpp` for the full list). The theme is read from
`~/.config/telim/fluid.conf` (`dark=1` for dark screenshots).

## Premium batch 13 — Premium, Stars, boosts, business, payments (21 Dec 2026)

Branch `feature/premium-stars-business`, cut from `main` at `09c8d5f`
(after PR #18). Implements roadmap batch 13. tdesktop's
`settings_premium`, `settings_credits`, `gift_premium_box`, channel
boosts, `settings/business/*` and paid-reaction code were read as
behaviour reference only; no code copied.

**Design.** `src/ui/premium.{h,cpp}` is pure logic (json.h only):
parsed models, TDLib request builders, Star amount / price / opening
hours formatting and the browser hand-off URLs. `src/ui/premium_view.{h,cpp}`
holds the dialog state (`telim::premium::State`), the `@extra`-matched
response router (`applyFrame`) and the CUI dialogs. `main.cpp` hosts the
dialogs (`drawPremiumHost`) and carries out what they hand back: a URL
for the system browser, an invoice for the existing checkout
(`payments.h`), a receipt to show, a link to copy.

**Landed:**

- **Premium:** Premium dialog with status (badge when active), the
  feature list (`getPremiumFeatures`, a built-in list until it answers),
  subscription price per month from `getPremiumState` payment options.
  **Subscribing is an external hand-off:** the option's
  `payment_link` (InternalLinkType) is turned into an https URL with
  `getInternalLink(is_http=true)` and opened in the system browser;
  without a link (or in mock) `https://t.me/premium` opens. Telim never
  sees card data for Premium.
- **Gift codes:** check (`checkPremiumGiftCode`) and apply
  (`applyPremiumGiftCode`) with from / to / duration / date, used /
  for-someone-else states and friendly errors; `t.me/giftcode/<code>`,
  `telegram.me/giftcode/<code>` and `tg://giftcode?slug=` links open the
  box in-app instead of the browser; `messagePremiumGiftCode` has an
  "Open gift code" action.
- **Giveaways:** `messageGiveaway` / `messageGiveawayWinners` get a
  "Giveaway details" action (`getGiveawayInfo`: participating, not
  eligible and why, ended, won with the gift code or Stars, refunded).
  Admins see prepaid giveaways in the boosts dialog and can start one
  (`launchPrepaidGiveaway`: end date, only new members, public winners,
  extra prize; validated before sending).
- **Gift Premium with Stars:** options from
  `getPremiumGiftPaymentOptions` (Star-priced ones only), recipient =
  the open private chat, optional message; a short balance sends you to
  Buy Stars.
- **Stars:** balance (`starAmount` incl. nanostars), transaction history
  with All / Incoming / Outgoing (`getStarTransactions`, paging by
  `next_offset`, newest first, titled per `starTransactionType*`,
  refunds marked "Refund:"), live balance from `updateOwnedStarCount`;
  subscriptions (`getStarSubscriptions`) with Cancel / Renew
  (`editStarSubscription`) and Rejoin for expired channel subscriptions
  (`reuseStarSubscription`).
- **Buying Stars is an external hand-off:** packages from
  `getStarPaymentOptions`; choosing one asks TDLib for the
  `internalLinkTypeStarPurchase` https link and opens it in the browser
  (fallback `https://fragment.com/stars/buy`).
- **Paid reactions:** "Send Stars" on other people's channel posts:
  presets 1–2,500 plus a slider (max 10,000 per call), anonymous toggle,
  top senders from `paid_reactors`; sends
  `addPendingPaidMessageReaction` then
  `commitPendingPaidMessageReactions` at once (no undo window, unlike
  tdesktop); `BALANCE_TOO_LOW` opens Buy Stars. The paid total is kept on
  the message (`Message::paidReactionStars`).
- **Paid media:** `messagePaidMedia` reads "[Paid media, 25 Stars] caption" in
  history; "Unlock with Stars" opens the Stars checkout
  (`getPaymentForm` with `inputInvoiceMessage`, i.e. the existing
  payments flow).
- **Boosts:** chat menu "Boosts" for channels and groups: level,
  progress to the next level, premium subscribers, next-level features
  (`getChatBoostLevelFeatures`), copy boost link, Boost
  (`getAvailableChatBoostSlots` → free slot, else the soonest-expiring
  one not on cooldown → `boostChat`); admins get Boosters and Gift codes
  tabs (`getChatBoosts`).
- **Business** (Settings › Business): chat links list / create / edit /
  delete / copy; connected chatbot get / connect (by bot id, reply
  right) / disconnect; quick replies list / add / rename / delete
  (`updateQuickReplyShortcut*` keep the list current); greeting
  (shortcut + inactivity 7–365 days) and away (shortcut, always or
  outside opening hours, offline only) messages. Opening hours and
  location show on business profiles in the info panel ("Open now",
  one line per day, intervals across midnight and the week split
  correctly).
- **Payments:** `messageInvoice` reads "[Invoice] title"; "Pay" opens an
  invoice card then the existing checkout (Stripe / SmartGlocal card
  form, shipping and order info, saved info; see limits); "View receipt" for paid
  invoices (`getPaymentReceipt`). The checkout's provider page
  (non-native providers, 3-D Secure) is now an "Open payment page in
  browser" hand-off instead of a webview placeholder.
- Settings › Telegram Premium, Settings › Credits › Stars and the
  Business rows open these dialogs instead of disabled rows.
- History text for `messageGiveaway*`, `messagePremiumGiftCode`,
  `messageGiftedPremium`, `messageGiftedStars`, `messageGift`,
  `messagePaymentSuccessful`, `messageChatBoost`.
- Dev hook `TELIM_DEBUG_PREMIUM=<premium|giftcode|giveaway|stars|
  subscriptions|buystars|paidreaction|paidmedia|boosts|business|chatbot|
  quickreplies|greeting|away|giftpremium|launchgiveaway|invoice|receipt>`
  opens the dialog over mock data (`premium::seedMock`).

**Tests:** `tests/test_premium_stars.cpp` (CTest `premium_stars`, 311
checks): every request shape above, parsing of premiumState /
features / gift code info / giveaway info / star transactions /
subscriptions / payment options / paid reactors / boost status, list and
slots / level features / business links / connected bot / quick replies
/ opening hours / invoice and paid media; Star amount and price
formatting; hand-off and link URLs (and refusal of non-http ones); boost
slot choice; state transitions (requests sent once, answers consumed by
`@extra`, unknown `@extra` ignored, observed updates not consumed,
BALANCE_TOO_LOW → Buy Stars, mock never sends); menu entries for
invoices, paid media, giveaways, gift codes, paid reactions and boosts;
`messageContentText` for the new content types; every debug value.
Mock build: 56/56 CTest suites pass.

**Screenshots** (mock, 1440x900, `TELIM_DEBUG_PREMIUM`, build dir
`shots/batch13/`): premium, giftcode, stars, stars_dark, paidreaction,
boosts, business (chat links), invoice. Fixed from them: the ⭐ emoji
has no glyph in the UI font, so the star is drawn as an icon and amounts
say "Stars"; Stars action buttons no longer truncate; "You (you)" in top
senders.

**Hand-offs (not in-app):** Premium subscription, buying Stars, and
card entry for non-Stripe/SmartGlocal providers and 3-D Secure all open
the browser. Telim does not see whether the browser purchase finished;
the new balance / Premium state arrives through TDLib updates.

**Limits / not verified:**

- Nothing was run against a live Telegram account: every live request
  shape is checked against td_api.tl (1.8.72) only.
- The Stripe / SmartGlocal HTTPS tokenisation clients from the payments
  tranche are still not wired (card validation and credential JSON
  exist); until they are, a Stripe / SmartGlocal card payment cannot be
  completed live (those providers have no page to hand off to).
- The fallback Stars URL (`fragment.com/stars/buy`) and the
  `t.me/premium` fallback are public pages, not deep links into a
  checkout.
- Paid reactions commit immediately; there is no undo window, and the
  reaction chip row does not show a ⭐ chip yet (the total is on the
  message and in the dialog).
- The connected-bot picker takes a numeric bot id (no username search),
  and the bot gets reply + read rights only.
- Quick replies: list / add (single text message) / rename / delete;
  editing a shortcut's messages, media messages and "/" completion in
  the composer are not done (the matcher `matchQuickReplies` exists and
  is tested).
- "Open now" uses the device's UTC offset, not the business's time
  zone (no tz database lookup).
- Stars gifts (`messageGift`, sending gifts) are shown as text only;
  gift sending, upgrades and transfers are not built.
- Giveaway launch covers prepaid giveaways only; buying a new giveaway
  is a payment-form flow not built here.

## Calls batch 12 — 1:1 voice and video calls on tgcalls (20 Dec 2026)

Branch `feature/calls-tgcalls`, cut from `main` at `93fc1c8` (after
PR #17). Implements roadmap batch 12 (calls media). tdesktop's
`calls/` module was read as behaviour reference only (call states,
panel layout, rating, debug info); no code copied.

**Engine choice.** Telegram's call protocol (signalling, encryption,
reflectors, WebRTC transport) is only implemented by tgcalls. The earlier
own RTP/SRTP media foundation (PR #6) cannot talk to official clients, so
batch 12 puts calls behind a `CallEngine` seam (`src/calls/engine/`)
with two backends:

- **tgcalls** — linked as a library when built with
  `-DTELIM_WITH_TGCALLS=ON`; registers `InstanceV2Impl`,
  `InstanceV2ReferenceImpl` and `InstanceV2CompatImpl` and advertises
  their library versions (newest first) in `callProtocol`.
- **mock** — deterministic, plays the remote peer locally; used by
  `--mock`, screenshots and every unit test.

**Pins and licences** (all linked as libraries, nothing copied into the
tree; the build list in `cmake/tgcalls.cmake` is Telim's own):

| Component | Pin | Licence |
|---|---|---|
| tgcalls | `dfd598e4397bd152e6a7910b535607a62de3abf6` (tdesktop dev's pin) | LGPL-3.0 |
| tg_owt (WebRTC) | `b0f60203a4348eb4062346a18276170a499f9234`, audio backends on, PipeWire loaded at runtime | BSD-3-Clause (+ bundled third-party licences) |
| rnnoise | `v0.1.1` | BSD-3-Clause |

tgcalls is built without `v2_4_0_0/` (legacy signalling no registered
version uses), the SVT-AV1 encoder, VideoToolbox sources and its own
unit tests.

**LGPL relinking.** A distributed Telim binary with tgcalls statically
linked must let users relink against a modified tgcalls: ship Telim's
object files alongside, or build with `-DTELIM_TGCALLS_SHARED=ON` so
tgcalls is a shared library.

**Building the call engine:**

```sh
# tg_owt (needs libjpeg, libopus, libvpx, libopenh264, libdav1d, libyuv,
# libsrtp2, libssl, X11 (Xcomposite/Xdamage/Xrandr/Xtst...), libpulse,
# libasound, libpipewire-0.3, glib, libdrm/gbm/egl dev packages)
git clone --recursive https://github.com/desktop-app/tg_owt.git
git -C tg_owt checkout b0f60203a4348eb4062346a18276170a499f9234 && git -C tg_owt submodule update --init --recursive
cmake -S tg_owt -B owt-build -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DBUILD_SHARED_LIBS=OFF -DTG_OWT_BUILD_AUDIO_BACKENDS=ON \
    -DTG_OWT_DLOPEN_PIPEWIRE=ON -DCMAKE_POSITION_INDEPENDENT_CODE=ON
ninja -C owt-build
# tgcalls + rnnoise sources at their pins, then:
cmake -S Telim -B build-tgc -DCMAKE_BUILD_TYPE=Release -DTELIM_ENABLE_TDLIB=OFF \
    -DTELIM_WITH_TGCALLS=ON -Dtg_owt_DIR=$PWD/owt-build \
    -DTELIM_TGCALLS_DIR=$PWD/tgcalls -DTELIM_RNNOISE_DIR=$PWD/rnnoise
```

Without `TELIM_TGCALLS_DIR` / `TELIM_RNNOISE_DIR` CMake fetches both at
their pins. If tg_owt is not found the build continues with the mock
engine only: in normal mode a call attempt says that this build has no
tgcalls engine instead of pretending to connect.

**Landed:**

- `calls/engine`: `CallEngine` interface, mock and tgcalls backends;
  device lists over PulseAudio/PipeWire, V4L2 cameras and X11 screens;
  speaker test tone and microphone check with permission-aware errors.
- **Audio device fallback:** the tgcalls backend passes its own
  `Descriptor::createAudioDeviceModule`. It tries the platform device
  (PulseAudio / PipeWire's Pulse server, ALSA inside WebRTC) and keeps
  it when it initialises and lists a device; otherwise it falls back to
  tgcalls' `FakeAudioDeviceModule` (silence in, output discarded) with a
  log line. Before this, a machine with no sound server aborted in
  WebRTC's `adm_helpers.cc` (`Check failed: 0 == adm->Init()`).
  `TELIM_CALLS_FAKE_AUDIO=1` forces the silent device.
- `calls/call_controller`: `createCall` / `acceptCall` with a
  `callProtocol` listing the engine's versions, `updateCall` state
  machine, `callStateReady` parsing (servers, key, negotiated version) →
  engine start, signalling both ways (base64), discard → debug info /
  log / history / rating, busy handling.
- `ui/call_panel`: Fluid 1:1 panel for incoming, outgoing, active,
  video and ended + rating; emoji key fingerprint; devices section;
  screen share; call buttons in the chat header, inspector and profile.
- **Minimised call bar:** "Minimise" folds a live call into a slim
  accent bar (peer, timer, mute, open, hang up); ringing and the ended /
  rating card always show the full panel.
- **Incoming ringtone:** a generated ring (two soft 660/880 Hz bursts,
  1 s) repeated every 3 s while an incoming call rings, through
  PulseAudio at the notification volume. No sound files are shipped.
- **Call entries in chat history and the chat list:** `messageCall` is
  described as "Call (3:12)", "Video call (1:02:05)", "Missed call",
  "Declined call" or "Failed call" with a phone / camera emoji instead of
  "[Call]".

**Tests:** `calls_engine` (engine seam, controller state machine,
`callStateReady` parsing, signalling, devices; with tgcalls built it
also starts and stops a real tgcalls instance, including with the forced
silent audio device); `notify_settings` gains ring-tone checks;
`polls_threads` gains `messageCall` descriptions. Mock build: 55/55 CTest
suites pass.

**Limits / not verified:**

- No call against a live Telegram account was made: interop with
  official clients is untested (needs TDLib credentials and a second
  account).
- Group calls / video chats remain UI-only (panel, top bar, settings,
  invite boxes on mock data); no group-call engine is wired.
- The silent fallback device means a machine without audio still
  connects but neither hears nor sends sound.
- Emoji in the call rows and the key fingerprint need a colour emoji
  font (`fonts-noto-color-emoji`).
- The call entry is a text row (icon + label + duration), not a
  dedicated bubble with a call-back button yet.
- Screen sharing needs X11; Wayland screen capture through the portal is
  not wired.

## Localisation batch 11 — string table, language packs, RTL (20 Dec 2026)

Branch `feature/localisation-rtl`, cut from `main` at `f4e4c80` (after
PR #16). Implements roadmap batch 11 (gap report §5 batch 11). TDLib
names were checked against `td_api.tl`; tdesktop was read as behaviour
reference only (its `lang/` module, the Settings › Language box and its
RTL layout); no code copied. RTL uses CUI 1.5's own support (container
`direction`, `CUI_TEXT_SHAPING` for Arabic-script shaping and Unicode
bidi); nothing of it is reimplemented.

**Layout:** `src/ui/i18n.{h,cpp}` (namespace `telim::i18n`) is pure
logic: the string table, plural rules, text direction, locale
formatting, language-pack requests / parsers / disk cache and a small
controller. `src/ui/i18n_en.inc` holds the built-in English table;
`src/ui/i18n_packs.cpp` the bundled Persian and Russian sample packs.
They build as the static library `telim_i18n`, which CMake links into
the app and every test executable (a loop at the end of
`CMakeLists.txt`), since the shared screens now call `tr()`.

**String table:** `tr("key")`, `tr("key", {{"name", v}})` for
`{placeholders}`, `trn("key", count)` for plurals (fills `{count}` with
localized digits) and `trc()` for a `const char *` that stays valid
until the pack changes. Lookup order: current pack → built-in English →
the key itself (never blank; an empty value also falls back). Keys use
the tdesktop cloud names (`lng_…`) where Telim knows them, so a
`tdesktop` pack fills them directly; Telim-only strings use `telim_…`
and always come from English unless a bundled pack has them. A pack
may also carry tdesktop's `key#one` / `key#few` plain plural form.
Plural rules (CLDR, integers): en and Germanic/Romance one/other; fr,
pt, fa, hi (0 and 1 are "one"); ru/uk/be and pl (one/few/many); cs/sk;
ar (zero/one/two/few/many/other); he (one/two/other); ja/ko/zh/id/vi/th
(other).

**Converted screens:** chat list (search, filter tabs, sections,
archived band, empty / search states, draft and typing previews, date
column), chat and message context menus, history (day pills, unread
bar, forwarded / reply headers, poll actions, Not sent — Retry,
statuses, selection bar, reply / edit strips, in-chat search), composer
(placeholders, tooltips, disabled bars), the rail, list heading, stories
strip header, inspector titles and section header, status footer,
header presence words, Settings main and every settings screen title,
the Settings dialog chrome and the new Language screen. **Not converted
yet** (English in every language): the remaining settings screens'
bodies, info panes, boxes (A/B/C), admin, payments, passport, wallet,
calls, media viewer, editor, stories viewer, IV, login and setup, toasts
outside the converted screens, and message service texts. Converting
them is mechanical (`i18n::trc("telim_…")` plus an English entry).

**Cloud language packs:** `switchLanguage` (live) sends
`setOption localization_target = "tdesktop"`, `setOption
language_pack_id = <id>` and `getLanguagePackStrings(id, [])` (all
strings); for a custom pack with a `base_language_pack_id` the base pack
is fetched too and fills the keys the custom pack lacks. The answer
becomes the current pack and is cached to
`~/.config/telim/langpacks/<id>.pack` (a small tab-separated format,
ids sanitised). `updateLanguagePackStrings` for the current pack and
target is applied live (empty list → refetch) and re-cached. The
language list is `getLocalizationTargetInfo(only_local = false)` the
first time the Language screen opens (live), with Telegram's official
list built in (29 languages with native names) as the first paint and
the mock list. `synchronizeLanguagePack` and `getLanguagePackInfo`
have request builders and shape tests but no caller yet (TDLib keeps
the current pack in sync itself). At startup the saved choice
(`language` in settings.conf; pre-batch-11 names such as
"Persian (Farsi)" map to codes) paints from the cache or the bundled
pack at once; live mode fetches the cloud pack on the first update
batch. Missing keys in any pack fall back to English.

**Settings › Language** (Fluid): Show Translate Button switch (the
batch-10 `translate_bar` setting) and a Translation settings row that
opens Settings with the batch-10 translation controls highlighted;
Persian digits switch (shown while the UI is Persian); a language
search (name, native name, code prefix); the official languages as list
rows (native name, English name under it, the current one selected with
"Current"). A click switches immediately — `tr()` reads the current pack
every frame and caches (history rows, CUI component strings) key on
`i18n::revision()`, so no restart. In mock mode English, Persian and
Russian switch (bundled packs); other languages show "This language
downloads from Telegram; connect to switch to it." The old ten-name
language select on Settings main is replaced by a row to this screen.

**RTL:** `CUI_TEXT_SHAPING` is on (CMake forces the CUI option).
When the pack is RTL (`is_rtl`, or fa / ar / he / ur / ps / ckb / yi /
dv / ug / sd) the root container gets `CUI_DIRECTION_RTL`; CUI then
mirrors rows, columns, splits, lists, tabs, menus and dialogs
(rail on the right, chat list next to it, inspector on the left,
composer controls swapped, switches mirrored). The history canvas is
custom-drawn, so `history_view` mirrors each laid-out row itself
(`mirrorRow`: positions flip, corner radii swap, chevrons swap, text is
not reversed): own bubbles on the left, avatars on the right, as
Telegram does. **Per-message direction:** the first strong character of
the text (neutral text follows the UI) decides each message's
direction in any UI language: its lines align to that start edge and
the time / ticks sit at the end edge, so English in a Persian UI and
Persian in an English UI both read correctly; CUI resolves the bidi
order of each line (first-strong paragraph) and shapes Arabic script.
Fonts: Vazirmatn (fonts-vazirmatn) or Noto Sans Arabic / Naskh, else
DejaVu Sans, is added as a fallback to the body, medium and display
roles; Noto Sans Hebrew / DejaVu / FreeSans for Hebrew; with none
installed a warning goes to stderr and those glyphs draw as boxes.
CUI's own component strings (date pickers, calendars) follow the pack
through `cui_set_strings`.

**Locale formatting:** clock times, chat-list dates (time today,
"Yesterday", short weekday this week, dd.mm.yy), day pills ("Today,
December 20" / "امروز، ۲۰ دسامبر" / "Сегодня, 19 декабря"), dates with
pack month names (genitive in ru), relative times ("5 minutes ago",
"yesterday at 14:05"), number grouping per language (`,` en, narrow
no-break space ru/fr/pl…, `.` de/es/it…, `٬` fa/ar) and compact counts.
Persian digits (۰–۹) are an option for Persian (default on; stored as
`persian_digits`); Arabic keeps Western digits. The calendar stays
Gregorian.

**Mock / debug hooks:** `TELIM_LANG=<code>` overrides the saved
language for one run (not persisted); `TELIM_DEBUG_SETTINGS=language`
opens the Language screen; `TELIM_DEBUG_MIXED=1` adds Persian, Arabic,
Hebrew and mixed Persian/English sample messages to the open chat.

**Tests:** `tests/test_localisation.cpp` (CTest `localisation`, 235
checks): lookup, English fallback for missing / empty keys, bundled
packs, placeholders, plural rules (en, fa, ru, uk, ar, fr, pl, he, ja),
`trn` in en / ru / fa / a cloud-shaped Arabic pack, `key#few` plain
plurals, direction detection (Persian, Arabic, Hebrew, Cyrillic, CJK,
mixed, digits, emoji, RLM, invalid UTF-8), RTL language codes, digits /
number / compact / date / list-date / day-pill / relative formatting in
en, ru and fa, request shapes (`getLocalizationTargetInfo`,
`getLanguagePackStrings`, `setOption language_pack_id`,
`synchronizeLanguagePack`, `getLanguagePackInfo`), parsers
(`localizationTargetInfo`, ordinary / pluralized / deleted strings,
`updateLanguagePackStrings` for this pack, another pack, another target
and the empty refetch case), the disk cache (round trip with escapes,
path sanitising) and the controller (mock switch / refusal, live
request sequence, answer → current pack + cache, error answer, update,
list request once). Existing suites unchanged: ctest 54/54.

**Screenshots:** `shots/batch11/` in the build tree (1440x900, mock):
`language-screen` (English), `language-screen-fa` (Persian, RTL),
`fa-chatlist-history` (Persian UI, chat list + history with mixed
messages), `ru-history`, `mixed-direction-en` (English UI with
Persian / Arabic / Hebrew / mixed messages), `fa-dark-rtl`.

**Limits:**
- Live paths are untested against Telegram (no account in the sandbox):
  the cloud pack download, the server language list, live updates, and
  whether TDLib needs `language_pack_database_path` set for packs to
  persist on its side (Telim keeps its own cache either way). Key names
  are tdesktop-style but were not checked against a live `tdesktop`
  pack; a key Telim names differently simply stays English.
- Text fields keep left-to-right typing and caret (CUI 1.5 has no RTL
  editing): the composer's placeholder and layout mirror, typed Persian
  is shaped but the caret moves left to right.
- CUI shaping is static text only and experimental per CUI's docs
  (no explicit bidi embeddings / isolates; the shaper is an OpenType
  subset).
- Custom-drawn pieces outside the history rows (media viewer, editor,
  charts, the round composer buttons' icons) do not mirror.
- Many screens are not converted (list above).
- Persian dates use the Gregorian calendar with Persian month names
  (no Solar Hijri).

## Translate + bots batch 10 — translation, transcription, sponsored messages, bots (19 Dec 2026)

Branch `feature/translate-bots`, cut from `main` at `1ddb8dd` (after
PR #15). Implements roadmap batch 10 (gap report §5 batch 10 and §3.17
inline bots / bots). TDLib names were checked against `td_api.tl`;
tdesktop was read as behaviour reference only (translate bar,
transcribe button, sponsored messages, bot start / about / menu button,
inline results); no code copied.

**Layout:** `src/ui/msg_extras.{h,cpp}` (namespace `telim::msgx`) holds
translation, transcription and sponsored messages; `src/ui/bots.{h,cpp}`
(namespace `telim::bots`) holds the bot pieces. Both follow the usual
split: pure helpers, request builders and a frame router that are unit
tested, draw functions that return actions, and main.cpp sends the
requests through a `Sender` (mock mode sends nothing). The history view
gained hooks instead of knowing about either module:
`HistoryState::messageExtras` (translated text, transcription state per
bubble), `aboveComposer` (sponsored card, inline results),
`composerLeading` (bot menu button), `composerOverride` (Start button),
`listOverride` (bot info card), `botCommands` (the "/" popup) and
`keyboardsEnabled` (bot buttons pressable in the mock bot chat);
`HistoryAction` reports `transcribeMessageId` /
`transcriptToggleMessageId`.

**Translation:** TDLib reports no message language, so the chat
language is guessed locally (`detectLanguage`: script first — Persian
vs Arabic by the Persian-only letters, Ukrainian vs Russian by its
letters, CJK, Hebrew, Greek, Thai, Devanagari, Georgian, Armenian —
then common words and accents for English / Spanish / German / French /
Italian / Portuguese; "" when unsure) over the 20 newest incoming texts.
The bar shows only when the server marks the chat `is_translatable`
(from `chat`, `updateNewChat`, `updateChatIsTranslatable`), the bar
setting is on, and the guessed language is known, differs from the
target and is not in the don't-translate list. Translate requests
`translateMessageText` (tone "") for the 40 newest incoming messages
with text in another language, then for new ones as they arrive; the
bubbles draw the result (captions too) and fall back to the original
while pending or after an error. The bar's menu: Choose another
language (a picker; per-chat target), Don't translate <language>
(saved to the list), Hide (`toggleChatIsTranslatable` false). Settings
(main screen, next to the interface language): Translate chats switch,
Translate to language, Do not translate (checkbox list); stored locally
as `translate_bar`, `translate_to`, `translate_skip`. The existing
message-menu Translate box now opens on the user's language and shares
the don't-translate list.

**Transcription:** voice messages get an "Aa" button right of the
waveform, round videos one under the circle (round videos now draw as
200 px circles with the duration at the bottom). A click sends
`recognizeSpeech`; the state comes from `speech_recognition_result` in
`updateMessageContent`, `updateNewMessage` and history pages:
Pending (partial text + "…"), Text (shown under the media; the button
and a click on the text collapse / expand it, the state survives later
updates) or Error (red line). An error answer to `recognizeSpeech`
(e.g. `PREMIUM_ACCOUNT_REQUIRED`) shows "Transcription needs Telegram
Premium (this week's free tries are used up)".
`updateSpeechRecognitionTrial` is kept; when the free tries are used up
and the message is longer than the trial limit, the error is shown
without a request.

**Sponsored messages:** `getChatSponsoredMessages` once per channel per
session. The first one draws as an incoming-style card above the
composer (after the newest post) with an "Ad" / "Recommended" pill, the
title, text and the button; it is marked viewed once with
`viewMessages` (the documented way for sponsored messages — this TDLib
has no `viewSponsoredMessage`). The button sends
`clickChatSponsoredMessage` and opens the sponsor link after a
confirm. The ⋯ menu: About this ad (advertiser info + additional info),
Hide (this session only; hiding ads for good is a Premium feature the
server decides), Report (`reportChatSponsoredMessage`: the server's
option list, then Ok / ads hidden / Premium required).

**Bots:** a bot chat asks `getUserFullInfo` once and reads `bot_info`
(description, short description, commands, menu button);
`updateUserFullInfo` refreshes it. An empty bot chat shows the "What
can this bot do?" card instead of the list and a Start button instead
of the composer; Start sends `sendBotStartMessage` with the pending
start parameter. Start links (`t.me/<bot>?start=…`,
`telegram.me`, `tg://resolve?domain=…&start=…`) clicked in messages
open the bot chat (known bot: directly; otherwise `searchPublicChat`)
and show Start, which sends the parameter once. The menu button left of
the field: a web-app button (`botMenuButton` with a url) opens an "Open
Mini App?" confirm that says the app opens in the browser without
Telegram features (no web view); a bot with commands and no web app
shows Menu, which types "/". Typing "/" in a bot chat shows the command
list above the composer (click or Tab inserts "/command "). Reply
keyboards are a grid of equal-width keys under the list (web-app /
location / phone keys marked); inline keyboard buttons show their kind
in the corner (link, switch-inline, copy). Callback buttons send
`getCallbackQueryAnswer`; the answer is a toast, an alert dialog
(`show_alert`) or a url confirm; no answer in time is a "The bot didn't
respond" toast. Url / web-app buttons confirm before opening (they used
to copy the link). Switch-inline puts "@bot query" into the composer.

**Inline mode:** "@username " followed by a query in any chat opens the
results panel above the composer: the username is resolved once with
`searchPublicChat` (not a user: "No bot with this username supports
inline mode"), then `getInlineQueryResults` after the 400 ms debounce,
one request per query, cached per query; Load more requests
`next_offset` and appends; Esc / ✕ closes the panel for that draft; a
click sends `sendInlineQueryResultMessage` and clears the draft. Errors
only clear the loading state. The panel's switch button
(`inlineQueryResultsButton`) only says to open the bot's chat.

**Fixes on the way:** inline article results without a url were dropped
(the url is optional in `td_api.tl`); `test_inline_bots` now expects
them kept and a title required. The old `TELIM_DEBUG_TRANSLATE=1`
(translate box on Alice's message) only fires for `1` now.

**Tests:** `tests/test_translate_bots.cpp` (CTest `translate_bots`, 228
checks): language guesses for 14 scripts / languages and the unsure
cases (short, digits, emoji, invalid UTF-8, ties), chat language from
incoming messages, list encoding; translate requests; bar rules
(unknown flag, same language, don't-translate, bar switch,
`updateChatIsTranslatable`, `updateNewChat`, Show original stays,
per-chat target); the live translate flow (which messages are
requested, answers and errors by @extra, show original, another
language, a failing sender) and mock results; speech results, the full
transcription flow (pending → partial → text, collapse / expand kept
across updates, round video from `updateNewMessage`, history pages,
error answer, trial) and mock; sponsored requests, parsing (text and
photo ads), view-once, hide, error answer, the report flow and mock;
start links (t.me / telegram.me / tg://resolve, encodings, invalid
usernames, invite links); bot requests, `bot_info` parsing,
`updateUserFullInfo`, the "/" suggestions; Start (empty chat, start
parameter, known / unknown bot, unknown username) and the mock echo
with keyboards; callback answers (toast, alert, url, empty, error,
mock); inline mode (resolve once, debounce, one request per query,
cache, paging with appended results, errors, a non-bot username, Esc
for this draft, mock paging). ctest 53/53.

**Dev overrides (mock):** `TELIM_DEBUG_TRANSLATE=bar|on|message` (the
Spanish mock channel with the bar / translated / the message Translate
box), `TELIM_DEBUG_TRANSCRIBE=pending|done|error` (Mia's voice message
and round video), `TELIM_DEBUG_SPONSORED=1` (the channel's ad),
`TELIM_DEBUG_BOT=start|menu|commands|keyboard|alert|inline` (the mock
bot: info card + Start, web-app menu confirm, "/" popup, reply keyboard,
callback alert, and "@telimhelperbot cats" in Alice's chat). Mock data:
a Spanish channel marked translatable with four posts and an ad, a bot
with a description, five commands and a web-app menu button, and a
chat with a voice message and a round video.

**Screenshots:** `shots/batch10/` in the build tree (light 1440x900:
translate-bar, translate-on, translate-message, transcribe-pending,
transcribe-done, transcribe-error, sponsored, bot-start, bot-menu,
bot-commands, bot-keyboard, bot-alert, bot-inline, settings-translate;
dark: bot-keyboard-dark).

**Limits:** every live path is untested against Telegram (request-shape
tests and mock mode only): `translateMessageText`,
`toggleChatIsTranslatable`, `recognizeSpeech` and its updates,
`getChatSponsoredMessages` / `viewMessages` / `clickChatSponsoredMessage`
/ `reportChatSponsoredMessage`, `getUserFullInfo` bot info,
`sendBotStartMessage`, `getCallbackQueryAnswer`, `searchPublicChat` +
`getInlineQueryResults` + `sendInlineQueryResultMessage`. The chat
language is a local guess (TDLib gives none), so the bar can be missing
for languages the guesser does not know (it covers the scripts above
and six Latin-script languages) or for short chats. Translation covers
the 40 newest incoming messages and new ones, not older pages scrolled
into later. Sponsored messages show only the first ad, above the
composer rather than inside the list, without the sponsor photo or
media, and Hide lasts for the session. Inline results are a list
(titles, descriptions, a type icon): no thumbnails, no photo / GIF grid,
no location sharing for location-based bots, and the switch-to-PM
button does not open the bot. Web apps / Mini Apps open in the browser
without the Telegram bridge. `callbackWithPassword`, request-* keyboard
buttons (phone, location, users, chats, polls) and games are not
handled. The "/" popup lists the private bot's commands only (no group
bot commands via `getCommands`). Rating a transcription
(`rateSpeechRecognition`) is not offered.

## Notifications batch 9 — notifications and settings fill-in (19 Dec 2026)

Branch `feature/notifications-settings`, cut from `main` at `e33ba64`
(after PR #14). Implements roadmap batch 9 (gap report §3.12 settings,
§3.21 platform). TDLib names were checked against `td_api.tl` (the copy
the earlier batches used); tdesktop was read as behaviour reference
only (window/notifications_manager, settings_notifications,
settings_advanced, local storage box, proxy box, folders); no code
copied.

**Layout:** `src/platform/notifications.{h,cpp}` is the D-Bus client
for `org.freedesktop.Notifications` (pure body encoders and parsers
plus `NotificationBus`). It reuses the MPRIS wire code in
`src/media/mpris.{h,cpp}` (message build/parse, `Reader`, bus address,
EXTERNAL auth); `dbus::connectSessionBus` is now shared instead of
private to MPRIS. `src/platform/notify_center.{h,cpp}` is the policy
(what to notify, grouping, actions, request builders, DND maths).
`src/media/notify_sound.{h,cpp}` generates and plays the tone.
`src/ui/settings_extra.h` + `settings_extra.cpp` (pure parsers,
request builders, frame routing, mock data) and
`settings_extra_view.cpp` (CUI screens) fill in the settings; the
existing `src/ui/settings.cpp` screens call into them. main.cpp owns
the bus and the centre, routes frames (answers consumed, updates
observed) and turns bus events into actions.

**Desktop notifications:** `Notify(susssasa{sv}i)` with app name
Telim, icon `telim`, actions `default` (Open), `read` (Mark as read)
and Reply, and the hints `desktop-entry=telim`, `category=im.received`,
`urgency=1` (byte) and `suppress-sound=true` (Telim plays its own
tone). The handshake subscribes to `ActionInvoked`,
`NotificationClosed` and `NotificationReplied` with `AddMatch` and asks
`GetCapabilities`; when the server lists `inline-reply` (KDE Plasma)
the Reply action becomes `inline-reply` with
`x-kde-reply-placeholder-text`, and the typed text is sent with
`ApiWrap::sendText` (replying to the newest notified message) and the
chat is marked read; elsewhere Reply opens the chat. One notification
per chat: a newer message replaces it in place (`replaces_id`, "3 new
messages" + the latest line); `updateChatReadInbox` past the last
notified message, opening the chat with the window visible, Mark as
read (`viewMessages` with `messageSourceNotification`, `force_read`)
or a server close all close it (`CloseNotification`, deferred until
the server id arrives when needed). With no session bus (or a refused
auth) the client stays off and every call is a no-op; the reason is
printed once.

**Policy:** nothing for own messages, Saved Messages, a message already
read, or the chat that is open while the window is visible and not
minimised. Per-chat settings keep TDLib's `use_default_*` flags
(observed from `updateNewChat` / `updateChatNotificationSettings`;
Session's flattened mute is the fallback in mock mode); "use default"
falls back to the scope (private / groups / channels) from
`getScopeNotificationSettings` (asked once after login) and
`updateScopeNotificationSettings`. A mention notifies a muted chat
unless mention notifications are disabled. Preview: the app-wide
"show sender" / "show text" switches, then the chat's or scope's
`show_preview`; with both hidden the notification says "You have a new
message". Sound: the app switch and `sound_id` 0 (silent) at chat or
scope level.

**Sound:** Telim ships no Telegram sounds. The default tone is
generated (E6 then A6 sine notes, 0.32 s, 48 kHz mono, soft attack and
decay) and played through `libpulse-simple` on a detached worker
thread at the master volume; overlapping tones are dropped. Settings →
Notifications has Play test sound and Send a test notification.

**Do not disturb:** Settings → Notifications: 1 hour, 8 hours, until
tomorrow (09:00 local time the next day) or a custom number of minutes;
stored locally (`dnd_until`) and shown as "Notifications paused for 25
min / until tomorrow 09:00" with Resume. Per-chat mute presets (1 h,
8 h, 1 day, 7 days, forever, unmute) build `setChatNotificationSettings`
(forever = INT32_MAX). Scope switches (on/off, preview, mentions) send
`setScopeNotificationSettings`. Exceptions
(`getChatNotificationSettingsExceptions` per scope) list chats with
their own settings, with 1h / 8h / Mute / Unmute / Remove exception
(reset to every default).

**Data and storage:** Storage usage (`getStorageStatisticsFast` +
`getStorageStatistics` with 20 chats): total, a meter against the
cache limit, a donut and rows by file type, and the largest chats.
Clear cache asks first (inline warning + Cancel / Clear cache), then
`optimizeStorage` (size/ttl/count/immunity 0, deleted-file statistics
returned and reported as "Cleared 1.2 GB (2841 files)"). Keep media (1
week / 1 month / 3 months / forever) and the maximum cache size send
`optimizeStorage` with the ttl / size limit. The download folder is a
typed path with a check (exists and writable, else Downloads is used).

**Auto-download:** `getAutoDownloadSettingsPresets`; per network type
(Wi-Fi / mobile / roaming / other) an on/off switch, Low / Medium /
High / Custom, photo / video / file size sliders and the preload and
less-data-for-calls switches; every change sends
`setAutoDownloadSettings` with that network type. Initial values are
Telegram's usual split (medium on Wi-Fi, low on mobile, off while
roaming) because TDLib has no getter for the current settings.

**Proxy:** `getProxies`, a Use proxy switch (`enableProxy` /
`disableProxy`), per proxy Use, Check (`pingProxy`, shown in ms or
Unavailable) and Remove (`removeProxy`), and an Add form for MTProto
(server, port, secret) or SOCKS5 (server, port, optional user and
password) with validation, plus `tg://proxy` / `tg://socks` /
`t.me/proxy|socks` links (`addProxy` with `proxy` + `comment`).
HTTP proxies are parsed and shown; web proxies are not listed.

**Chat folders:** the list follows the server order
(`updateChatFolders`), with Edit, Move up / Move down
(`reorderChatFolders` with `main_chat_list_position`) and Delete. The
editor (`createChatFolder` / `editChatFolder`) has the name (1–12
characters), included chat types, included chats (add by name,
remove), excluded types, and — for existing folders — invite links
(`getChatFolderInviteLinks`, `createChatFolderInviteLink` with the
folder's groups and channels, `deleteChatFolderInviteLink`).
Recommended folders (`getRecommendedChatFolders`) can be added in one
click.

**Appearance (new screen):** Theme System / Light / Dark. System reads
the freedesktop portal (`org.freedesktop.portal.Settings.ReadOne
org.freedesktop.appearance color-scheme`, re-read every minute) and
falls back to `GTK_THEME` (`:dark` / `-dark`), else light. Density,
text size 80–150 % (CUI `font_scale`, with a preview line), reduce
motion. Chat background: the account's backgrounds
(`getInstalledBackgrounds`; td_api.tl has no `getBackgrounds`) applied
with `setDefaultBackground`, or a solid colour / two-colour gradient
(`setDefaultBackground` with `backgroundTypeFill`). Locally the chat
column draws the fill colours as a generated texture; pattern and
photo wallpapers are drawn as their fill colours only (a photo
wallpaper without colours keeps the default). Choosing a Fluid
wallpaper on Settings clears the custom background and vice versa.

**Fixes on the way:** MPRIS failed against a real `dbus-daemon`
("unexpected reply to RequestName") because the bus's NameAcquired
signal arrives between the replies; the handshake now skips signals
while it waits for a reply.

**Tests:** `tests/test_notify_settings.cpp` (CTest `notify_settings`,
338 checks): Notify / Close / AddMatch / ReadOne body encodings decoded
field by field (alignment of `as` and `a{sv}`, empty arrays, every
hint type), the signal / reply parsers (wrong interface rejected,
`v(u)` and `v(v(u))` colour scheme), a full fake-bus round trip on a
socketpair (auth, Hello + NameAcquired, three AddMatch,
GetCapabilities with inline-reply, Notify then replace with
`replaces_id`, ActionInvoked / NotificationReplied / NotificationClosed
for our ids only, CloseNotification, close before the id is known,
ReadOne), the no-bus and refused-auth paths, the whole notification
policy, grouping / close-on-read / action mapping, frame routing, DND
presets and labels (UTC+03:30), every request shape, the tone, and the
storage / auto-download / proxy / folder / background / exception
parsers, requests, routing and mock data. ctest 52/52.

**Verified against a real bus:** with `dbus-daemon --session` and
`dbus-monitor` in the sandbox, `TELIM_DEBUG_NOTIFY=1 ./telim --mock`
sends `GetCapabilities` and a `Notify` that dbus-monitor decodes as
`"Telim", 0, "telim", "Family Group", "This is how Telim notifications
look.", [default, Open, read, Mark as read, reply, Reply],
{desktop-entry: "telim", category: "im.received", urgency: byte 1,
suppress-sound: true}, -1`. There was no notification server on that
bus, so no popup was drawn and no action came back.

**Dev overrides (mock):** `TELIM_DEBUG_SETTINGS=notifications|storage|
autodl|proxy|folders|folder-edit|appearance|notify-exceptions` opens
that screen (sub-screens open over their parent; folder-edit edits the
Work folder). `TELIM_DEBUG_NOTIFY=1` fires one sample notification from
a chat that is not open (to the session bus when there is one, else it
is only logged) and prints every notification decision on stderr. Mock
data: storage numbers, presets, two proxies (one active), a second
folder (Friends) and two recommended folders, three backgrounds, and
exceptions from the muted demo chats; channels are muted by scope.

**Screenshots:** `shots/batch9/` in the build tree (light 1440x900 for
notifications, storage, autodl, proxy, folders, folder-edit,
appearance and notify-exceptions; dark for notifications).

**Limits:** live TDLib paths are untested (request-shape tests and
mock mode only): scope / chat notification settings, exceptions,
storage statistics and `optimizeStorage`, auto-download, proxies and
`pingProxy`, folder edits and invite links, backgrounds. No popup was
seen on a real notification server and no action / inline reply came
back from one (only the fake bus in the tests). Notifications are built
from `updateNewMessage`, not TDLib's notification groups, so messages
TDLib delivers while catching up after a long offline period can
notify too (they are skipped only when already read). Per-chat custom
sounds are not played: any non-silent sound plays Telim's tone.
Do not disturb is local to this device and does not read the desktop's
own DND. No avatar image in notifications. The auto-download screen
cannot show the current server values (TDLib has no getter). Server
background images (patterns, photos) are not downloaded or drawn; their
colours are. Folder icons / colours and per-folder exclusions of single
chats are not editable yet; there is no folder-invite join flow here.

## Stickers batch 8 — stickers, emoji and GIFs (19 Dec 2026)

Branch `feature/stickers-emoji`, cut from `main` at `dba01aa` (after
PR #13). Implements roadmap batch 8 from the 16 Dec gap audit. TDLib
calls were checked against `td_api.tl` on tdlib/td master (19 Dec
2026); the exact signatures are listed at the top of
`src/ui/stickers.h`. tdesktop was read as behaviour reference only
(tabbed selector, stickers / emoji / GIF list widgets, sticker set
box); no code copied.

**Layout:** `src/ui/stickers.{h,cpp}` is the logic half (sticker, set
and animation parsing, the sticker store and its updates, set box
actions, emoji categories / skin tones / search, the custom emoji and
frame caches, every request shape, mock data; no drawing).
`src/ui/stickers_view.{h,cpp}` draws the popover and the set box and
routes TDLib answers (`applyFrame`: answers consumed, sticker / saved
animation / file updates observed). `src/media/sticker_anim.{h,cpp}`
decodes stickers: TGS through rlottie, WEBM and WEBP through FFmpeg.
The composer's emoji button now opens the popover through
`HistoryState::pickerPopover` (main.cpp draws it right after the
button so it anchors there); the older picker dialog in
`chat_helpers` stays as the fallback when no popover is wired, and the
older debug switches (`TELIM_DEBUG_GIFS`, `TELIM_DEBUG_STICKERS`) now
open the popover.

**Picker popover (Fluid):** a CUI popover above the emoji button,
384 wide, panel radius 16 (`radius_panel` from the Fluid theme), pill
tabs Emoji / Stickers / GIFs, a search field and a 300 px grid. Arrow
keys move a 2 px focus ring (Fluid `focus` token) over the grid and
Enter picks; Escape or a click outside closes it. Emoji stay open
for several picks and go into the draft; a sticker or GIF sends and
closes the panel (with the reply being composed, if any).

**Emoji:** eight categories (about 450 emoji) with a category strip,
recently used (32, newest first, stored without skin tone), a skin
tone switch (five Fitzpatrick tones for hands and people; the
modifier replaces a VS16), and search: `searchEmojis` keywords from
the server first, then Telim's keyword table and category names.

**Stickers:** a section strip, then Recently used, Favourites and the
installed sets in TDLib's order, then Trending with Add buttons.
Live: `getInstalledStickerSets`, then `getStickerSet` for each set
(up to eight per frame), `getRecentStickers`, `getFavoriteStickers`,
`getTrendingStickerSets`; `updateRecentStickers`,
`updateFavoriteStickers`, `updateInstalledStickerSets` and
`updateTrendingStickerSets` keep the lists in step and refetch when an
update names a sticker or set not seen yet. Search (debounced 400 ms)
sends `searchStickers` (emoji or keywords) and `searchStickerSets`;
installed sets matching the title are added locally. Right-click on a
sticker: Add to / Remove from Favourites (optimistic, reverted on an
error) and View sticker set. The set box shows the whole set with Add
stickers, Remove, Archive or Unarchive (`changeStickerSet`; own sets
only archive); clicking a sticker there sends it. Sends use
`inputMessageSticker` through the new `ApiWrap::sendPrepared` (local
echo + send tracking) with `update_order_of_installed_sticker_sets`,
followed by `addRecentSticker`.

**GIFs:** saved GIFs (`getSavedAnimations`, kept in step with
`updateSavedAnimations`) and search through the inline GIF bot: the
username comes from the `animation_search_bot_username` option (`gif`
by default), resolved once with `searchPublicChat`; queries go to
`getInlineQueryResults` (debounced, Load more with `next_offset`; an
empty query shows the bot's trending GIFs). A GIF sends with
`sendInlineQueryResultMessage` (`hide_via_bot`) or, for a saved one,
`inputMessageAnimation`. Right-click saves or removes it
(`addSavedAnimation` / `removeSavedAnimation`). Tiles show the
downloaded thumbnail, else a placeholder with the file name.

**Animated stickers:** TGS (gzip Lottie) render with rlottie linked from
the system (`librlottie-dev`, pkg-config `rlottie`), never vendored.
CMake option `TELIM_WITH_RLOTTIE` (default ON); when rlottie is not
found the build warns and TGS stickers draw their static fallback.
WEBM stickers decode through the existing FFmpeg frame generator
(VP9 with alpha via libvpx; the frame rate comes from the container
duration because packet durations are often missing). Frames are kept
in a 24 MiB LRU frame cache keyed by file, frame and size; textures
are capped at 96 (least recently drawn evicted). Files download on
demand (`downloadFile`, finished via `updateFile`). Stickers in the
history draw without a bubble at 180 px through the same cache and
animate.

**Custom emoji:** `textEntityTypeCustomEmoji` is parsed into
`TextEntity::customEmojiId` and styled `kCustomEmoji` in the rich
text. The history asks `HistoryState::customEmojiTexture` for each
one; unknown ids are batched into `getCustomEmojiStickers` (200 per
request) and kept in a 256-entry LRU cache. Until the sticker is
known and downloaded, or when it can't be drawn, the entity's own alt
emoji is drawn as text.

**Fixes on the way:** sticker messages read `sticker.format`
(`stickerFormatTgs` / `stickerFormatWebm`) instead of the removed
`is_animated` / `is_video` flags.

**Tests:** `tests/test_stickers_emoji.cpp` (CTest `stickers_emoji`,
307 checks): sticker / set / animation parsing, store merges, install /
remove / archive, recent and favourites, every sticker update, set box
actions, emoji categories (valid UTF-8), skin tones, recent emoji and
search, custom emoji cache batching / LRU / failures, frame cache
budget and LRU, inline GIF results, every request shape, picker
sections and keyboard focus, the mock data, gzip / TGS rendering via
rlottie (frame count, rate, growth between frames, colour, straight
alpha), WEBM decoding of a VP9 file generated in the test, still
stickers with aspect kept, and the view routing (first loads, answers
consumed, updates observed, error paths, live sends with a local echo
and `addRecentSticker`, mock sends, debug hooks). `stories_inspector`
now expects custom emoji to be styled. ctest 51/51.

**Dev overrides (mock):** `TELIM_DEBUG_PICKER=emoji|stickers|gifs|set|
search` opens Alice's chat with the popover on that tab (search types
"cat"; set opens the Hello Friends set box). Mock data: four sets
(Pocket Cats and the animated Bouncy Shapes installed, Hello Friends
trending, Snack Time archived), recent and favourite stickers, four
saved GIFs, offline GIF results labelled as a sample, an animated
sticker and a custom emoji in Alice's chat. The mock animation is
Telim's own Lottie JSON (a turning, pulsing rounded square).

**Screenshots:** `shots/batch8/` in the build tree (light 1440x900 for
each tab, the search and the set box; dark for the Stickers tab).

**Limits:** live TDLib paths are untested (mock and request-shape
tests only), including downloads, `getCustomEmojiStickers` and the GIF
bot. Emoji need a colour-emoji font (CUI loads the system one; without
it cells show a neutral placeholder) and CUI cannot raster emoji below
about 16 px, so the strips draw them at 22 px. GIF tiles show the
thumbnail only (no inline GIF playback in the panel). The section strip
clips instead of scrolling when there are many sets. No sticker
suggestions by emoji while typing, no masks or custom emoji tab in the
popover, no set reordering, premium stickers are sent like any other.
Animated stickers and custom emoji always play (there is no
reduced-motion setting yet).

## Forum batch 7 — forum topics and Saved Messages topics (18 Dec 2026)

Branch `feature/forum-topics`, cut from `main` at `7e1a338` (after
PR #12). Implements roadmap batch 7 from the 16 Dec gap audit. TDLib
calls were checked against `td_api.tl` on tdlib/td master (18 Dec
2026); the exact signatures are listed at the top of
`src/ui/forum.h`. tdesktop was read as behaviour reference only
(forum topic rows, the topic data model, the edit topic box, Saved
Messages sublists); no code copied.

**Layout:** `src/ui/forum.{h,cpp}` is the logic half (parsing,
ordering, updates, rights, the row menu, validation, request shapes,
mock data; no drawing) and `src/ui/forum_view.{h,cpp}` draws and
routes. A topic opens in the batch 5 thread view: `sections::Thread`
gained `forumTopicId`, `savedTopicId` / `savedMode` / `savedTag`, a
`title` / `subtitle`, `closed` / `canSendClosed` and `readOnly`, and
`threadPageRequest()` picks the history call for the mode
(`getMessageThreadHistory`, `getForumTopicHistory`,
`getSavedMessagesTopicHistory`, or `searchSavedMessages` for a tag).
Sends carry `topic_id` `messageTopicForum` (`SendOptions::forumTopicId`,
which wins over `threadId`); `Message` parses `forumTopicId` and
`savedTopicId` from `message.topic_id`; `Chat` gained `isForum` (from
`supergroup.is_forum`) and `canCreateTopics` (chat permissions).

**Topic list:** a forum supergroup shows its topics in the chat column
in place of the history: header with the group, topic count, New topic
(owners, admins and members with Create topics) and Manage; a topic
search; 64 px flat rows with the coloured icon circle (letter fallback;
`#` for General), name, closed / hidden marks, last-message preview
with the sender's first name, time, unread and mention badges, and a
pin mark. Pinned topics come first in the server's pinned order, then
by `order`. Live lists page with `getForumTopics` offsets (Show more
topics) and follow `updateForumTopicInfo`, `updateForumTopic` and
`updateNewMessage`. Right-click opens the row menu: Open, Pin / Unpin
with Move up / Move down for pinned topics (`setPinnedForumTopics`),
Edit, Close / Reopen, Hide / Show General, Delete topic… (confirmed,
names the topic). Members see only what their rights allow (their own
topics can be edited, closed and deleted).

**Create / edit:** the box takes a name (1–128 characters), one of the
six Telegram icon colours (create only) and an optional custom emoji
id. `editForumTopic` cannot change the icon colour after creation,
only the custom emoji (`edit_icon_custom_emoji`), so the edit box says
so instead of offering colours. General can only be renamed.

**Topic chat:** the thread view with the topic's name and the group as
subtitle, its history and a composer that sends into the topic. A
closed topic replaces the composer with "The topic is closed. Only
admins can send messages." for members without Manage topics (admins
and the topic's creator can still post); reopening elsewhere updates
the open view.

**Forum toggle:** Edit group has a Topics section with the switch
(`toggleSupergroupIsForum`, classic list: no tabs, no sidebar) for
owners and admins who may change the info. Basic groups get a note:
topics need a supergroup. The permissions screen already lists Create
topics and the admin editor Manage topics for forums (batch 6).

**Saved Messages topics:** Saved Messages opens as sub-chats by source
chat (`loadSavedMessagesTopics`, topics arrive as
`updateSavedMessagesTopic`; My Notes and Author Hidden are their own
rows): pinned first, then by order. A sub-chat opens read-only in the
thread view. Right-click: Open, Pin / Unpin (5 pinned without
Premium), Delete chat… (`deleteSavedMessagesTopicHistory`, confirmed).
The tag bar shows `getSavedMessagesTags` as chips (emoji, label,
count); a chip lists every message with that tag
(`searchSavedMessages`), right-click adds or edits its label (up to 12
characters, `setSavedMessagesTagLabel`). View as messages returns to
the plain Saved Messages history; the folder button in its header goes
back to the sub-chats.

**Fixes on the way:** `sections.h` needed a forward declaration of
`Thread` for `threadPageRequest` (the WIP commit did not compile).

**Tests:** `tests/test_forum_topics.cpp` (CTest `forum_topics`, 240
checks): icons, page merging and ordering, updates, pinned moves and
visible rows, labels, rights and the row menu for owner and member,
name rules, every request shape (including no colour on edit, the
forum toggle diff), topic ids on messages and chats, Saved Messages
sub-chats and tags, the mock data, and the view routing (topic and
sub-chat opening, live answers consumed, errors to toasts). ctest
50/50.

**Dev overrides (mock):** `TELIM_DEBUG_FORUM=list|topic|general|closed|
create|edit|menu|delete|toggle|saved|saved-topic|saved-menu|tag|
tag-edit|messages`. Mock data adds "Trail Club" (-13), a forum the
viewer owns with eight topics (two pinned, two closed, General), and
five Saved Messages sub-chats with three tags.

**Screenshots:** `shots/batch7/` in the build tree (light 1440x900,
dark 1440x900 and 1024x768 for the topic list and a topic).

**Limits:** live TDLib paths are untested (mock and unit tests only);
custom emoji icons draw as the letter fallback and tag emoji need a
colour-emoji font (the chips show only label and count without one);
no forum tabs / sidebar layout; topic search filters the loaded list
rather than querying the server; General is paged and sent with
`forum_topic_id` 1, unverified against a live server.

## Admin batch 6 — groups and channels administration (18 Dec 2026)

Branch `feature/groups-admin`, cut from `main` at `2185e44` (after
PR #11). Implements roadmap batch 6 from the 16 Dec gap audit. TDLib
calls were checked against `td_api.tl` on tdlib/td master (18 Dec
2026). tdesktop was read as behaviour reference only (edit peer info,
permissions, participant, invite links and requests boxes, admin log);
no code copied.

**Layout:** `src/ui/admin.{h,cpp}` is the logic half (parsing, labels,
validation, request shapes, the mock world; no drawing) and
`src/ui/admin_view.{h,cpp}` draws and routes. The manage screens are
settings-style list screens in a right-hand sheet (400 px) over the
inspector, with a Back row to the previous screen, sections of rows in
bordered groups (12 radius), switch rows with descriptions, and one
Save for the settings screens. Destructive actions open a confirm
modal that names who or what is affected; each request reports
failure as a toast with what it was doing, and list screens reload
after a change.

**Entry points:** the chat list's compose button opens a menu (New
message, New group, New channel, Join by link) — Fluid "Chat list:
New message opens contacts / new group / channel actions". The
inspector's Manage button now opens the manage sheet for owners and
admins (`Chat::memberStatus` 3 / 2) of groups and channels. Admins
see a join-requests bar under the chat header.

**Create:** New group picks members first (searchable contacts with
chips), then name, optional photo (image file path), description and
Private / Public with a `t.me/` link. A plain group is
`createNewBasicGroupChat` (members in the call); a group with a public
link or a description, and every channel, is `createNewSupergroupChat`
(`is_channel` for channels), followed by `setChatPhoto`
(`inputChatPhotoStatic`), `addChatMembers` and `setSupergroupUsername`
once the chat id arrives. Validation runs locally (name, member count,
description length, username rules). The new chat opens when created.

**Edit chat:** name, description and photo (`setChatTitle`,
`setChatDescription`, `setChatPhoto`); Group / Channel type with the
public link (`setSupergroupUsername`, `""` makes it private behind a
confirmation; the link is checked live with `checkChatUsername` and
locally for the username rules); Linked channel / Discussion
(`getSuitableDiscussionChats`, `setChatDiscussionGroup`; a group can
only unlink); Reactions All / Some / None (`setChatAvailableReactions`,
twelve default emoji to pick from); Sign messages and Show authors'
profiles for channels (`toggleSupergroupSignMessages`); Restrict saving
content (`toggleChatHasProtectedContent`); Chat history for new
members on supergroups (`toggleSupergroupIsAllHistoryAvailable`);
Permissions with the media rows grouped (`setChatPermissions`) and
slow mode Off / 10s / 30s / 1m / 5m / 15m / 1h (`setChatSlowModeDelay`).
Settings load from `getChat`, `getSupergroup` and
`getSupergroupFullInfo` / `getBasicGroupFullInfo`; Save sends only what
changed (`admin::diffRequests`), and Cancel with changes asks first.
Basic groups never get supergroup-only requests (no silent upgrade).

**Admins:** the list (`searchChatMembers` +
`chatMembersFilterAdministrators`) with owner first, custom titles and
a rights summary; Add admin picks a member; the rights editor has
per-right switches for groups (change info, delete, ban, invite, pin,
member tags, stories, video chats, topics for forums, anonymous, add
admins) and channels (post, edit, delete, stories, invite, live
streams, add admins), greys out rights the editor can't grant, and a
custom title (`setChatMemberTag`, 16 characters). Save sends
`setChatMemberStatus` with `chatMemberStatusAdministrator`; Dismiss
(confirm) sends `chatMemberStatusMember`.

**Removed users and exceptions:** removed users (`chatMembersFilterBanned`)
with Unban (`chatMemberStatusLeft`, confirm) and Remove a member (ban,
confirm); exceptions (`chatMembersFilterRestricted`) with per-user
permission switches capped by the chat defaults, a duration (1 hour,
1 day, 1 week, 30 days, forever) and Lift (`chatMemberStatusMember`).

**Invite links:** primary link with Copy and Revoke; Create a new link
with admin approval, a name, an expiry (1 hour, 1 day, 1 week, never)
and a usage limit (10, 50, 100, none; links with approval have none);
editing keeps a link's own expiry / limit as a leading segment;
per-link "People who joined" (`getChatInviteLinkMembers`); revoked
links with Delete and Delete all (confirm). Calls:
`getChatInviteLinks` (active and revoked, `creator_user_id` = the
viewer), `createChatInviteLink`, `editChatInviteLink`,
`revokeChatInviteLink` (merges the replacement primary),
`deleteRevokedChatInviteLink`, `deleteAllRevokedChatInviteLinks`.
**Join by link:** `t.me/+hash`, `t.me/joinchat/hash`,
`tg://join?invite=` or `+hash` are normalised; `checkChatInviteLink`
fills a preview (title, type, member count, some members, description,
"An admin has to approve your request"); `joinChatByInviteLink`
handles success (the chat opens), request sent, declined and guard-bot
results; a link to a chat the user is already in opens it.

**Join requests:** `chat.pending_join_requests` and
`updateChatPendingJoinRequests` feed a bar ("Hannah Lee wants to join"
/ "3 requests to join", avatars, View) under the header for admins;
the Requests screen lists requests with bio and time, Add / Dismiss
(`processChatJoinRequest`), Accept all / Dismiss all
(`processChatJoinRequests`, confirm with the count) and search
(`getChatJoinRequests` with `query`).

**Recent actions (admin log):** `getChatEventLog` rows with avatar,
a readable sentence ("Alex Morgan pinned a message", "You set slow mode
to 30s", "Liam Brooks restricted Noah Silva"), the quoted message or
old value, time and category; Filter opens category chips (mapped to
`chatEventLogFilters`) and admin chips (`user_ids`); search sends
`query`. Unknown event types fall back to a sentence built from the
type name.

**Mock:** Weekend Club (owner) has three admins, two removed users,
one exception, four invite links (primary, timed with a limit,
approval link with three requests, one revoked) with joined members,
three join requests (the bar shows them) and twelve log events. New
group / channel and Join by link create chats in the mock session.
Dev hook (mock only): `TELIM_DEBUG_ADMIN=create | create-details |
create-channel | edit | edit-channel | type | perms | reactions |
linked | admins | admin-edit | banned | restricted | restrict-edit |
links | link-edit | link-members | requests | log | log-filter | join
| join-request | join-box | confirm`.

**Tests:** `tests/test_groups_admin.cpp` (CTest `groups_admin`, 400
checks): creation drafts and the create / follow-up requests,
username rules and check results, `chatPermissions` and
`chatAdministratorRights` round trips, rows, grant rules and
summaries, admins / removed / restricted parsing, restriction labels,
chat / supergroup / full-info parsing and the edit diff (incl. basic
groups and channel/group discussion linking), reactions, invite link
parsing / sorting / labels / revoke merge / validation, link members,
invite-link normalisation and preview, join requests and the pending
bar text, admin-log parsing for 9 event types and filters, confirm
texts, every request shape above, the mock world, and
`admin::View`'s live routing (settings load, list screens, pending
updates, create follow-ups, join results, op failures, revoke). 49
CTest suites (48 + `groups_admin`), all passing; no new warnings.

**Screenshots** (`shots/batch6/` in the build dir, not committed):
every screen light at 1440×900; the Edit screen also dark at 1440×900
and light / dark at 1024×768; invite links dark. There is no admin
render in the Fluid kit; these follow its tokens (surfaces, 12 row
radius, 16 modal radius, accent, secondary text, danger red with a
label, scrim).

**Known limits:**

- **Live TDLib is untested:** TDLib is not built in the development
  sandbox and the sandbox cannot reach Telegram. Every request is
  covered by request-shape tests and mock mode only; response handling
  by parsing / routing tests on hand-written frames.
- The photo is picked by typing an image file path (no file chooser
  in CUI yet); photos are not drawn in the sheet (initials avatar).
- Emoji in the reactions picker need a colour emoji font; without one
  the chips are empty (same as story reactions).
- No transfer of ownership, no upgrade of a basic group to a
  supergroup from the edit screen, no forum (topics) toggle, no
  subscription (paid) invite links, no aggressive anti-spam, no chat
  folder links in the joined list.
- Admin log: no paging past the first 100 events, and event rows are
  text (no message bubbles, no "report false positive").
- Join requests load the first 100; search is sent to the server
  live, local in mock.

## Polls batch 5 — polls, scheduled messages, pinned list, threads (18 Dec 2026)

Branch `feature/polls-scheduled-threads`, cut from `main` at `e1563b4`
(after PR #10). Implements roadmap batch 5 from the 16 Dec gap audit.
TDLib calls were checked against `td_api.tl` on tdlib/td master
(18 Dec 2026).

**Polls and quizzes (`src/ui/polls.*`, bubbles in
`src/ui/history_view.cpp`):** a poll renders inside its bubble: the
question, the type line ("Public poll", "Anonymous quiz", "Final
results"), then either the options to vote on (radio for single
answer, check boxes for multiple answers, a "Vote" action once
something is picked) or the results (percentage, option text, a bar per
option, a mark on the user's choice). Quizzes mark the correct answer
in green and a wrong pick in red, and offer the explanation inline.
Voting and retracting use `setPollAnswer` (empty `option_ids` to
retract; offered only for open, non-quiz polls with revoting), the
sender can stop their open poll (`stopPoll`, behind a confirmation),
and public polls with votes open a results dialog listing voters per
option (`getPollVoters`, paged). `updatePoll` refreshes every loaded
copy (history and scheduled list). "Create poll" in the chat header
menu opens the New poll box: question, 2–12 options with add / remove,
anonymous, multiple answers, quiz mode with the correct answer (radio
beside the option) and an explanation; validation runs locally (empty
question, fewer than two options, duplicates, lengths, missing correct
answer) and the box sends `inputMessagePoll` (quiz index remapped past
empty rows).

**Checklists:** `messageChecklist` is in the current schema, so
checklists are parsed and drawn (title, "2 of 4 done", tasks with check
boxes, struck-through when done); tasks toggle with
`markChecklistTasksAsDone` when `can_mark_tasks_as_done`. The New poll
box has a Checklist tab that sends `inputMessageChecklist`; Telegram
only accepts that from Premium accounts, so the tab says so and its
Send is disabled without Premium.

**Scheduled messages (`src/ui/sections.*`):** the Session keeps a
scheduled list per chat (`getChatScheduledMessages`, plus every update
whose message carries a `scheduling_state` — those no longer land in
the history window, which was a bug). `chat.has_scheduled_messages` /
`updateChatHasScheduledMessages` show a clock button in the chat
header; the chat menu also has "Scheduled messages". The dialog groups
messages by day (Today, Tomorrow, date, When online) with Send now
(`editMessageSchedulingState` with a null state), Reschedule (the
batch 3 schedule picker, then `editMessageSchedulingState`), Edit for
text messages (`editMessageText`) and Delete (`deleteMessages`, with a
confirmation). Each change reloads the list. Batch 3's schedule-from-
send now goes through without a local history echo (scheduled and
thread sends are untracked in `ApiWrap::sendText` /
`sendFormattedText`), and mock mode schedules into the list instead of
refusing.

**Pinned messages:** the history loads every pin of the chat
(`searchChatMessages` with `searchMessagesFilterPinned`) next to the
existing `getChatPinnedMessage`. With several pins the bar's accent
edge is segmented, the title numbers the shown pin ("Pinned message
#2"), a click jumps to it and moves the bar to the next older pin, a
list button opens the pinned list, and the pin button asks to unpin
(`unpinChatMessage`, existing confirm box) when the viewer may pin
(private chats, admins, or groups whose permissions allow it), else it
only hides the bar. The pinned list dialog shows every pin with sender
and date, jumps to one, unpins one, or unpins all
(`unpinAllChatMessages`, confirmation). Pin / unpin updates keep the
bar's list in step.

**Threads and comments:** messages with `interaction_info.reply_info`
show a bar at the bottom of the bubble — "Leave a comment" / "N
comments" on channel posts, "N replies" on group messages with a
thread — and the message menu gets "View comments" / "View replies".
Opening it replaces the chat column with the thread: a header with
Back (or Escape), the root post first, the replies in the batch 2
bubble list (its own scroll state, older pages on scroll), and a
composer that sends into the thread (`sendMessage` with `topic_id`
`messageTopicThread`, to the discussion chat for channel comments).
Live: `getMessageThread` → `getMessageThreadHistory`, and new / sent /
deleted messages of the thread are picked up from the update stream.
Polls inside a thread vote like anywhere else.

**Batch 4 leftovers:** captions now render their formatting entities
(`Media::captionEntities`); the inspector's inline members are plain
Fluid rows (flat, 12 radius hover) instead of boxed cards. Poll
previews in the chat list read the formattedText question (they showed
"[Poll]" only).

**Mock:** Weekend Club's last messages yesterday are a public poll the
user voted in, a quiz answered wrong, a pinned checklist, an anonymous
multiple-answer poll not voted yet and a message with five replies;
the chat has two pins (checklist + itinerary) and four scheduled
messages plus one "when online". Telegram News posts carry comments
(six on the second post). Dev hooks (mock only):
`TELIM_DEBUG_POLLS=results | vote | quiz | explain | checklist | create
| quiz-create | checklist-create | create-error | voters | stop`,
`TELIM_DEBUG_SCHEDULED=1 | empty | edit | delete | reschedule`,
`TELIM_DEBUG_PINNED=list | unpinall | cycle` (`1` keeps the old
pin-the-first-message hook), `TELIM_DEBUG_THREAD=comments | replies |
empty`.

**Tests:** `tests/test_polls_threads.cpp` (CTest `polls_threads`, 261
checks): poll / quiz / checklist parsing (current formattedText schema
and the older string fields), message fields (scheduling state, thread
from `topic_id` or `message_thread_id`, reply info, channel post,
caption entities, chat flags), the scheduled store (routing of
scheduled updates out of history, ordering, upsert / remove / delete),
vote logic and labels, local votes / retract / close / checklist
toggles, `updatePoll`, request shapes (`setPollAnswer`, `stopPoll`,
`getPollVoters`, `markChecklistTasksAsDone`, `inputMessagePoll`
regular and quiz, `inputMessageChecklist`, `sendMessage` with
`topic_id`, `getChatScheduledMessages`, `editMessageSchedulingState`
now / date / when online, `deleteMessages`, `editMessageText`,
pinned search, `unpinChatMessage`, `unpinAllChatMessages`,
`getMessageThread`, `getMessageThreadHistory`), draft validation and
limits, voters parsing and routing, scheduled labels, the pinned bar
(list, cycling, removal, titles, response routing, rights), thread
info / history merge / live observation / synthetic chat, section
response routing, menu items, and that thread and scheduled sends leave
no history echo. 48 CTest suites (47 + `polls_threads`).

**Screenshots** (`shots/batch5/` in the build dir, not committed): main
view light and dark at 1440×900 and 1024×768, poll results, vote mode
with a multi-answer selection, quiz with explanation, checklist, New
poll / quiz / checklist box, validation error, voters dialog, stop poll
confirmation, scheduled list (and edit, delete, reschedule, empty),
pinned list and unpin all, comments and replies threads (light and
dark). There is no poll or thread render in the Fluid kit; these
follow its tokens (bubble, radii, accent, field and line colours,
dialog and empty-state patterns).

**Known limits:**

- **Live TDLib is untested:** TDLib is not built in the development
  sandbox and the sandbox cannot reach Telegram. Every request above is
  covered by request-shape unit tests and mock mode only; the response
  handling (`messageThreadInfo`, thread history, pinned search, voters,
  scheduled list, `updatePoll`) by parsing tests on hand-written
  frames.
- Thread replies are read from `topic_id` (current schema) or
  `message_thread_id`; how TDLib 1.8.71 (the pinned build) reports the
  discussion copy of a channel post has not been checked live.
- Poll and option media, poll descriptions, adding options to an
  existing poll, open period / close date and hiding results until the
  poll closes are not offered when creating, and not drawn.
- Checklists: adding tasks to an existing checklist (`addChecklistTasks`)
  has no UI yet.
- Scheduled: repeat periods are kept as sent but cannot be set; media
  captions cannot be edited from the list.
- The thread view is a reading-and-replying view: media opens from the
  chat, and message actions other than reply, copy and poll actions
  point there.
- Voter lists in mock mode show the poll's recent voters under the
  leading option only (per-option voters need the server).

## Stories + inspector batch 4 — stories strip, inspector, formatted bubbles (18 Dec 2026)

Branch `feature/stories-inspector`, cut from `main` at `c4b02fe` (after
PR #9). Implements roadmap batch 4 from the 16 Dec gap audit.

**Stories strip (`src/ui/stories_strip.*`):** the Fluid "Stories" row
between the chat search and the tabs: a dashed "Your story" create tile
(or your own ring once you have active stories), then one 49 px circle
per chat with active stories, chats with unseen stories first. Rings: accent ring for
unseen, neutral ring for seen, a segmented ring when a chat has several
stories (each segment seen or unseen). A click opens the viewer at the
first unseen story; viewing marks it read (`openStory` live, local read
state always). Right click hides / unhides a chat's stories
(`setChatActiveStoriesList`). "View all" lists every chat with stories,
the hidden ones under "Hidden stories", and links to your archive.
Live, the strip is driven by `loadActiveStories` →
`updateChatActiveStories` (main and hidden lists) and
`updateStoryDeleted`, both now handled in `ApiWrap` /
`Session::applyActiveStories` / `removeStory`.

**Own stories:** the create tile opens the "New story" form (photo or
video path with a file browser, caption, Everyone / My contacts / Close
friends, keep for 6 / 12 / 24 / 48 h — non-24 h periods marked as
Premium and disabled without it — post to profile, protect content) and
sends `postStory`. Your own story in the viewer swaps reactions / reply
for a management row: Viewers (`getChatStoryInteractions`, view and
reaction counts), Pin to / Unpin from profile
(`toggleStoryIsPostedToChatPage`), Archive (`getChatArchivedStories`
sheet) and Delete (confirmation, then `deleteStory`).

**Inspector (`src/ui/inspector.*`, right panel in
`src/ui/fluid/screens.cpp`):** quick tiles (Mute with the duration
selector, Add when the viewer may invite, Search opening batch 3's
Ctrl+F bar scoped to the chat); up to five inline members, owner and
admins first, with role badges and "View all"; a members dialog with
search, All / Admins (`searchChatMembers`, `getChatAdministrators`) and
a per-member menu that shows only what the viewer's rights allow —
Remove (`banChatMember`, confirmation), Promote / Demote
(`setChatMemberStatus`); Add members (contact search,
`addChatMembers`, plus `createChatInviteLink` with copy); shared media
"View all" as a dialog with the Media / Files / Links / Voice tabs; and
the dangerous actions at the bottom (Leave group / channel, Delete chat,
Block user / bot via `setMessageSenderBlockList`, Report via
`reportChat`), each behind a confirmation and hidden when not allowed.

**Formatted bubbles (`src/ui/rich_text.*`, drawn in
`src/ui/history_view.cpp`):** message text now renders its TDLib
entities: bold (Inter Medium), italic, underline, strikethrough,
spoilers (covered until clicked), inline code and pre blocks in
monospace on a tinted box, links in the link ink (Url / TextUrl / Email
open in the browser), mentions, hashtags, cashtags, bot commands and
phone numbers in the link ink. Offsets are UTF-16 code units, wrapped
greedily into runs per line. Mock echoes of formatted sends keep their
entities.

**Fixed while verifying (this run):**

- Chat-list preview: a multi-line last message (or draft) drew every
  line in the row and spilled over the next chat. `dialogPreviewText`
  now folds line breaks into single spaces (new checks in
  `test_dialogs_history`).
- `TELIM_DEBUG_STORIES=viewers|delete` opened the sheet in the same
  frame as the story viewer, so the viewer took the higher modal layer
  and hid it. The hook now opens the sheet two frames later, as a real
  button press does (the interactive path was not affected).

**Mock:** stories in every ring state (Bob unseen, Dave three stories
with the first seen, Carol seen, Telegram News two seen, Music Channel
hidden); Weekend Club has eight members and the viewer owns it, so the
member actions are reachable. Dev hooks (mock only):
`TELIM_DEBUG_STORIES=viewer | own | viewers | delete | post | posted |
all | archive`, `TELIM_DEBUG_INSPECTOR=members | admins | kick | promote
| media | actions | add | block | leave`, `TELIM_DEBUG_ENTITIES=1`
(formatted bubbles in Weekend Club).

**Tests:** `tests/test_stories_inspector.cpp` (CTest
`stories_inspector`, 202 checks): ring state and segment arcs, strip
order, hide / unhide, read and delete updates, the post form → draft
mapping and the request shapes (`postStory`, `deleteStory`,
`toggleStoryIsPostedToChatPage`, `getChatStoryInteractions`,
`getChatArchivedStories`, `openStory`, `setChatActiveStoriesList`),
response routing by `@extra`, the inspector (viewer role, member
ordering and per-member rights, add / invite / block / kick / promote
requests, dangerous actions and quick tiles per chat kind), and the
rich-text layout (UTF-16 offsets with emoji, overlapping entities,
clamping, wrapping, hard breaks, pre blocks, composer markup round
trip). One expectation in the new suite was wrong
in the first draft and corrected before this run. Six existing test
targets now also compile `rich_text.cpp` (they link `history_view.cpp`).
All 47 CTest suites pass (46 + `stories_inspector`).

**Screenshots** (`shots/batch4/` in the build dir, not committed): light
and dark at 1440×900 and 1024×768, the viewer, own story with viewers
and delete, post form, View all (dark), archive, members, remove
member, add members, block, shared media View all, dangerous actions
(light and dark), formatted bubbles (light 1440, dark 1024). Compared
with `fluid-light.png` / `fluid-dark.png`: strip, inspector header,
tiles and media grid match the layout; inline member rows are boxed
cards where the render uses plain rows.

**Known limits:**

- **Live TDLib is untested:** TDLib is not built in the development
  sandbox and the sandbox cannot reach Telegram. `loadActiveStories` /
  `updateChatActiveStories`, `postStory` upload, viewers, archive,
  member search / administrators, kick, promote, add, invite links,
  block and `reportChat` are covered by request-shape unit tests and
  mock mode only.
- **Italic needs a system font:** CUI ships Inter Regular and Medium
  only. Italic uses the first oblique sans found (Inter Italic, Noto
  Sans Italic, DejaVu Sans Oblique, Liberation Sans Italic); without one
  italic text is drawn upright in the secondary ink.
- **Captions do not carry entities yet:** photo / video / document
  captions still render as plain text; only message text is formatted.
- Mentions, hashtags, cashtags, bot commands and phone numbers are
  coloured but not clickable yet.
- Reply quotes show a multi-line original with a wide gap where the
  line break was.
- Story reaction buttons are emoji and draw empty without a colour-emoji
  font (see batch 3).
- Viewers show counts and names; per-viewer reactions are not drawn.
- Story posting takes a local path (file browser or typed); no camera,
  stickers, areas or music.

## Composer batch 3 — Fluid composer + in-chat search (17 Dec 2026)

Branch `feature/composer-search`, merged with `main` after PR #6 (calls
media foundation). Implements roadmap batch 3 from the 16 Dec gap audit.

**Fluid composer (`src/ui/history.cpp`, logic in `src/ui/composer.*`):**
a rounded field on the chat background with the paperclip, a multi-line
input that grows to 8 lines and then scrolls, the emoji button and —
while the field is empty — the mic. With text, a 52 px round accent send
button sits to the right; a right click on it opens the send menu
(send silently, schedule, send when online). Disabled states come from
the TDLib rights (`chat.permissions`, supergroup / basic-group member
status, restrictions with their end date, slow mode from
`supergroupFullInfo`): a bar with the reason, or Join (left groups) and
Mute / Unmute (channels without posting rights). Slow mode keeps the
text and shows a countdown on the send button.

**Voice messages (`src/media/voice_recorder.*`):** hold the mic to
record, release to send; a quick click locks the recording hands-free,
dragging up locks, sliding left cancels, Esc cancels, holds under the
minimum length are discarded. Capture is PulseAudio (libpulse-simple,
48 kHz mono) on a worker thread with per-50 ms levels for the live
waveform; the note is encoded to OGG/Opus through FFmpeg's libopus and
sent as `inputMessageVoiceNote` with the 5-bit packed waveform. No
microphone is reported honestly with a toast; mock mode then records a
test tone so the flow can be exercised.

**Formatting:** the composer keeps lightweight markup (`**bold**`,
`__italic__`, `++underline++`, `~~strike~~`, `||spoiler||`, `` `code` ``,
```` ```pre``` ````, `[text](url)`) and converts it to TDLib entities on
send (`sendFormattedText`). Shortcuts wrap or unwrap the selection:
Ctrl+B / I / U, Ctrl+Shift+X / M / P, Ctrl+K for a link.

**Send-as:** groups and channels where TDLib offers more than one
identity show an initial chip that opens the picker
(`getChatAvailableMessageSenders` / `setChatMessageSender`).

**Paste:** a clipboard holding file paths or `file://` URIs (what file
managers copy) opens the send-files box with those files, as photos when
all are images and as documents otherwise.

**In-chat search (Ctrl+F):** a Fluid bar under the header with the
query, a From-member filter, an "n of N" counter, older / newer
navigation (Enter / Shift+Enter, the chevrons) that jumps to each match
with the batch 2 jump + highlight, and Jump to date. Live mode runs
`searchChatMessages` debounced 400 ms and pages with
`next_from_message_id`; offline and mock mode search the loaded window.
Esc closes it and returns focus to the composer.

**Batch 2 leftovers fixed:** sending while scrolled up brings the view to
the bottom; the sticky date pill has its own band so it no longer sits on
a bubble; the pinned-strip pin icon uses the muted tint; Return typed in
the same frame as other keys now always sends instead of sometimes
inserting a newline (`composer::stripEnterNewline`).

**Fixed while verifying (this run):**

- Text-field focus: pinned CUI v1.5.0 has no focus setter for text
  fields (`cui_request_component_focus` only reaches component canvases),
  so Ctrl+F did not focus the search field. Focus requests now re-key the
  field so CUI's init-time autofocus lands on it (as `ui/kit.cpp` does);
  the composer gets the same treatment, with the caret placed after the
  draft.
- Return with a selection (e.g. right after Ctrl+B) replaced the selected
  text with the newline, so the message was sent as `****`. The selection
  is collapsed before the field handles Return.
- Mock mode without a microphone switched to the test tone but still
  reported the capture failure on release, so nothing was sent
  (`VoiceRecorder::useTestFeed`).
- The voice-call, video-call and stories header buttons inherited the
  search button's open state.
- `test_composer`: the waveform round-trip check now expects the view's
  0.12 minimum bar height.

**Mock:** Music Channel shows the channel Mute / Unmute bar, Design Team
offers a send-as choice. Dev hooks (mock only):
`TELIM_DEBUG_COMPOSER=text | multiline | format | locked | slowmode |
norights | restricted | join | sendas` and `TELIM_DEBUG_SEARCH=<query>`.
(`TELIM_DEBUG_COMPOSER=recording` cannot hold a pointer, so it sends the
note on the next frame; the held state was captured with xdotool.)

**Tests:** `tests/test_composer.cpp` (CTest `composer`, 178 checks):
markup parsing, entities and UTF-16 offsets, shortcut wrap / unwrap, the
composer state machine and rights, the record gesture, waveform packing
and base64, OGG/Opus encoding of a test tone (probed back as Opus),
clipboard paths, field growth, `stripEnterNewline`, search navigation and
counter, and the new ApiWrap request shapes. All 46 CTest suites pass
(44 + `callmedia` from PR #6 + `composer`).

**Verified in mock mode** under Xvfb with xdotool (1440×900): hold the
mic → recording bar with timer and live waveform and the slide-to-cancel
hint; release → the voice note appears in the chat; type, Ctrl+A,
Ctrl+B → `**…**` around the selection; Return → sent as "hello bold";
Ctrl+F → the bar focuses, typing filters ("1 of 19"), Enter moves to the
older match with the highlight. Screenshots light / dark at 1440×900 and
1024×768: composer (empty, text, markup), locked recording bar, search
bar.

**Known limits:**

- **Live TDLib is untested:** TDLib is not built in the development
  sandbox and the sandbox cannot reach Telegram, so formatted sends,
  voice-note upload, send-as, rights updates, slow mode and live
  `searchChatMessages` paging are covered by unit tests and mock mode
  only.
- **No real microphone was tested:** the sandbox has no audio server;
  only the encoder (test tone → OGG/Opus) and the no-microphone path ran.
- Message bubbles do not render entities yet: formatting is sent, but
  received or sent formatted text shows as plain text in Telim.
- The composer shows the markup itself (not rich text) while you type.
- Paste takes file paths only: CUI's clipboard is text-only, so a copied
  image bitmap cannot be pasted, and file sizes are not checked against
  Telegram's upload limits before the send box opens.
- Emoji need a colour-emoji font on the system (e.g. Noto Color Emoji).
- Silent and scheduled sends do nothing in mock mode (they need the
  server).

## History batch 2 — history core + Fluid message bubbles (17 Dec 2026)

Branch `feature/history-core`, stacked on `feature/chat-list-actions`
(PR #7). Implements roadmap batch 2 from the 16 Dec gap audit.

**Message list (`src/ui/history_view.*`):** one Telim-owned canvas draws
the whole history. Fluid bubbles: incoming on the left (avatar and
sender name in groups), outgoing on the right in the outgoing blue,
14 px radius with a 4 px sender corner, time and read ticks inside the
bubble. Sender grouping, floating date pills, the "Unread messages"
bar, reaction chips, album grid, voice waveform, document rows, bot
inline keyboards and a failed/retry line. The message context menu
opens at the pointer with the Fluid 220 px width.

**History core (`src/ui/history_list.*`, pure logic):**

- Variable-height `VirtualList` with prefix sums; only rows in the
  viewport plus overscan are laid out and drawn. Measured heights are
  kept per row key + layout signature (width, theme, UI scale, content).
- Scroll anchors: the reading position survives older pages being
  prepended, rows above being re-measured and width changes; the view
  sticks to the bottom when the user is there.
- Paging in both directions over a 3000-message window
  (`Session::mergeHistoryPage`: older / newer / around / latest), with
  `historyAtStart` / `historyAtEnd`.
- Jump to message (pinned strip, reply quotes, search, calendar):
  load-around when the target is outside the window, scroll, brief
  highlight; a return stack brings you back after a reply-quote jump.
- Multi-select (click, shift-ranges) with a toolbar that replaces the
  composer: Copy, Forward, Delete (for everyone where allowed).
- Typing action throttle and cloud-draft debounce (the cloud draft is
  restored when there is no local one); caption edits use
  `editMessageCaption`; "Copy message link" via `getMessageLink` in
  supergroups and channels.
- Row cache: rows and message views are rebuilt only when a window
  fingerprint changes (ids/order, dates, senders, albums, reply targets,
  text and caption edits, status, reactions, forwards, vector storage)
  or the unread bar, the local day or the UI scale change — not every
  frame. Reply targets resolve through an id map.
- CUI redraws on input only, so the view requests frames while a jump,
  a page request or a re-measure is still settling.

**Mock:** the Weekend Club group has a 600-message archive served page
by page. Dev hooks (mock mode only): `TELIM_DEBUG_HISTORY_CORE=select |
jump | top` and `TELIM_DEBUG_THEME=light|dark`. `TELIM_WINDOW=WxH`
works with `CUI_SCREENSHOT`; the batch 1 note that it was ignored under
Xvfb came from capturing the root window (`import -window root`), which
is always the Xvfb screen size.

**Tests:** `tests/test_history_core.cpp` (CTest `history_core`, 2358
checks): VirtualList math and a 100k-row range benchmark, anchors
across prepends and re-measures, reveal/centre, pagination parameters,
the jump state machine and highlight, selection ranges / prune / copy /
revoke and link rules, typing throttle, cloud-draft debounce and restore
order, text wrap, album grid, waveform decoding, Session page merges,
ApiWrap routing of history pages and `getMessageLink`, the new menu
entries, and the row cache (no rebuild across still frames, one rebuild
per edit / status / reaction / caption / append / prepend / trim, none
for download progress; the fingerprint of 3000 messages takes ~0.05 ms).
All 44 CTest suites pass.

**Verified in mock mode** under Xvfb with xdotool: the pinned-strip jump
(`TELIM_DEBUG_HISTORY_CORE=jump`) and a reply-quote click land on the
unloaded target with no further input; the message menu opens at the
pointer at 220 px and flips to stay inside the window; sending a message
adds it to the cached rows. Screenshots: light/dark at 1440×900 and
1024×768. Compared with `fluid-light.png` / `fluid-dark.png`: history
background, bubble colours and outgoing blue match; the composer now
floats on the chat background with insets, and the pinned strip uses the
pack's pin icon.

**Known limits:**

- "Delete for everyone" is a heuristic (`history_list::canRevoke`): the
  model has no per-message rights, so instead of TDLib's
  `getMessageProperties` it allows private and secret chats, never Saved
  Messages, and in groups, channels and bots only the user's own
  messages. A refusal from TDLib shows as a toast.
- A reply to a message outside the loaded window shows a placeholder
  quote ("Original message · Click to view"); clicking still jumps to it,
  but the preview is not fetched (`getRepliedMessage` is not wired).
- Emoji in reactions and text need a colour-emoji font on the system
  (e.g. Noto Color Emoji); without one the common reactions fall back to
  line icons and other emoji draw as plain glyphs or boxes.
- Sending a message while scrolled up does not jump to the bottom yet.
- The floating date pill can overlap the top bubble; the composer keeps
  the word "Send" and the "..." send-options button (the Fluid icon
  composer is batch 3).
- **Live TDLib is untested:** TDLib is not built in the development
  sandbox and the sandbox cannot reach Telegram, so live paging,
  `getMessageLink`, cloud drafts, typing actions and caption edits are
  covered by unit tests and mock mode only.

## Chat-list batch 1 — chat-list actions + Fluid list styling (16 Dec 2026)

Branch `feature/chat-list-actions`. Implements roadmap batch 1 from the
16 Dec gap audit.

**Actions (row right-click menu):**

- **Archive / Unarchive** — `addChatToList` with `chatListArchive` /
  `chatListMain`. The earlier claim (README, `ui/dialogs.h`,
  `ui/menu.cpp`) that TDLib 1.8.71 has no archive function was wrong
  and is corrected in code and docs. Saved Messages is never offered
  (TDLib refuses to archive the self chat).
- **Mark as read / Mark as unread** — read = `viewMessages` up to the
  last message (`force_read`) + `readAllChatMentions` /
  `readAllChatReactions` / `readAllChatPollVotes` for the separate
  counters + clearing a manual mark; unread =
  `toggleChatIsMarkedAsUnread`. A marked chat shows a dot badge and
  counts for the Unread tab.
- **Clear history… / Delete chat… / Leave group/channel… / Delete
  group/channel…** — every one opens a Fluid confirmation that names the
  chat and the exact consequence. Clear = `deleteChatHistory(remove=false)`,
  delete = `deleteChatHistory(remove=true)`, "Also delete for <name>"
  (unchecked by default) sets `revoke` and is offered only when TDLib's
  `chat.can_be_deleted_for_all_users` allows it in a two-person chat;
  leave = `leaveChat` (+ `deleteChatHistory(remove=true)` for basic
  groups, which otherwise stay listed); delete for everyone =
  `deleteChat`, owner only (`can_be_deleted_for_all_users`). Actions a
  chat type does not allow are hidden, not shown disabled
  (`menu::chatActionRights`).
- **Pinned order** — Move up / Move down on pinned chats send the new
  order with `setPinnedChats` (per list: Main or Archive).
  `toggleChatIsPinned` now pins into the chat's own list.
- **Mute** — "Mute…" opens the duration picker (1 h / 8 h / 2 d / 1 w /
  forever / custom) → `setChatNotificationSettings`; Unmute when muted.
  Muted rows show a mute mark and a grey badge; timed mutes expire.

**Model / TDLib plumbing:** `Chat` gained `markedUnread`,
`canBeDeletedOnlyForSelf`, `canBeDeletedForAllUsers`,
`removedFromLists`, `lastMessageId`; `updateChatIsMarkedAsUnread` and
`updateChatNotificationSettings` are handled. `applyChatPosition` was
fixed: TDLib sends the two halves of an archive move (Main order 0 +
Archive order N) in either order, and the old code could leave an
archived chat in the main list; order 0 in every list now hides the
chat (deleted / left). Tracked chat-list requests surface server errors
as a toast (`ApiWrap::lastChatActionError`) and clear their in-flight
key on `ok`/`error` (the old `delete-history` key was never cleared,
which kept `hasInflightWork()` true).

**Fluid list styling:** flat 68 px rows (56 compact) with 12 px
selection radius instead of bordered cards; one horizontally scrolling
tab row (All / Unread / Groups / Channels + chat folders) instead of
two rows; search field with a `Ctrl K` keycap hint; status footer
("● Connected" / connection state; "Offline — mock data" in mock mode);
rail icons at 22 px with the unread badge on the icon corner and
labelled Theme / Settings buttons; the new-message pencil (and any pack
icon on a filled button) now draws in the accent-foreground ink — it
rendered as an empty blue square before. Global-search result rows use
the same flat row.

**Code:** `src/ui/chat_actions.{h,cpp}` (plans, confirmation,
pinned order, mock application), `src/ui/menu.*` (rights + menu),
`src/ui/dialogs.*` (rows, tabs), `src/ui/fluid/widgets.*` (flat row,
scrolling tabs, search field, footer, rail), `src/apiwrap/api_wrap.*`
(request builders + wrappers), `src/data/model.*`, `src/main.cpp`
(execution: ApiWrap live, Session in mock mode).

**Tests:** new `tests/test_chat_actions.cpp` (request wire shapes,
position echoes in both orders, update handlers, rights per chat type,
plans, confirmation scope, mock application, tab row);
`test_chat_helpers_boxes` updated for the live Archive row. All CTest
suites pass; Telim code builds with no warnings.

**Verified in mock mode** under Xvfb with xdotool: right-click menu,
archive (band count and rail badge update), row selection by click,
leave with confirmation, mute picker → muted row and Unmute in the
menu, delete with "Also delete for …" checked.

**Not verified live:** TDLib is not built in the development sandbox
and the sandbox cannot reach Telegram, so the live request/response
path (including how TDLib orders the position updates and the exact
server errors) is covered by unit tests only.

**Not in this batch:** drag-and-drop pin reordering (Move up/down
instead), swipe actions, keyboard navigation of the list, a stories
row, avatar photos in rows.

---

# Development history

The sections below are the phase reports that used to make up the
README, moved here verbatim on 16 Dec 2026. They describe the state at
the time each was written (test counts, open items, local paths), not
the current state.

## Status: Media — streaming design, media viewer, photo editor

Built 2026-12-09 on top of core messaging (local only, not pushed):

- **Streaming design first** (`src/media/streaming.h/.cpp`, `media/` note
  §5): range-priority loading over TDLib `downloadFile` (offset/limit
  ranges, 256 KiB chunks, playback position first, up to 4 ranges in
  flight), a sparse `RangeFile` with a downloaded-range bitmap,
  progressive playback with decode-ahead, seek (re-prioritises the
  ranges around the new position), and the `RestrictToCustomIO`
  privacy behaviour — FFmpeg is opened with a cleared protocol
  whitelist, so no `http://`/`https://` URL can be opened by the
  decoder at all (verified by test: an http URL probes to Unknown).
  **Live limitation, not hidden:** TDLib's JSON `file` object only
  reports the contiguous downloaded prefix (`downloaded_prefix_size`),
  not which ranges landed, so the live range watcher in `main.cpp`
  (`pumpStreamingDownloads`) can only feed ranges the prefix has
  covered — out-of-order ranges wait for the prefix to catch up and
  the player shows its waiting spinner. A TDLib-level fix (range
  progress in `updateFile`) is P3/custom work.
- **Media viewer** (`src/ui/media_viewer.h/.cpp`): photo first (closes
  the open P1 item) via `cui_image_viewer_ex` (zoom/pan) with an FFmpeg
  decode fallback for GIF/WebP; video via `StreamPlayer` (play/pause,
  seek slider, volume, speed cycle 1→1.5→2→0.5, PiP — an in-window
  strip, because CUI has one window and no floating/overlay primitive);
  audio/voice via the audio engine + `cui_waveform_ex`; document rows
  with Download / Show in folder; context menu (Save as…, Forward, Go
  to message, Delete); album prev/next. Round-video seeking is
  unsupported, as in tdesktop.
- **Audio engine** (`src/media/audio.h/.cpp`): FFmpeg decode to PCM,
  PulseAudio output (silent mode when no server is reachable),
  Song/Voice slots with voice pre-empting song, speed 0.5–2.5× by
  linear-interpolation resampling (pitch shifts — documented, not
  tdesktop's time-stretch), repeat/order modes, `listenedMs()` per
  track. **No TDLib listen-report function exists** (verified by grep
  over `td_api.tl`) — server listen reporting is TODO (P3/custom),
  not faked.
- **Stories viewer** (`src/ui/stories.h/.cpp`): progress segments,
  photo/video playback, caption, expiry, reactions via
  `setStoryReaction`, reply box (plain message to the poster — full
  story replies with story context are P3), stealth toggle only for
  Premium (honest note otherwise). Photo auto-advance is 5 s — a
  documented Telim default; the review could not verify tdesktop's
  value.
- **Photo editor** (`src/ui/editor.h/.cpp`, 147 checks): full-screen
  layer (crop with aspect menu, flip/rotate, enhance wheel-only ±5/step
  with a fading numeric indicator, paint with pen/arrow/marker/blur/
  eraser, shapes, stickers, text, undo/redo capped at 50 snapshots —
  tdesktop's limit is unverified, so 50 is a Telim choice), profile-
  photo mode (fixed square crop, 640 px target), story caption bar.
  Pipeline order is enhance → paint bake → crop → flip/rotate →
  canvas fill, per the note. Saves back over the source file as PNG.
- **FFmpeg decode only** (`src/media/ffmpeg_util.h/.cpp`): FFmpeg 6.1
  linked as a library (`libavformat/libavcodec/libswscale/
  libswresample/libavfilter/libavutil`), never vendored; probe, image
  decode (rotation applied), PNG encode, frame generation (count/rate
  deliberately 0 — animations are decoded, not timed, here), audio
  decode to s16 stereo 48 kHz, waveform peaks (50 spans/s).
- **Inspector shared-media tabs** are now real: Media/Files/Links/
  Voice load from `searchChatMessages` filters via a new FilesManager
  (`downloadFile`, `cancelDownloadFile`, `getFile`, `getRemoteFile`,
  `addFileToDownloads`) and `Session::applySharedMedia`, with a 2-column
  thumbnail grid, loading spinner, and honest empty states.
- **History media rendering:** photo/video/animation/sticker/video-note
  thumbnails (clickable, with duration overlay), voice/audio waveform
  rows, document rows with download progress — the caption is the bubble
  text. Mock data: a "Media" chat (photo, video, voice, audio,
  document, GIF) backed by the fixture files in `tests/fixtures/`
  (ffmpeg CLI) when they are present — the binary fixtures were
  removed from the repo (the tests generate their media in-test now,
  see `tests/media_gen.h`), so a plain checkout seeds no Media chat —
  plus two mock stories for Alice.
- **Tests:** `ctest` now runs 9 suites, all passing — `test_media`
  (82 checks: loader priority/dedup/re-queue, RangeFile gap reads,
  StreamPlayer local/stream, audio engine), `test_ffmpeg` (45 checks),
  `test_editor` (147 checks). Release build: **0 warnings**.
- Verified headless in `--mock` mode with screenshots
  (`/tmp/telim-shots/`): media chat with all six media rows, photo
  viewer (zoom 75%, Flip H/V, Fit, 100%, 1/6 album), video viewer
  (decoded frame, Pause, seek 0:01/0:03, volume, 1x, PiP), full-screen
  photo editor (crop handles, Flip/Rotate/Draw/Ratio, Done), stories
  viewer, inspector Media + Files tabs with real entries, QR login
  screen still renders. **Live-media verification is untestable here**
  (sandbox egress blocks all direct TCP to Telegram) — what would
  verify it: flip `other_tcp` Deny→Ask, or a machine with direct
  egress, then a real photo/video download through the range watcher.

**Deferred (not dropped):** video/audio timelines in the editor (P3);
animated/GIF export and the 10 MB GIF gate; theme preview mode and poll
voting in the viewer; live-stream view (custom media-engine P3 work
shared with `calls/`); OCR word-drag selection and Translate/Show
original for recognised text (see below); in-chat search; reactions
sending (display only).

## OCR (text recognition) — tesseract as a runtime recommendation

Text recognition in the media viewer ("Recognise text" on a photo)
is done by the platform OCR engine, never by Telim itself and never
by TDLib — there is no TDLib equivalent. On Linux the engine is
[Tesseract](https://github.com/tesseract-ocr/tesseract) (Apache 2.0).
Telim finds the `tesseract` binary on `PATH` at runtime, runs it
over the image (`stdout --psm 6 -l <lang> tsv`) and parses the word
boxes + confidences. **It is never linked, never vendored, and never
required at build time** — the app builds and runs with zero OCR
engine installed.

- **What you get with it:** the OCR panel shows the engine version
  (`tesseract 5.3.4`), the recognised text with a Copy button, a
  per-word list with confidence, and a language picker offering the
  languages the engine reports (`tesseract --list-langs`; "eng" by
  default, "eng" only when the engine reports nothing). Startup
  probes the engine once; the result is shown in Settings › Advanced
  › Text recognition (OCR) and in the panel. Unknown languages fail
  honestly (the engine exits non-zero) — no text is ever faked.
- **What happens without it:** the panel says "OCR is not available"
  with the install hint, Settings shows "not installed", and
  everything else works. A blank image recognises nothing and says
  so.
- **Install it:**
  - Linux (Debian/Ubuntu): `sudo apt install tesseract-ocr tesseract-ocr-eng`
    (more languages: `tesseract-ocr-<code>`, e.g. `tesseract-ocr-fas`).
  - macOS: `brew install tesseract` (all language data: `brew install tesseract-lang`).
  - Windows: the UB Mannheim installer
    (`tesseract-ocr-w64-setup-*.exe`, linked from the official
    tesseract install guide) or `winget install UB-Mannheim.TesseractOCR`;
    add `C:\Program Files\Tesseract-OCR` to `PATH`.
  - Verify with `tesseract --version` and `tesseract --list-langs`.
- **Why no bundled engine:** a vendored tesseract would mean
  shipping the engine binary + ~2 MB per language of traineddata +
  its Leptonica/shared-library chain inside this repo, and keeping
  that build working on every platform Telim targets — out of scope
  for this repo. The system package manager is the distribution
  route; Telim treats the engine as an optional platform service,
  like a system spellchecker. (Same reason nothing is `find_program`
  hard-failed in CMake.)
- **Sandbox note (this VM):** plain `apt-get install tesseract-ocr`
  fails here — a broken clang-18 dependency state blocks *all* apt
  installs. The working route is downloading the noble .debs and
  stage-extracting them into `/usr/local` (tesseract 5.3.4, verified
  2026-12-09):
  `apt-get download tesseract-ocr tesseract-ocr-eng tesseract-ocr-osd libtesseract5 liblept5 libgif7`
  then extract each with `dpkg-deb -x <deb> <stage>` and copy
  `stage/usr/*` into `/usr/local`, `ldconfig`, and check
  `TESSDATA_PREFIX=/usr/local/share/tesseract-ocr/5/tessdata tesseract --list-langs`.
  The .debs and a one-command script live in
  `~/workspace/telim/tesseract-restore/restore.sh` (same pattern as
  the FFmpeg 6.1 restore); `/usr/local` is wiped on VM restarts, so
  re-run the script after one. Telim itself needs no
  `TESSDATA_PREFIX`: when it is unset and the `/usr/local` tessdata
  dir exists, `src/media/ocr.cpp` sets it for the engine runs
  (a system install at `/usr` needs nothing).
- **Deferred, not dropped:** Translate / Show original for
  recognised text (translation is a separate provider, not part of
  the OCR module) and word-drag selection over the photo (needs a
  text-selection-over-image primitive CUI does not have). The panel's
  Copy button covers copy; the per-word list covers confidence.


## Status: Core Messaging — dialogs, history, chat helpers, PeerListBox

Built 2026-12-09 on top of login+shell (local only, not pushed):

- **Dialogs** (`dialogs/` note): real chat list over the foundation
  Session — 62px rows (56px compact), PINNED/RECENT sections, folder
  tabs (All/Unread/Groups/Channels), archive band (expands inline;
  the archive *action* is an explicit TODO — TDLib 1.8.71 has no
  archive function), unread badges (grey when muted, `@N` mention
  marker), typing indicators, list search plus global search
  (`searchChats` + `searchMessages` with CHATS / MESSAGES results).
  Chat-row context menu (Mute — live via `setChatNotificationSettings`,
  Mark as read, Pin, Archive disabled, not fake).
- **History** (`history/` note): message list with date dividers and
  sender grouping, reply quotes, forwarded headers, "(edited)" marks,
  reaction display, per-message context menu (Reply, Forward, Copy
  text, Delete, React, Edit on own messages), composer with emoji
  button and autocomplete (mentions, emoji shortcodes), reply-to bar
  parked per-chat in the draft, edit bar, pinned-message bar wired
  from `getChatPinnedMessage` (honest empty state where no data), inline
  keyboards and custom reply keyboards above the composer, Failed +
  Retry. Mock dev override `TELIM_DEBUG_PINNED=1` seeds the pinned bar
  for screenshots.
- **Chat helpers + menus** (`chat_helpers/` + `menu/` notes): emoji /
  sticker picker entry, autocomplete, bot-keyboard rendering, compose
  helpers, context-menu builders shared by dialogs and history.
  `Session::messageFromTl` now reads `sender_id` (the TDLib field —
  the old `message_sender_id` read left every senderId 0) and parses
  forward origin, edit date and reactions; `Session` gained `peers()`
  and `stickerSetIds()` enumeration accessors.
- **PeerListBox** (`boxes/` note, the shared picker): reusable CUI
  dialog over the foundation model — search, CONTACTS / GROUPS
  sections, single- and multi-select — used for the new-chat flow
  (pencil button) and for forwarding (message menu → Forward →
  pick a chat → the copy lands with a "Forwarded from …" header).
- **Tests wired into CMake:** `ctest` now runs all six suites
  (`test_foundation`, `test_fluid`, `test_qr`, `test_login_shell`,
  `test_dialogs_history` — 107 checks, `test_chat_helpers_boxes` —
  128 checks), closing the hand-compiled-only gap.
- Verified headless in `--mock` mode: dialogs list, history with
  replies/edited/forwarded/pinned bar, forward end-to-end, reply
  parked per-chat, PeerListBox new-chat and forward flows, QR login
  screen still renders (`telim-core-*.png`). Live-chat verification
  is still blocked by the sandbox egress gateway (see below), not by
  Telim.

> **[Correction, 16 Dec 2026 — chat-list batch 1]** The archive claim in this paragraph was wrong: TDLib archives with `addChatToList chat_list:chatListArchive` (and unarchives with `chatListMain`). Archive / Unarchive is implemented now — see "Chat-list batch 1" at the top of this file.

**Deferred (not dropped):** other `boxes/` beyond PeerListBox
(send-files/share editors — need the media pipeline; GIFs picker tab —
needs inline-bot results; masks picker tab — needs mask sticker sets);
in-chat search; jump-to-message from global search / pinned bar
(needs scroll-to-message, P2); multi-line composer (`kit::field` is
single-line); schedule-date and custom-mute-duration pickers (markers
only — never a fake send); reactions sending (display only for now).

## Status: Fluid — Telegram Fluid redesign (on top of P1)

P1 (TDLib wiring, real login) is done. The Fluid phase applies the
Telegram Fluid redesign to the client as native C/CUI (design bundle:
`~/workspace/telim-design/telegram-redesign/` — `preview.html` is a
design reference only, never shipped):

- **4-column layout at 1440×900:** rail 76 / chat list 320 / message
  area / inspector 306, with the responsive rules from the design
  system — below 1180px the inspector becomes an overlay popover
  (panel button in the chat header), 900–1179 list 290, 720–899 compact
  rail 64 + list 260, below 720 a single workspace (list or chat, with
  a Back button). List and inspector widths are draggable splits and
  persist, as do theme, density and inspector visibility, in
  `~/.config/telim/fluid.conf`.
- **Fluid themes from `tokens.json`:** light accent `#2163E8`, dark
  accent `#78A8FF`, applied every frame on top of CUI's theme system
  (`src/ui/fluid/theme.{h,cpp}`). Toggle from the rail (moon/sun) or
  Settings. The in-app setting wins over CUI's `CUI_THEME` env var.
- **Rail** (profile avatar, Chats / Personal / Groups / Channels /
  Bots / Saved / Archive filters with real unread badges), **chat
  tabs** (All / Unread / Groups / Channels), **search** (Ctrl+K
  focuses it), **PINNED / RECENT sections** (pinned state read from
  TDLib chat positions in live mode), **inspector** (profile, status,
  shared-media tabs), **per-chat drafts** (a draft survives switching
  chats and returns with the chat), and a working **Settings dialog**
  (Light/Dark, compact density, reduced motion).
- **Modules** (`src/ui/fluid/`, per the bundle's `AGENT_PROMPT.md`):
  `theme`, `layout` (pure responsive rules), `state` (persisted UI
  state), `widgets` (rail item, tab bar, chat row), `screens`
  (inspector). The adapter to TDLib is unchanged from P1
  (`onSelectChatLive`, `sendTextMessage`, `markChatRead` in
  `src/main.cpp`); no network calls happen in paint callbacks.
- **Bug fixed on the way in:** P1 left the P0 placeholder chats in the
  list alongside live chats after login; the list is now cleared the
  first time authorization reaches Ready.

**Screenshots (headless, 2026-12-08):** `telim-fluid-light.png` and
`telim-fluid-dark.png` (1440×900), `telim-fluid-1024.png` (1024×768),
`telim-fluid-setup.png` (login setup screen) — in
`~/workspace/your_files/`.

**Not yet built (Fluid scope):** stories row (no stories backend in
P1 — the row is omitted rather than faked), pinned-message strip (no
pinned-message data in P1), inspector member list and shared-media
content (tabs show an honest empty state), new-chat flow, in-chat
search, calls UI beyond the existing P3 toasts, and the full Settings
screens (language, notifications, storage, account). See "Known
limits" for the measured deviations from the reference screenshots.

## Status: Login + Shell — QR-first login, window/tray controller, CUI kit

Built 2026-12-09 on top of the foundation tranche (local only, not pushed):

- **QR-first login** (`intro/` note): the welcome screen goes to the QR
  screen; phone is the fallback. The QR code is rendered as a real image
  in CUI from a fresh QR encoder (`src/ui/qr.{h,cpp}` — byte mode,
  versions 1–10, EC L/M/Q/H, spec-minimum mask choice; verified
  bit-identical to the Python `qrcode` reference at forced masks, and
  the on-screen pixels match the encoder output 1089/1089 modules).
  Four code-screen variants from `CodeInfo` (Telegram-message with resend,
  SMS with voice-call countdown, Fragment URL, email pattern), email-address
  login, password screen with recovery mode and reset-account confirm,
  registration with the terms gate. QR → phone needs a fresh database:
  TDLib 1.8.71 has no call to leave `WaitOtherDeviceConfirmation`, so the
  fallback uses `TdClient::resetAuth()` (stop, delete DB files, restart).
  `api_id` is now also masked in the send-params debug log.
- **Shell** (`mainwindow/` + `mainwidget/` + `window/` + `tray/` notes):
  window controller with work modes (WindowAndTray / TrayOnly / WindowOnly),
  geometry persistence (`~/.config/telim/shell.conf`), first-show rules,
  passcode lock (salted SHA-256, 5-bad-tries flood, auto-lock timer),
  terms lock (persistent modal; decline goes through a second box and a
  delete confirm), setup-email lock flow, main menu from the rail
  (rows without a backend are disabled, never fake), window title from
  the active chat + unread counts, connecting strip (display-only —
  TDLib has no "Try now" action), notifications toggle state machine.
  Linux system tray on raw X11 (XEmbed protocol, unread badge, tray menu);
  no AppIndicator/D-Bus dependency.
- **CUI kit start** (`src/ui/kit.{h,cpp}`): digit-box code input
  (auto-advance via re-keyed autofocus — pinned CUI v1.5.0 has no
  `cui_focus_id`; that setter arrived in CUI after 1.5.0), field wrapper,
  confirm box, QR image widget. Scoped to what login + shell use.
- **UI-loop event block fixed:** the frame requests a timed wake
  (`cui_request_wakeup`: 0.25 s during login, 0.5 s when Ready), so auth
  and network updates redraw under Xvfb with no input. Verified headless:
  with throwaway credentials the app advances from "Connecting…" to the
  welcome screen on its own, and clicking "Start Messaging" reaches the
  QR screen (`telim-login-live-wake.png`, `telim-login-live-qr.png`).
- **Dev override:** `TELIM_LOGIN_SCREEN=qr|phone|code|code-sms|email|password|registration`
  with `--mock` renders that login screen with fake data for screenshots.

**Deferred (not dropped):** close-to-tray on window close (needs a CUI
close hook — the X11 backend quits on WM_DELETE_WINDOW with no hook);
passkey link on the QR screen (platform WebAuthn ceremony is P3);
password hint (needs `getPasswordState`, P2); sign-up profile photo
(after login via `setProfilePhoto`, P2); `cancelAuthenticationCode`
does not exist in TDLib — leaving the code screen cannot cancel it
server-side. Live login end-to-end is still blocked by the sandbox
egress gateway (see below), not by Telim.


## Status: P1 — TDLib wiring and real login

P0 (skeleton, mock data only) is done. P1 wires up TDLib and real login:

- **TDLib v1.8.71** (`tdlib/td`, commit `b04fce43`) built once and installed
  to `~/workspace/telim/tdlib-install`; Telim links `Td::TdJson` and talks
  to Telegram through TDLib's JSON interface (`src/tdlib_client.{h,cpp}`).
- **Login screens in CUI:** QR-first login (welcome → QR code as a real
  image → phone fallback), phone number → SMS/code → 2FA password →
  registration for new accounts (see "Login + Shell" above). The auth
  state machine is driven by `updateAuthorizationState`; TDLib parameters
  are sent automatically (in TDLib 1.8.71 `setTdlibParameters` takes flat
  fields — no `tdlibParameters` wrapper — and the database encryption key
  is one of them; there is no separate encryption-key step).
- **Session persistence:** TDLib's encrypted database in
  `~/.local/share/telim/tdlib` (override with `TELIM_DATA_DIR`) keeps the
  session, so a second launch goes straight to the chat list. The database
  encryption key is a random 32-byte value stored in that directory
  (`tdlib/key`).
- **Live chat list, history and sending:** once logged in, the chat list,
  message history and composer are driven by TDLib data
  (`getChats`/`getChat`/`getChatHistory`/`sendMessage`, plus
  `updateNewChat`/`updateChatLastMessage`/`updateNewMessage`).
  `--mock` still runs the P0 mock layout for UI development with no
  network at all.

**Not yet done / untested:** a real Telegram login end-to-end (needs the
user's phone number and the code they receive). Verified 2026-12-08: with
the user's own `api_id`/`api_hash` the client initialises TDLib and
reaches the phone-number login screen (headless smoke test, screenshot
`telim-p1-login.png`). Presence (online/last-seen), avatars, media
download/display, replies, and everything in P2/P3 are still to come.


## td_api mapping (P1 verdicts)

Checked against `td_api.tl` from TDLib v1.8.71 (full note:
`~/workspace/analysis/Telim-p1-tdapi-mapping.md`). Every "Verify P1" /
"Unverified" row from the roadmap now has a verdict. Headline: almost
everything is TDLib-covered — including secret chats
(`createNewSecretChat`, implemented in TDLib), Passport, Instant View
data (`getWebPageInstantView`), voice transcription (`recognizeSpeech`),
passkeys, Stars, stories and payments. The only remaining custom items
are **call media transport** (signalling is TDLib; no tgvoip/RTP in
TDLib), the **TON wallet + BOC handling** (no `getWallet` in `td_api.tl`),
and the **Web Apps/games webview host** (data via `getWebAppUrl`; the
webview + JS bridge is Telim's). All three are P3, fresh code modelled on
the reference's behaviour, never copied.

## Roadmap (condensed)

Full inventory: see `Telim-roadmap.md` (goal document) — **every**
Telegram Desktop `SourceFiles` section (44 directories + top-level files),
each with its CUI equivalent and phase. Nothing is dropped; P3 is
mandatory, not optional.

- **P0 — Skeleton (done):** CMake + CUI window, 3-pane mock layout,
  search, composer, theme toggle. No network.
- **P1 — MVP chat (done 2026-12-08):** TDLib wiring, login (phone + code, QR),
  session persistence, real chat list, 1-1/group text send/receive,
  history. Verified headless: client reaches the phone login screen with
  the user's credentials; live login end-to-end still needs the user's
  phone number + code. In-chat search and photo display are still open
  in P1.
- **P2 — Everyday features:** replies, forwards, edit/delete and the
  dialogs/history core are done (2026-12-09, core messaging tranche);
  media is done (2026-12-09, media tranche: streaming design, media
  viewer, photo editor, stories viewer, audio engine, inspector
  shared-media tabs); still open in P2: reactions sending,
  stickers/emoji/GIFs, folders, archive action (no TDLib function in
  1.8.71), contacts, notifications, settings, scheduled messages,
  polls, bots/inline, saved messages.
- **Fluid — Telegram Fluid redesign (done 2026-12-08, on top of P1):**
  4-column layout, Fluid themes, rail + tabs + PINNED/RECENT, inspector,
  per-chat drafts, working appearance settings. Verified headless at
  1440×900 light/dark and 1024×768; stories row, inspector
  members/media content and full Settings screens remain open (see above).
- **P3 — Advanced & completion (mandatory):** voice/video calls, stories,
  channels admin + statistics, payments, Telegram Stars/gifts, wallet
  (TON), Instant View, Passport, data export, themes,
  translation/transcription, business features, Web Apps/games, updater,
  test harness — every remaining section, including the three custom items
  above.

> **[Correction, 16 Dec 2026 — chat-list batch 1]** The archive claim in this paragraph was wrong: TDLib archives with `addChatToList chat_list:chatListArchive` (and unarchives with `chatListMain`). Archive / Unarchive is implemented now — see "Chat-list batch 1" at the top of this file.

Full parity is a long multi-phase programme; each P3 item is a subsystem on
its own in the reference (calls ~46k lines, wallet ~76k, Instant View
~114k in tdesktop).

## Known limits

- CUI has no screen-reader support, and Arabic/Persian text shaping is
  partial/experimental (single-line fields only, with
  `CUI_TEXT_SHAPING=ON`). **This build has shaping OFF**
  (`CUI_TEXT_SHAPING=OFF` in the build cache), so RTL/shaping/IME
  support is *not* claimed: Persian/Arabic chat text renders unshaped
  and the layout does not mirror. Enabling CUI's experimental shaping
  is a separate decision (it covers static RTL lines only).
- **Fluid deviations from the reference screenshots** (measured, not
  hidden): in dark mode outgoing bubbles use the dark accent `#78A8FF`
  with dark text instead of the token's `#245BC9` with white text,
  because CUI's chat component derives outgoing bubbles from the
  accent token; rail nav items are 72px wide (not the spec's 60) so
  the label and unread badge fit; CUI has no megaphone or bot glyph,
  so Channels uses the Radio icon and Bots the At-sign; below 1180px
  the inspector is an overlay popover rather than a docked panel, and
  it starts closed at narrow widths until the panel button is pressed
  (Esc/outside-click dismissal wins over the persisted open state).
- CUI's chat component still renders a "?" avatar placeholder on
  grouped incoming bubbles (pre-existing since P0, unchanged by Fluid).
- No tdesktop code is in this repository. Behaviour is re-implemented
  from the Telegram API via TDLib.

