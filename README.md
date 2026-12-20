# Telim

Telim is a native desktop client for Telegram, written in C++17 with the
[CUI](https://github.com/yappologistic/CUI) immediate-mode UI library and
[TDLib](https://github.com/tdlib/td) as the Telegram core. Its interface
follows the **Telegram Fluid** design: a slim navigation rail, a flat chat
list, the conversation, and a collapsible info panel, in light and dark.

No Qt, no web view: one small native binary that talks to Telegram through
TDLib.

> Telim is under active development. The current status, open work and the
> development history are in [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md).

## Screenshots

Telim renders its own screenshots headlessly, so they can be regenerated at
any time from a build:

```sh
xvfb-run -a -s "-screen 0 1440x900x24" env CUI_SCREENSHOT=telim.png ./build/telim --mock
```

The layout matches the Fluid reference design: rail (76 px), chat list
(320 px), conversation, and info panel (306 px) at 1440×900, collapsing to
an overlay panel and then a single pane on smaller windows.

## Features

**Sign-in and security**
- QR-code login (scan from Telegram on your phone), with phone number,
  code (app, SMS, call, Fragment or email) and two-step-verification
  password as the alternative, including password hint and recovery
- New-account registration with the terms-of-service gate
- Encrypted local session: the next launch opens straight to your chats
- Local passcode lock with auto-lock

**Chat list**
- Your full chat list, with pinned and recent sections, unread, mention
  and muted badges, typing indicators and drafts
- Filters on the rail (Chats, Personal, Groups, Channels, Bots, Saved
  Messages, Archive) and tabs for All, Unread, Groups, Channels and your
  chat folders
- Archive and unarchive chats; the archive opens inline at the top of the
  list
- Mark chats as read or unread
- Pin, unpin and reorder pinned chats
- Mute for 1 hour, 8 hours, 2 days, 1 week, a custom duration, or forever
- Clear history, delete a chat (optionally for both sides where Telegram
  allows it), leave groups and channels, and delete groups or channels
  you own — each behind a confirmation that states exactly what happens
- Instant local search plus search across all chats and messages
  (`Ctrl K`)

**Conversations**
- Message history with date dividers, sender grouping, reply quotes,
  forwarded headers and edit marks
- Formatted messages and captions: bold, italic, underline, strikethrough, spoilers
  (tap to reveal), inline code and code blocks, and clickable links
- Smooth history that keeps your reading position while older messages
  load, with an "Unread messages" marker when you open a chat
- Jump to any message from the pinned bar, reply quotes, search or the
  calendar, even when it is far back in the history, and jump back
- Select several messages to copy, forward or delete them together
- Albums shown as a photo grid, voice messages with waveforms
- Multi-line composer with per-chat drafts, mentions, emoji, bot-command
  and hashtag autocomplete; it tells you when you cannot write in a chat
  (no rights, restricted, slow mode countdown) and offers Join or Mute
  where that applies
- Text formatting with shortcuts: bold, italic, underline,
  strikethrough, spoiler, code and links (`Ctrl B`, `Ctrl I`, `Ctrl U`,
  `Ctrl Shift X`, `Ctrl Shift P`, `Ctrl Shift M`, `Ctrl K`)
- Voice messages: hold the mic to record, release to send, click to
  record hands-free, slide left to cancel
- Send as yourself or as one of your channels where Telegram allows it
- Paste copied files to send them
- Search inside a chat (`Ctrl F`) with a sender filter, match counter
  and older/newer navigation
- Reply, edit, forward, copy, delete, pin and unpin, report and translate
  messages
- Reactions
- Send silently, send when online, and scheduled messages
- Send photos, videos and files, as albums or as documents, with captions
- Translate whole chats: a bar offers to translate chats in another
  language, with Show original, another target language, "Don't
  translate" and hide; translate single messages from the message menu
- Transcribe voice messages and round videos to text, with progress,
  collapsible text and a clear message when transcription is not
  available to you
- Bots: a "What can this bot do?" card and a Start button in new bot
  chats, start links (`t.me/<bot>?start=…`), the bot's menu button,
  a "/" command list, reply keyboards, inline keyboards with callback
  answers (toasts and alerts), link buttons that ask before opening,
  and switch-inline buttons; Mini Apps open in your web browser
- Inline bots in any chat: type `@bot query` to browse results, load
  more, and send one
- Ads in channels are labelled, with About, Hide and Report
- Pinned-message bar that cycles through every pin, and a list of all
  pinned messages with unpin and unpin all
- Polls and quizzes: vote, retract, see results and voters, stop your
  own poll, and create polls and quizzes with up to 12 options
- Checklists: tick tasks off, and create checklists with Telegram Premium
- Scheduled messages: see them per chat, send now, reschedule, edit or
  delete
- Comments on channel posts and reply threads in groups, with replies
  sent into the thread
- Forum groups: a topic list with unread and mention badges, topic
  search, and topic chats; create topics with a name, colour and
  custom emoji, edit, pin and reorder, close and reopen, hide General,
  and delete topics where your rights allow
- Saved Messages as chats grouped by where each message came from, with
  pinning, deleting a chat, and tags you can name and filter by
- Emoji, sticker and GIF panel in the composer: emoji by category with
  skin tones, recently used and keyword search; recent, favourite,
  installed and trending stickers with search, and sticker sets you can
  add, remove or archive; saved GIFs and GIF search
- Animated stickers (including video stickers) and custom emoji in
  messages

**Media**
- Photo viewer with zoom and pan, album navigation and saving
- Video player with seeking, speed and volume; progressive streaming
- Audio and voice-message player with playlist controls and MPRIS
  (desktop media keys)
- Stories row in the chat list with seen / unseen rings, View all, and
  hiding a chat's stories
- Stories viewer with reactions and replies
- Post your own stories (photo or video, caption, audience, duration,
  post to profile, protect content); see who viewed them, pin them to
  your profile, browse your archive and delete them
- Photo editor: crop, rotate, flip, enhance, draw, shapes, text,
  stickers, undo/redo
- Text recognition in photos when [Tesseract](https://github.com/tesseract-ocr/tesseract)
  is installed (optional)

**Profiles and settings**
- Info panel with quick Mute, Add and Search, members, shared media,
  files, links and voice messages
- Group members: search, admins list, add members, invite links, and
  remove, promote or demote members where your rights allow
- Create groups and channels with a photo, description, members and a
  public or private link
- Edit a group or channel: name, description, photo, public link,
  permissions, slow mode, allowed reactions, discussion group,
  signatures, content protection, history for new members and topics
- Administrators with per-right control and custom titles; removed
  users and per-member restrictions with a duration
- Invite links: create links with a name, expiry, usage limit or admin
  approval, see who joined, revoke and delete them; join a chat from
  an invite link with a preview
- Join requests: a bar for admins, accept or dismiss one by one or all
  at once
- Recent actions log with filters by action and by admin
- Leave, delete, block and report from the info panel, each with a
  confirmation
- Channel and message statistics, including revenue
- Account settings: name, bio, usernames, profile photo, birthday
- Privacy and security: privacy rules, blocked users, active sessions,
  connected websites, two-step verification, account self-destruct timer
- Notifications: on or off for private chats, groups and channels,
  message previews, mentions in muted chats, per-chat mute (1 hour,
  8 hours, 1 day, 7 days or forever) and an exceptions list
- Do not disturb: pause every notification for 1 hour, 8 hours, until
  tomorrow morning or a time you choose
- Data and storage: storage usage by type and by chat, clear the cache
  with a confirmation, how long to keep media and the cache size limit,
  and the download folder
- Automatic media download for Wi-Fi, mobile data and roaming, with
  Low / Medium / High presets and per-type size limits
- Proxies: add MTProto and SOCKS5 proxies (or paste a proxy link),
  switch between them, check their ping, remove them
- Chat folders: create and edit folders (included and excluded chats
  and chat types), reorder them, add recommended folders and share a
  folder with an invite link
- Notification sounds, settings search
- Translation: the language to translate into, the translate bar switch,
  and languages never to translate
- Interface language: choose from Telegram's official languages (shown
  by their native names, with search); the language downloads from
  Telegram, is kept for offline use and switches at once, no restart.
  Persian, Arabic, Hebrew and Urdu mirror the whole interface right to
  left (your own messages on the left, as in Telegram), with Persian
  digits as an option for Persian
- Every message is laid out in its own direction, so Persian, Arabic or
  Hebrew messages read right to left and English left to right in any
  interface language
- Appearance: System, Light or Dark theme, text size, compact density,
  reduced motion, chat backgrounds (your Telegram backgrounds, a colour
  or a gradient) and resizable, remembered column widths

**Premium, Stars and business**
- Telegram Premium: your status, the full feature list, and subscribing
  on Telegram's payment page, which opens in your browser
- Premium gift codes: check a code or a `t.me/giftcode` link and
  activate it; giveaway details on giveaway posts (whether you take
  part, the results and your prize); admins can start prepaid giveaways
- Gift Premium to someone, paid with Stars
- Stars: your balance and full transaction history (all, incoming,
  outgoing, refunds marked), subscriptions you pay in Stars with cancel,
  renew and rejoin, and Stars packages that open Telegram's purchase
  page in your browser
- Send Stars on channel posts (paid reactions) with amount presets, an
  anonymous option and the top senders
- Unlock paid photos and videos with Stars
- Boosts for channels and groups: level and progress, what the next
  level unlocks, your boost link, boosting with your Premium boosts, and
  the boosters list and gift-code boosts for admins
- Telegram Business: chat links (create, edit, copy, delete), a
  connected chatbot, quick replies, greeting and away messages, and
  opening hours ("Open now") and location on business profiles
- Payments in bot chats: invoices with a Pay button and receipts;
  Stars invoices are paid from your balance, and card providers that use
  their own payment page open it in your browser

**Desktop integration**
- Desktop notifications for new messages with the sender and a preview
  (or hidden), one notification per chat that updates as messages
  arrive and closes when you read the chat, and Open, Mark as read and
  Reply actions (reply right in the notification where the desktop
  supports it)
- A short notification sound of Telim's own, with an on/off switch
- One-to-one voice and video calls (in builds with the optional call
  engine, see [Voice and video calls](#voice-and-video-calls-optional)):
  incoming call panel with a ringtone of Telim's own, outgoing calls from
  the chat header, profile or info panel, mute, camera and screen
  sharing (X11), microphone / speaker / camera choice, the encryption
  emoji, a minimised call bar while you keep chatting, and a call
  rating afterwards
- Calls appear in chats as call entries ("Call (3:12)", "Missed call",
  "Declined video call")
- System tray icon with unread badge and menu (Linux / X11)
- Remembered window size and position

## Requirements

- Linux with X11 (Windows and macOS share the same CMake project through
  CUI, but are not yet tested)
- A C++17 compiler (GCC 11+ or Clang 14+) and CMake 3.14 or newer
- Libraries: X11, OpenSSL 3, zlib, FFmpeg (libavformat, libavcodec,
  libswscale, libswresample, libavfilter, libavutil) and PulseAudio
  (libpulse-simple)
- [TDLib](https://github.com/tdlib/td) v1.8.71 for Telegram access
  (building it also needs gperf)
- Your own Telegram API credentials (see [Configuration](#configuration))
- Optional: `tesseract-ocr` for text recognition in photos
- A font with Persian / Arabic glyphs for those languages, e.g.
  `fonts-vazirmatn` (Noto Sans Arabic or DejaVu Sans also work)
- Optional: rlottie (`librlottie-dev`) for animated stickers; without it
  they show as still images, and a colour emoji font (e.g.
  `fonts-noto-color-emoji`) for emoji

On Debian or Ubuntu:

```sh
sudo apt install build-essential cmake git gperf libx11-dev libssl-dev zlib1g-dev \
    libavformat-dev libavcodec-dev libswscale-dev libswresample-dev \
    libavfilter-dev libavutil-dev libpulse-dev librlottie-dev fonts-noto-color-emoji \
    fonts-vazirmatn
```

## Build and install

### 1. Build TDLib (once)

TDLib takes a while to compile (tens of minutes on a small machine; keep
`-j2` or lower if memory is tight):

```sh
git clone --depth 1 --branch v1.8.71 https://github.com/tdlib/td.git tdlib
cmake -S tdlib -B tdlib/build -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=$PWD/tdlib-install
cmake --build tdlib/build --target tdjson -j2
cmake --install tdlib/build --prefix $PWD/tdlib-install
```

### 2. Build Telim

Clone Telim next to `tdlib-install` (it looks in `../tdlib-install` by
default) or point `TDLIB_ROOT` at your TDLib install prefix:

```sh
git clone https://github.com/zeroexlive/Telim.git
cmake -S Telim -B Telim/build -DCMAKE_BUILD_TYPE=Release \
    -DTDLIB_ROOT=$PWD/tdlib-install
cmake --build Telim/build -j
```

The first configure downloads CUI v1.5.0 (pinned) through CMake
FetchContent.

Build options:

| Option | Default | Meaning |
|---|---|---|
| `-DTDLIB_ROOT=<prefix>` | `../tdlib-install` | Where TDLib is installed |
| `-DTELIM_ENABLE_TDLIB=OFF` | `ON` | Build without TDLib: only `--mock` mode works |
| `-DBUILD_TESTING=OFF` | `ON` | Skip the unit-test targets |

Run the tests with `ctest` from the build directory.

### Voice and video calls (optional)

Calls use Telegram's own call library,
[tgcalls](https://github.com/TelegramMessenger/tgcalls) (LGPL-3.0), on
top of [tg_owt](https://github.com/desktop-app/tg_owt) (WebRTC,
BSD-3-Clause). Build tg_owt first (see its README; Telim uses
commit `b0f6020`, audio backends on), then configure Telim with:

```sh
cmake -S Telim -B Telim/build -DCMAKE_BUILD_TYPE=Release \
    -DTDLIB_ROOT=$PWD/tdlib-install \
    -DTELIM_WITH_TGCALLS=ON -Dtg_owt_DIR=/path/to/tg_owt-build
```

tgcalls and rnnoise are downloaded at pinned versions unless you pass
`-DTELIM_TGCALLS_DIR=` / `-DTELIM_RNNOISE_DIR=`. Without the call engine
Telim builds and runs as usual, and the call buttons tell you calls are
not available in that build. If you distribute a binary with tgcalls
linked in statically, the LGPL requires letting users relink it; build
with `-DTELIM_TGCALLS_SHARED=ON` to keep tgcalls a shared library.
Without a working sound server calls still connect, but with no audio.

### 3. Run

```sh
./Telim/build/telim          # normal mode (needs credentials)
./Telim/build/telim --mock   # demo chats, no network, no account needed
```

`--mock` shows a local demo account so you can try the interface without
signing in; nothing is sent anywhere.

Useful environment variables:

| Variable | Effect |
|---|---|
| `TELIM_DATA_DIR` | Session database location (default `~/.local/share/telim/tdlib`) |
| `TELIM_WINDOW=1024x768` | Start with this window size (minimum 560x460) |
| `CUI_RENDERER=software` | Force the software renderer |
| `CUI_SCREENSHOT=shot.png` | Save a screenshot and quit |
| `TELIM_CALLS_FAKE_AUDIO=1` | Use a silent audio device for calls |

## Usage

**First run.** Telim opens on the welcome screen. Choose **Start
Messaging** and a QR code appears: on your phone, open Telegram →
Settings → Devices → Link Desktop Device and scan it. If you prefer, use
**Log in by phone number** instead and enter the code Telegram sends you,
then your two-step-verification password if you have one. Your session is
kept in an encrypted local database, so later launches open straight to
your chats.

**Everyday use.**
- `Ctrl K` jumps to search; `Esc` closes the topmost dialog or menu.
- Right-click a chat for its actions: mute, mark read or unread, pin and
  reorder, archive, clear, delete or leave.
- Right-click a message for reply, forward, copy, edit, pin, delete,
  select, react, report and translate.
- Click a reply quote to jump to the original message.
- `Enter` sends, `Shift+Enter` adds a new line.
- The rail's moon/sun button switches between light and dark; Settings
  sits at the bottom of the rail.

## Configuration

Telim needs your **own** Telegram `api_id` and `api_hash`. Get them free
at <https://my.telegram.org> → *API development tools* → create an
application. Do not reuse another client's credentials.

Provide them as environment variables:

```sh
export TELIM_API_ID=123456
export TELIM_API_HASH=0123456789abcdef0123456789abcdef
./Telim/build/telim
```

or in `~/.config/telim/api.env` (environment variables win over the
file):

```
TELIM_API_ID=123456
TELIM_API_HASH=0123456789abcdef0123456789abcdef
```

The values are never hard-coded, logged or entered in the UI; without
them Telim shows setup help instead of the login screen.

Other files Telim keeps:

| Path | Contents |
|---|---|
| `~/.local/share/telim/tdlib/` | TDLib's encrypted session database and its key |
| `~/.config/telim/fluid.conf` | Theme, density, column widths, panel visibility |
| `~/.config/telim/shell.conf` | Window geometry and passcode settings |
| `~/.config/telim/langpacks/` | Downloaded interface languages |

## Architecture

```
CUI (C99, immediate-mode UI)  ⇄  Telim app layer (C++17)  ⇄  TDLib (Telegram core, JSON API)
```

- **UI** — CUI draws everything in one window from one frame function.
  Fluid design tokens, layout rules and shared widgets live in
  `src/ui/fluid/`; screens and dialogs in `src/ui/` (`dialogs` chat list,
  `history` conversation, `chat_actions`, `menu`, `media_viewer`,
  `editor`, `settings`, `info`, …).
- **Requests** — `src/apiwrap/` and `src/api/managers.*` build TDLib
  requests and route responses; UI modules never send requests while
  drawing, they return actions that the app layer executes.
- **Model** — `src/data/` holds the session model (chats, users,
  messages, positions, files) updated from TDLib updates.
- **Telegram core** — TDLib handles networking, encryption and storage
  through its JSON interface (`src/tdlib_client.*`, `src/json.h`).
- **Media** — FFmpeg (decode only) and PulseAudio in `src/media/`.
- **Tests** — pure-logic unit tests in `tests/`, run with CTest.

## Contributing

Contributions are welcome through pull requests from a feature branch.

- Read [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md) first: build and test
  workflow, headless screenshots, conventions, current status and the
  development history.
- Write everything fresh. Telegram Desktop (tdesktop, GPLv3) may be used
  to understand *behaviour*, but none of its code may be copied into
  Telim.
- New UI follows the Fluid design tokens and the shared widgets in
  `src/ui/fluid/`.
- Keep logic testable: put it in pure functions with a test in `tests/`,
  keep `ctest` green and the build free of warnings.
- Attach light, dark and 1024×768 screenshots to UI changes.

## License

Telim's licence has not been chosen yet; until it is, all rights are
reserved by the project owner. Telim's own code is original. Third-party
components keep their licences: CUI is MIT, TDLib is Boost Software
License 1.0, and FFmpeg is LGPL 2.1+ (or GPL, depending on how your
system's FFmpeg was built; Telim links it as a shared library).
