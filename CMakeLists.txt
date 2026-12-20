cmake_minimum_required(VERSION 3.14)
project(Telim VERSION 0.3.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# CUI — immediate-mode C99 UI library, pinned to the v1.5.0 release.
# (CUI's own CMakeLists is version 1.5.0; see docs/getting-started.md.)
include(FetchContent)
FetchContent_Declare(
    cui
    GIT_REPOSITORY https://github.com/yappologistic/CUI.git
    GIT_TAG v1.5.0
    GIT_SHALLOW TRUE
)
# Batch 11: CUI's optional Arabic-script shaping + Unicode bidi (static
# text) for the Persian / Arabic / Hebrew interface and RTL messages.
set(CUI_TEXT_SHAPING ON CACHE BOOL "Shape static Arabic text with OpenType" FORCE)
FetchContent_MakeAvailable(cui)

# Batch 11: localisation (string table, language packs, plurals, text
# direction, locale formatting). Pure logic, compiled once and linked
# into the app and every test (screens call tr()).
add_library(telim_i18n STATIC src/ui/i18n.cpp src/ui/i18n_packs.cpp)
target_include_directories(telim_i18n PUBLIC src)
target_compile_options(telim_i18n PRIVATE -Wall -Wextra)

# TDLib — Telegram client library (JSON interface, td_json_client.h).
# Build it once from ~/workspace/telim/tdlib (v1.8.71) and install it to
# ~/workspace/telim/tdlib-install; or point -DTDLIB_ROOT=... at another
# install prefix. When TDLib is not found the build still succeeds, but
# without live login: the app then only runs in --mock mode, and
# TELIM_ENABLE_TDLIB is off (see src/tdlib_client.h for the stub).
option(TELIM_ENABLE_TDLIB "Link TDLib for live Telegram login/chat" ON)
if(TELIM_ENABLE_TDLIB)
    if(NOT TDLIB_ROOT)
        set(TDLIB_ROOT ${CMAKE_SOURCE_DIR}/../tdlib-install)
    endif()
    list(APPEND CMAKE_PREFIX_PATH ${TDLIB_ROOT})
    find_package(Td QUIET)
    if(NOT Td_FOUND)
        message(WARNING "TDLib not found under ${TDLIB_ROOT} (set -DTDLIB_ROOT=...); "
                        "building WITHOUT live login (mock mode only)")
        set(TELIM_ENABLE_TDLIB OFF)
    endif()
endif()

add_executable(telim src/main.cpp src/tdlib_client.cpp
               src/data/model.cpp
               src/api/managers.cpp
               src/apiwrap/api_wrap.cpp
               src/ui/qr.cpp src/ui/kit.cpp src/ui/shell.cpp src/ui/tray.cpp
               src/ui/window_icon.cpp
               src/ui/fluid/theme.cpp src/ui/fluid/layout.cpp
               src/ui/fluid/state.cpp src/ui/fluid/widgets.cpp
               src/ui/fluid/screens.cpp)
# Sub-module headers are included as "data/model.h", "api/managers.h",
# "apiwrap/api_wrap.h" from src/ (and from each other).
target_include_directories(telim PRIVATE src)
target_link_libraries(telim PRIVATE cui::cui)
if(UNIX AND NOT APPLE)
    # The tray module talks raw X11 (XEmbed system-tray protocol).
    find_package(X11 REQUIRED)
    target_link_libraries(telim PRIVATE X11::X11)
endif()
if(TELIM_ENABLE_TDLIB)
    target_link_libraries(telim PRIVATE Td::TdJson)
    target_compile_definitions(telim PRIVATE TELIM_ENABLE_TDLIB)
endif()
cui_app_target(telim)
target_compile_options(telim PRIVATE -Wall -Wextra)

# Media (P2 tranche): FFmpeg decode only, linked as a library — never
# vendored (install: apt install libavformat-dev libavcodec-dev
# libswscale-dev libswresample-dev libavfilter-dev libpulse-dev).
find_package(PkgConfig REQUIRED)
pkg_check_modules(FFMPEG REQUIRED libavformat libavcodec libswscale
                  libswresample libavfilter libavutil)
pkg_check_modules(PULSE REQUIRED libpulse-simple)
target_sources(telim PRIVATE
               src/media/ffmpeg_util.cpp
               src/media/streaming.cpp
               src/media/audio.cpp
               src/media/voice_recorder.cpp
               src/media/ocr.cpp
               src/media/demo_media.cpp
               src/ui/media_viewer.cpp
               src/ui/stories.cpp
               src/ui/player_bar.cpp
               src/ui/editor.cpp
               src/ui/editor_timelines.cpp
               src/ui/live_stream.cpp)
target_include_directories(telim PRIVATE
                           ${FFMPEG_INCLUDE_DIRS} ${PULSE_INCLUDE_DIRS})
target_link_libraries(telim PRIVATE ${FFMPEG_LIBRARIES} ${PULSE_LIBRARIES})

# Batch 12: calls. The call engine seam (calls/engine) with the mock
# backend, PulseAudio/PipeWire + V4L2 + X11 device lists, and — with
# -DTELIM_WITH_TGCALLS=ON and an installed tg_owt — the tgcalls backend
# that talks to Telegram (cmake/tgcalls.cmake; licences there and in
# docs/DEVELOPMENT.md). The call controller (src/calls/call_controller.cpp)
# is compiled with src/ui/calls.cpp into each target that uses it.
find_package(Threads REQUIRED)
pkg_check_modules(PULSE_FULL REQUIRED libpulse)
add_library(telim_call_engine STATIC src/calls/engine/call_engine.cpp
            src/calls/engine/devices.cpp)
target_include_directories(telim_call_engine PUBLIC src)
target_include_directories(telim_call_engine PRIVATE ${PULSE_FULL_INCLUDE_DIRS})
target_compile_options(telim_call_engine PRIVATE -Wall -Wextra)
target_link_libraries(telim_call_engine PUBLIC ${PULSE_FULL_LIBRARIES}
                      ${PULSE_LIBRARIES} X11::X11 Threads::Threads)
option(TELIM_WITH_TGCALLS "Link tgcalls + tg_owt for live Telegram calls" OFF)
set(TELIM_HAVE_TGCALLS OFF)
if(TELIM_WITH_TGCALLS)
    include(cmake/tgcalls.cmake)
endif()
if(TELIM_HAVE_TGCALLS)
    add_library(telim_tgcalls_backend STATIC src/calls/engine/tgcalls_engine.cpp)
    set_target_properties(telim_tgcalls_backend PROPERTIES
        CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
    target_include_directories(telim_tgcalls_backend PRIVATE src)
    target_link_libraries(telim_tgcalls_backend PUBLIC telim_tgcalls)
    target_compile_definitions(telim_call_engine PUBLIC TELIM_WITH_TGCALLS)
    target_link_libraries(telim_call_engine PUBLIC telim_tgcalls_backend)
endif()
target_sources(telim PRIVATE src/calls/call_controller.cpp)
target_link_libraries(telim PRIVATE telim_call_engine)

# Batch 8: animated (TGS) stickers render with rlottie (MIT), linked from
# the system (apt install librlottie-dev) and never vendored. Without it
# the build still succeeds and TGS stickers draw their static fallback.
option(TELIM_WITH_RLOTTIE "Render animated TGS stickers with a system rlottie" ON)
set(TELIM_HAVE_RLOTTIE OFF)
if(TELIM_WITH_RLOTTIE)
    pkg_check_modules(RLOTTIE QUIET rlottie)
    if(RLOTTIE_FOUND)
        set(TELIM_HAVE_RLOTTIE ON)
        message(STATUS "rlottie ${RLOTTIE_VERSION}: animated TGS stickers on")
    else()
        message(WARNING "rlottie not found (librlottie-dev): TGS stickers draw a static fallback")
    endif()
endif()
function(telim_use_rlottie target)
    if(TELIM_HAVE_RLOTTIE)
        target_compile_definitions(${target} PRIVATE TELIM_HAVE_RLOTTIE)
        target_include_directories(${target} PRIVATE ${RLOTTIE_INCLUDE_DIRS})
        target_link_directories(${target} PRIVATE ${RLOTTIE_LIBRARY_DIRS})
        target_link_libraries(${target} PRIVATE ${RLOTTIE_LIBRARIES})
    endif()
endfunction()
target_sources(telim PRIVATE src/media/sticker_anim.cpp)
telim_use_rlottie(telim)

# Batch 9: desktop notifications over org.freedesktop.Notifications (the
# D-Bus wire code shared with MPRIS — no libdbus), the notification
# centre, a generated notification tone (PulseAudio) and the settings
# fill-in screens (storage, auto-download, proxy, folders, appearance).
target_sources(telim PRIVATE
               src/platform/notifications.cpp
               src/platform/notify_center.cpp
               src/media/notify_sound.cpp
               src/ui/settings_extra.cpp
               src/ui/settings_extra_view.cpp)

# Batch 10: chat translation, voice / round-video transcription,
# sponsored messages and bots (start, info card, menu button, callback
# answers, inline mode).
target_sources(telim PRIVATE
               src/ui/msg_extras.cpp
               src/ui/bots.cpp)

# Wallet BOC builder (Worker A): cell hashing uses OpenSSL EVP SHA-256.
find_package(OpenSSL REQUIRED)
target_link_libraries(telim PRIVATE OpenSSL::Crypto)
# MTProto session layer: gzip_packed inflate.
find_package(ZLIB REQUIRED)
target_link_libraries(telim PRIVATE ZLIB::ZLIB)

# Core-messaging sources (dialogs/history/chat_helpers/menu/PeerListBox).
target_sources(telim PRIVATE
               src/ui/dialogs.cpp src/ui/chat_actions.cpp
               src/ui/history.cpp src/ui/composer.cpp src/ui/history_list.cpp src/ui/history_view.cpp src/ui/rich_text.cpp src/ui/polls.cpp
               src/ui/chat_helpers.cpp
               src/ui/completion.cpp
               src/ui/menu.cpp
               src/ui/boxes/peer_list_box.cpp
               src/ui/stories_strip.cpp
               src/ui/inspector.cpp
               src/ui/sections.cpp
               src/ui/admin.cpp
               src/ui/admin_view.cpp
               src/ui/forum.cpp
               src/ui/forum_view.cpp
               src/ui/stickers.cpp
               src/ui/stickers_view.cpp)

# Profiles + settings tranche (info panes, settings screens, profile
# parsing, local settings store).
target_sources(telim PRIVATE
               src/data/profile.cpp
               src/data/settings_store.cpp
               src/ui/premium.cpp src/ui/premium_view.cpp
               src/ui/settings.cpp
               src/ui/info.cpp
               src/ui/info_stats.cpp)

# Completion B tranche (secret chats, multi-account, close-to-tray
# setting, password hint, profile photo, MPRIS). The MPRIS service
# speaks the D-Bus wire protocol directly (no libdbus dependency).
target_sources(telim PRIVATE
               src/data/accounts.cpp
               src/data/secret_chat.cpp
               src/media/mpris.cpp)

# Features tranche (calls, inline bots, tgw, Passport, payments, IV,
# export, statistics, WebAuthn). The statistics screens extend the
# info/ statistics pane (src/ui/info_stats.cpp) rather than duplicating
# it.
# Call media foundation: RTP/RTCP, jitter buffer, SRTP, UDP
# transport behind the CallTransport seam. Loopback-proven only;
# live Telegram calls still need tgcalls E2E + Opus (TODO(P3)).
target_sources(telim PRIVATE
               src/calls/media/rtp.cpp
               src/calls/media/jitter.cpp
               src/calls/media/codec.cpp
               src/calls/media/srtp.cpp
               src/calls/media/udp_transport.cpp)
target_sources(telim PRIVATE
               src/ui/calls.cpp
               src/ui/call_panel.cpp
               src/ui/webauthn.cpp
               src/ui/inline_bots.cpp
               src/ui/tgw.cpp
               src/ui/passport.cpp
               src/ui/payments.cpp
               src/ui/iv.cpp
               src/ui/export.cpp)

# Wallet + News tracks (P3): TON wallet data layer (BOC, toncenter
# codecs, session model) + wallet UI, and the News feed model +
# custom-MTProto request builders + CUI News section. The signing
# engine, send-side BOC builder, live toncenter transport and News
# MTProto transport are still open — see src/wallet/wallet.h and
# src/news/news_requests.h; stubs refuse honestly, never fake.
# MTProto core foundation (staged): TL serialisation, crypto,
# auth-key exchange steps, MTProto 2.0 framing, loopback-only
# transport. No socket code, no live session — News/conference
# stubs report the foundation state honestly (src/mtproto/).
# Stage 2: TCP transport (intermediate/obfuscated2), session
# layer, access-hash cache + nested News builders. Still no live
# login/endpoint configured — stubs remain honest.
target_sources(telim PRIVATE
               src/mtproto/tl.cpp
               src/mtproto/crypto.cpp
               src/mtproto/auth.cpp
               src/mtproto/framing.cpp
               src/mtproto/transport.cpp
               src/mtproto/tcp_transport.cpp
               src/mtproto/session.cpp
               src/mtproto/access_hash.cpp
               src/mtproto/news_tl.cpp)
target_sources(telim PRIVATE
               src/wallet/boc.cpp
               src/wallet/cell.cpp
               src/wallet/boc_build.cpp
               src/wallet/toncenter.cpp
               src/wallet/journal.cpp
               src/wallet/wallet.cpp
               src/wallet/wallet_mapping.cpp
               src/ui/wallet.cpp
               src/news/news_model.cpp
               src/news/news_requests.cpp
               src/ui/news.cpp)

# Wallet signing engine (Worker B): TON mnemonic phrases + Ed25519
# signing + v4R2 wallet addresses (OpenSSL EVP; no libsodium).
# wallet_signer.cpp is the ISigner adapter over Worker A's
# src/wallet/boc_build.h seam; the merged build proves the seam.
# (OpenSSL was found + linked above, with the BOC builder.)
target_sources(telim PRIVATE
               src/wallet/mnemonic.cpp
               src/wallet/signer.cpp
               src/wallet/wallet_signer.cpp)

# Boxes B tranche (ringtones, account/self-destruction TTL, username,
# translate, URL auth): per-feature TDLib managers (see managers.h)
# + the five boxes (src/ui/boxes_b.cpp), wired into the settings
# screens, the message context menu (Translate) and the loginUrl
# inline-button flow in main.cpp.
target_sources(telim PRIVATE src/ui/boxes_b.cpp)

# Fluid Asset Pack v2: the pack's PNGs are binary and the snapshot push
# carries text only, so a curated subset is embedded as base64 text in
# the generated src/ui/fluid_assets_data.h (tools/generate_fluid_assets.py
# regenerates it from the pack copy in the workspace). The loader below
# decodes on demand and falls back to CUI glyphs when art is absent.
target_sources(telim PRIVATE src/ui/fluid_assets.cpp)

# Boxes group C: story boxes, reactions settings, star-gift /
# sticker-creator clusters, select-future-owner box.
target_sources(telim PRIVATE src/ui/boxes_c.cpp)

# Stream tranche: the live-stream segment feeder (polls
# getGroupCallStreams, fetches segments in time order, appends them
# to the StreamPlayer's growing RangeFile). The mock segment source
# lives in the same translation unit; main.cpp drives it in
# TELIM_DEBUG_LIVESTREAM_SEGMENTS mode.
target_sources(telim PRIVATE src/ui/live_stream_feeder.cpp)

# Tests — hand-compiled before this tranche; now CTest targets so
# `ctest` in the build dir runs them all. Each test compiles the
# sources it needs (see the compile command in each test file's
# header); none of them needs a display.
include(CTest)
if(BUILD_TESTING)
    add_executable(test_foundation tests/test_foundation.cpp
                   src/data/model.cpp src/data/secret_chat.cpp src/data/profile.cpp
                   src/api/managers.cpp
                   src/apiwrap/api_wrap.cpp src/tdlib_client.cpp)
    target_include_directories(test_foundation PRIVATE src)
    target_compile_options(test_foundation PRIVATE -Wall -Wextra)
    add_test(NAME foundation COMMAND test_foundation)

    add_executable(test_fixes tests/test_fixes.cpp
                   src/data/model.cpp src/data/secret_chat.cpp src/data/profile.cpp
                   src/api/managers.cpp
                   src/apiwrap/api_wrap.cpp src/tdlib_client.cpp)
    target_include_directories(test_fixes PRIVATE src)
    target_compile_options(test_fixes PRIVATE -Wall -Wextra)
    add_test(NAME fixes COMMAND test_fixes)

    add_executable(test_fluid tests/test_fluid.cpp
                   src/ui/fluid/layout.cpp src/ui/fluid/state.cpp)
    target_include_directories(test_fluid PRIVATE src)
    target_compile_options(test_fluid PRIVATE -Wall -Wextra)
    add_test(NAME fluid COMMAND test_fluid)

    add_executable(test_qr tests/test_qr.cpp src/ui/qr.cpp)
    target_include_directories(test_qr PRIVATE src)
    target_compile_options(test_qr PRIVATE -Wall -Wextra)
    add_test(NAME qr COMMAND test_qr)

    add_executable(test_login_shell tests/test_login_shell.cpp
                   src/ui/shell.cpp src/tdlib_client.cpp)
    target_include_directories(test_login_shell PRIVATE src)
    target_compile_options(test_login_shell PRIVATE -Wall -Wextra)
    if(TELIM_ENABLE_TDLIB)
        target_link_libraries(test_login_shell PRIVATE Td::TdJson)
    endif()
    add_test(NAME login_shell COMMAND test_login_shell)

    add_executable(test_dialogs_history tests/test_dialogs_history.cpp
                   src/ui/dialogs.cpp src/ui/chat_actions.cpp src/ui/history.cpp src/ui/composer.cpp src/ui/history_list.cpp src/ui/history_view.cpp src/ui/rich_text.cpp src/ui/polls.cpp
                   src/ui/menu.cpp src/ui/chat_helpers.cpp
                   src/ui/completion.cpp src/ui/inline_bots.cpp
                   src/ui/boxes/peer_list_box.cpp
                   src/data/model.cpp src/data/secret_chat.cpp src/data/profile.cpp
                   src/apiwrap/api_wrap.cpp
                   src/api/managers.cpp src/tdlib_client.cpp
                   src/ui/fluid/widgets.cpp src/ui/fluid/theme.cpp
                   src/ui/kit.cpp src/ui/qr.cpp
                   src/ui/fluid_assets.cpp src/media/ffmpeg_util.cpp)
    target_include_directories(test_dialogs_history PRIVATE src
                               ${FFMPEG_INCLUDE_DIRS})
    target_compile_options(test_dialogs_history PRIVATE -Wall -Wextra)
    target_link_libraries(test_dialogs_history PRIVATE cui::cui
                          ${FFMPEG_LIBRARIES})
    add_test(NAME dialogs_history COMMAND test_dialogs_history)

    # Chat-list batch 1: archive / read state / clear / delete / leave /
    # pinned order / mute plans, TDLib request shapes, position echoes.
    add_executable(test_chat_actions tests/test_chat_actions.cpp
                   src/ui/chat_actions.cpp src/ui/menu.cpp src/ui/dialogs.cpp
                   src/data/model.cpp src/data/secret_chat.cpp src/data/profile.cpp
                   src/apiwrap/api_wrap.cpp
                   src/api/managers.cpp src/tdlib_client.cpp
                   src/ui/fluid/widgets.cpp src/ui/fluid/theme.cpp
                   src/ui/fluid_assets.cpp src/media/ffmpeg_util.cpp)
    target_include_directories(test_chat_actions PRIVATE src
                               ${FFMPEG_INCLUDE_DIRS})
    target_compile_options(test_chat_actions PRIVATE -Wall -Wextra)
    target_link_libraries(test_chat_actions PRIVATE cui::cui
                          ${FFMPEG_LIBRARIES})
    add_test(NAME chat_actions COMMAND test_chat_actions)

    # History batch 2: virtualisation / anchoring / jump / selection /
    # typing / drafts / paging merges (pure logic).
    add_executable(test_history_core tests/test_history_core.cpp
                   src/ui/history_list.cpp src/ui/menu.cpp
                   src/data/model.cpp src/data/secret_chat.cpp src/data/profile.cpp
                   src/apiwrap/api_wrap.cpp
                   src/api/managers.cpp src/tdlib_client.cpp
                   src/ui/fluid/widgets.cpp src/ui/fluid/theme.cpp
                   src/ui/fluid_assets.cpp src/media/ffmpeg_util.cpp)
    target_include_directories(test_history_core PRIVATE src
                               ${FFMPEG_INCLUDE_DIRS})
    target_compile_options(test_history_core PRIVATE -Wall -Wextra)
    target_link_libraries(test_history_core PRIVATE cui::cui
                          ${FFMPEG_LIBRARIES})
    add_test(NAME history_core COMMAND test_history_core)

    # Batch 3: composer (formatting parser + entities, composer state
    # machine, record gesture, waveform packing, paste, layout), voice
    # encode, in-chat search navigation, ApiWrap request shapes.
    add_executable(test_composer tests/test_composer.cpp
                   src/ui/composer.cpp src/media/voice_recorder.cpp
                   src/ui/completion.cpp src/ui/history_list.cpp src/ui/menu.cpp
                   src/ui/inline_bots.cpp src/ui/boxes/peer_list_box.cpp
                   src/data/model.cpp src/data/secret_chat.cpp src/data/profile.cpp
                   src/apiwrap/api_wrap.cpp
                   src/api/managers.cpp src/tdlib_client.cpp
                   src/ui/fluid/widgets.cpp src/ui/fluid/theme.cpp
                   src/ui/fluid_assets.cpp src/media/ffmpeg_util.cpp)
    target_include_directories(test_composer PRIVATE src
                               ${FFMPEG_INCLUDE_DIRS} ${PULSE_INCLUDE_DIRS})
    target_compile_options(test_composer PRIVATE -Wall -Wextra)
    target_link_libraries(test_composer PRIVATE cui::cui
                          ${FFMPEG_LIBRARIES} ${PULSE_LIBRARIES})
    add_test(NAME composer COMMAND test_composer)

    # Batch 4: stories strip (rings, ordering, post/delete/pin/hide
    # requests, viewers/archive parsing), inspector (member rights,
    # sorting, badges, kick/promote/add requests, admins merge, media
    # grid, dangerous actions, tiles) and formatted-text layout.
    add_executable(test_stories_inspector tests/test_stories_inspector.cpp
                   src/ui/stories_strip.cpp src/ui/inspector.cpp
                   src/ui/rich_text.cpp src/ui/composer.cpp
                   src/ui/history_list.cpp src/ui/menu.cpp
                   src/data/model.cpp src/data/secret_chat.cpp src/data/profile.cpp
                   src/apiwrap/api_wrap.cpp
                   src/api/managers.cpp src/tdlib_client.cpp
                   src/ui/fluid/widgets.cpp src/ui/fluid/theme.cpp
                   src/ui/fluid_assets.cpp src/media/ffmpeg_util.cpp)
    target_include_directories(test_stories_inspector PRIVATE src
                               ${FFMPEG_INCLUDE_DIRS})
    target_compile_options(test_stories_inspector PRIVATE -Wall -Wextra)
    target_link_libraries(test_stories_inspector PRIVATE cui::cui
                          ${FFMPEG_LIBRARIES})
    add_test(NAME stories_inspector COMMAND test_stories_inspector)

    add_executable(test_chat_helpers_boxes
                   tests/test_chat_helpers_boxes.cpp
                   src/data/model.cpp src/data/secret_chat.cpp src/tdlib_client.cpp
                   src/ui/chat_helpers.cpp src/ui/menu.cpp
                   src/ui/boxes/peer_list_box.cpp
                   src/ui/fluid_assets.cpp src/media/ffmpeg_util.cpp)
    target_include_directories(test_chat_helpers_boxes PRIVATE src
                               ${FFMPEG_INCLUDE_DIRS})
    target_compile_options(test_chat_helpers_boxes PRIVATE -Wall -Wextra)
    target_link_libraries(test_chat_helpers_boxes PRIVATE cui::cui
                          ${FFMPEG_LIBRARIES})
    if(TELIM_ENABLE_TDLIB)
        target_link_libraries(test_chat_helpers_boxes PRIVATE Td::TdJson)
    endif()
    add_test(NAME chat_helpers_boxes COMMAND test_chat_helpers_boxes)

    # P2 media tests (no display needed; audio runs in silent mode
    # when no PulseAudio server is reachable).
    add_executable(test_media tests/test_media.cpp
                   src/media/streaming.cpp src/media/audio.cpp
                   src/media/ffmpeg_util.cpp)
    target_include_directories(test_media PRIVATE src
                               ${FFMPEG_INCLUDE_DIRS} ${PULSE_INCLUDE_DIRS})
    target_compile_options(test_media PRIVATE -Wall -Wextra)
    target_link_libraries(test_media PRIVATE ${FFMPEG_LIBRARIES}
                          ${PULSE_LIBRARIES})
    add_test(NAME media COMMAND test_media)

    add_executable(test_ffmpeg tests/test_ffmpeg.cpp
                   src/media/ffmpeg_util.cpp)
    target_include_directories(test_ffmpeg PRIVATE src ${FFMPEG_INCLUDE_DIRS})
    target_compile_options(test_ffmpeg PRIVATE -Wall -Wextra)
    target_link_libraries(test_ffmpeg PRIVATE ${FFMPEG_LIBRARIES})
    add_test(NAME ffmpeg COMMAND test_ffmpeg)

    add_executable(test_editor tests/test_editor.cpp src/ui/editor.cpp
                   src/ui/editor_timelines.cpp src/media/ffmpeg_util.cpp
                   src/ui/fluid_assets.cpp)
    target_include_directories(test_editor PRIVATE src
                               ${FFMPEG_INCLUDE_DIRS})
    target_compile_options(test_editor PRIVATE -Wall -Wextra)
    target_link_libraries(test_editor PRIVATE cui::cui ${FFMPEG_LIBRARIES})
    add_test(NAME editor COMMAND test_editor)

    # Profiles + settings tranche: settings index/deep links, store
    # round-trip, member lists, statistics parse + XLSX export,
    # archive-band count, edit-draft stash. No display needed.
    add_executable(test_profiles_settings tests/test_profiles_settings.cpp
                   src/data/model.cpp src/data/secret_chat.cpp src/data/profile.cpp
                   src/data/settings_store.cpp src/ui/settings.cpp
                   src/ui/premium.cpp src/ui/premium_view.cpp
                   src/ui/boxes_b.cpp src/ui/boxes_c.cpp src/ui/info.cpp
                   src/ui/info_stats.cpp src/ui/history.cpp src/ui/composer.cpp src/ui/history_list.cpp src/ui/history_view.cpp src/ui/rich_text.cpp src/ui/polls.cpp
                   src/ui/dialogs.cpp src/ui/chat_actions.cpp src/ui/shell.cpp src/ui/menu.cpp
                   src/ui/chat_helpers.cpp src/ui/completion.cpp
                   src/ui/inline_bots.cpp src/ui/boxes/peer_list_box.cpp
                   src/api/managers.cpp src/apiwrap/api_wrap.cpp
                   src/tdlib_client.cpp src/ui/fluid/widgets.cpp
                   src/ui/fluid/theme.cpp src/ui/kit.cpp src/ui/qr.cpp
                   src/ui/wallet.cpp src/wallet/wallet.cpp
                   src/wallet/wallet_mapping.cpp
                   src/wallet/cell.cpp src/wallet/boc_build.cpp
                   src/wallet/boc.cpp src/wallet/mnemonic.cpp
                   src/wallet/journal.cpp src/wallet/toncenter.cpp
                   src/wallet/signer.cpp src/wallet/wallet_signer.cpp
                   src/ui/fluid_assets.cpp src/media/ffmpeg_util.cpp
                   src/media/ocr.cpp
                   src/ui/settings_extra.cpp src/ui/settings_extra_view.cpp
                   src/platform/notify_center.cpp)
    target_include_directories(test_profiles_settings PRIVATE src
                               ${FFMPEG_INCLUDE_DIRS})
    target_compile_options(test_profiles_settings PRIVATE -Wall -Wextra)
    target_link_libraries(test_profiles_settings PRIVATE cui::cui
                          ${FFMPEG_LIBRARIES} OpenSSL::Crypto)
    if(TELIM_ENABLE_TDLIB)
        target_link_libraries(test_profiles_settings PRIVATE Td::TdJson)
    endif()
    add_test(NAME profiles_settings COMMAND test_profiles_settings)

    # Features tranche: call state machine, passkey ceremony, inline
    # results, tgw bridge, Passport/Payment forms, IV page model, export
    # formatting, statistics aggregation. No display needed.
    add_executable(test_calls tests/test_calls.cpp
                   src/calls/call_controller.cpp
                   src/ui/calls.cpp src/data/model.cpp src/data/secret_chat.cpp src/tdlib_client.cpp
                   src/mtproto/transport.cpp src/mtproto/tl.cpp
                   src/calls/media/rtp.cpp src/calls/media/jitter.cpp
                   src/calls/media/codec.cpp src/calls/media/srtp.cpp
                   src/calls/media/udp_transport.cpp)
    target_include_directories(test_calls PRIVATE src)
    target_compile_options(test_calls PRIVATE -Wall -Wextra)
    target_link_libraries(test_calls PRIVATE cui::cui OpenSSL::Crypto
                          telim_call_engine)
    if(TELIM_ENABLE_TDLIB)
        target_link_libraries(test_calls PRIVATE Td::TdJson)
    endif()
    add_test(NAME calls COMMAND test_calls)

    add_executable(test_webauthn tests/test_webauthn.cpp
                   src/ui/webauthn.cpp src/data/model.cpp src/data/secret_chat.cpp
                   src/tdlib_client.cpp)
    target_include_directories(test_webauthn PRIVATE src)
    target_compile_options(test_webauthn PRIVATE -Wall -Wextra)
    target_link_libraries(test_webauthn PRIVATE cui::cui)
    if(TELIM_ENABLE_TDLIB)
        target_link_libraries(test_webauthn PRIVATE Td::TdJson)
    endif()
    add_test(NAME webauthn COMMAND test_webauthn)

    add_executable(test_inline_bots tests/test_inline_bots.cpp
                   src/ui/inline_bots.cpp src/data/model.cpp src/data/secret_chat.cpp
                   src/tdlib_client.cpp)
    target_include_directories(test_inline_bots PRIVATE src)
    target_compile_options(test_inline_bots PRIVATE -Wall -Wextra)
    target_link_libraries(test_inline_bots PRIVATE cui::cui)
    if(TELIM_ENABLE_TDLIB)
        target_link_libraries(test_inline_bots PRIVATE Td::TdJson)
    endif()
    add_test(NAME inline_bots COMMAND test_inline_bots)

    add_executable(test_tgw tests/test_tgw.cpp
                   src/ui/tgw.cpp src/data/model.cpp src/data/secret_chat.cpp src/tdlib_client.cpp)
    target_include_directories(test_tgw PRIVATE src)
    target_compile_options(test_tgw PRIVATE -Wall -Wextra)
    target_link_libraries(test_tgw PRIVATE cui::cui)
    if(TELIM_ENABLE_TDLIB)
        target_link_libraries(test_tgw PRIVATE Td::TdJson)
    endif()
    add_test(NAME tgw COMMAND test_tgw)

    add_executable(test_passport tests/test_passport.cpp
                   src/ui/passport.cpp src/data/model.cpp src/data/secret_chat.cpp
                   src/tdlib_client.cpp)
    target_include_directories(test_passport PRIVATE src)
    target_compile_options(test_passport PRIVATE -Wall -Wextra)
    target_link_libraries(test_passport PRIVATE cui::cui)
    if(TELIM_ENABLE_TDLIB)
        target_link_libraries(test_passport PRIVATE Td::TdJson)
    endif()
    add_test(NAME passport COMMAND test_passport)

    add_executable(test_payments tests/test_payments.cpp
                   src/ui/payments.cpp src/data/model.cpp src/data/secret_chat.cpp
                   src/tdlib_client.cpp)
    target_include_directories(test_payments PRIVATE src)
    target_compile_options(test_payments PRIVATE -Wall -Wextra)
    target_link_libraries(test_payments PRIVATE cui::cui)
    if(TELIM_ENABLE_TDLIB)
        target_link_libraries(test_payments PRIVATE Td::TdJson)
    endif()
    add_test(NAME payments COMMAND test_payments)

    add_executable(test_iv tests/test_iv.cpp
                   src/ui/iv.cpp src/tdlib_client.cpp)
    target_include_directories(test_iv PRIVATE src)
    target_compile_options(test_iv PRIVATE -Wall -Wextra)
    target_link_libraries(test_iv PRIVATE cui::cui)
    if(TELIM_ENABLE_TDLIB)
        target_link_libraries(test_iv PRIVATE Td::TdJson)
    endif()
    add_test(NAME iv COMMAND test_iv)

    add_executable(test_export tests/test_export.cpp
                   src/ui/export.cpp src/tdlib_client.cpp)
    target_include_directories(test_export PRIVATE src)
    target_compile_options(test_export PRIVATE -Wall -Wextra)
    target_link_libraries(test_export PRIVATE cui::cui)
    if(TELIM_ENABLE_TDLIB)
        target_link_libraries(test_export PRIVATE Td::TdJson)
    endif()
    add_test(NAME export COMMAND test_export)

    add_executable(test_statistics tests/test_statistics.cpp
                   src/data/model.cpp src/data/secret_chat.cpp src/data/profile.cpp
                   src/data/settings_store.cpp src/ui/settings.cpp
                   src/ui/premium.cpp src/ui/premium_view.cpp
                   src/ui/boxes_b.cpp src/ui/boxes_c.cpp src/ui/info.cpp
                   src/ui/info_stats.cpp src/ui/history.cpp src/ui/composer.cpp src/ui/history_list.cpp src/ui/history_view.cpp src/ui/rich_text.cpp src/ui/polls.cpp
                   src/ui/dialogs.cpp src/ui/chat_actions.cpp src/ui/shell.cpp src/ui/menu.cpp
                   src/ui/chat_helpers.cpp src/ui/completion.cpp
                   src/ui/inline_bots.cpp src/ui/boxes/peer_list_box.cpp
                   src/api/managers.cpp src/apiwrap/api_wrap.cpp
                   src/tdlib_client.cpp src/ui/fluid/widgets.cpp
                   src/ui/fluid/theme.cpp src/ui/kit.cpp src/ui/qr.cpp
                   src/ui/wallet.cpp src/wallet/wallet.cpp
                   src/wallet/wallet_mapping.cpp
                   src/wallet/cell.cpp src/wallet/boc_build.cpp
                   src/wallet/boc.cpp src/wallet/mnemonic.cpp
                   src/wallet/journal.cpp src/wallet/toncenter.cpp
                   src/wallet/signer.cpp src/wallet/wallet_signer.cpp
                   src/ui/fluid_assets.cpp src/media/ffmpeg_util.cpp
                   src/media/ocr.cpp
                   src/ui/settings_extra.cpp src/ui/settings_extra_view.cpp
                   src/platform/notify_center.cpp)
    target_include_directories(test_statistics PRIVATE src
                               ${FFMPEG_INCLUDE_DIRS})
    target_compile_options(test_statistics PRIVATE -Wall -Wextra)
    target_link_libraries(test_statistics PRIVATE cui::cui
                          ${FFMPEG_LIBRARIES} OpenSSL::Crypto)
    if(TELIM_ENABLE_TDLIB)
        target_link_libraries(test_statistics PRIVATE Td::TdJson)
    endif()
    add_test(NAME statistics COMMAND test_statistics)

    # Wallet + News tracks: BOC + toncenter codecs, wallet session
    # model, News feed state machine + MTProto request builders.
    # Pure logic — no display needed.
    add_executable(test_gram tests/test_gram.cpp
                   src/wallet/boc.cpp src/wallet/toncenter.cpp)
    target_include_directories(test_gram PRIVATE src)
    target_compile_options(test_gram PRIVATE -Wall -Wextra)
    add_test(NAME gram COMMAND test_gram)

    add_executable(test_wallet tests/test_wallet.cpp
                   src/wallet/wallet.cpp)
    target_include_directories(test_wallet PRIVATE src)
    target_compile_options(test_wallet PRIVATE -Wall -Wextra)
    add_test(NAME wallet COMMAND test_wallet)

    add_executable(test_boc_build tests/test_boc_build.cpp
                   src/wallet/cell.cpp src/wallet/boc_build.cpp
                   src/wallet/boc.cpp)
    target_include_directories(test_boc_build PRIVATE src)
    target_compile_options(test_boc_build PRIVATE -Wall -Wextra)
    target_link_libraries(test_boc_build PRIVATE OpenSSL::Crypto)
    add_test(NAME boc_build COMMAND test_boc_build)

    # Wallet signing engine (Worker B): mnemonic -> seed -> Ed25519
    # keys -> v4R2 address, sign/verify, demo refusal, secure wipe.
    # Published vectors only; no network. Links wallet.cpp for the
    # isValidTonAddress cross-check. The WalletSigner adapter is not
    # tested here — it needs Worker A's boc_build.h seam.
    add_executable(test_signer tests/test_signer.cpp
                   src/wallet/mnemonic.cpp src/wallet/signer.cpp
                   src/wallet/wallet.cpp)
    target_include_directories(test_signer PRIVATE src)
    target_compile_options(test_signer PRIVATE -Wall -Wextra)
    target_link_libraries(test_signer PRIVATE OpenSSL::Crypto)
    add_test(NAME signer COMMAND test_signer)

    # Wallet signing tranche (worker C): TonWallet manager requests,
    # send builders, UI send flow with a fake signer, confirm gate,
    # and TDLib update/response routing. Offline only (stub TdClient).
    # The merged send path links the BOC builder + signing engine
    # (cell / boc_build / boc / mnemonic / signer / wallet_signer)
    # and OpenSSL, so the real build + sign flow is exercised.
    add_executable(test_wallet_sign tests/test_wallet_sign.cpp
                   src/ui/wallet.cpp src/wallet/wallet.cpp
                   src/wallet/wallet_mapping.cpp src/ui/kit.cpp
                   src/ui/qr.cpp src/tdlib_client.cpp src/api/managers.cpp
                   src/wallet/cell.cpp src/wallet/boc_build.cpp
                   src/wallet/boc.cpp src/wallet/mnemonic.cpp
                   src/wallet/journal.cpp src/wallet/toncenter.cpp
                   src/wallet/signer.cpp src/wallet/wallet_signer.cpp)
    target_include_directories(test_wallet_sign PRIVATE src)
    target_compile_options(test_wallet_sign PRIVATE -Wall -Wextra)
    target_link_libraries(test_wallet_sign PRIVATE cui::cui OpenSSL::Crypto)
    if(TELIM_ENABLE_TDLIB)
        target_link_libraries(test_wallet_sign PRIVATE Td::TdJson)
    endif()
    add_test(NAME wallet_sign COMMAND test_wallet_sign)

    # Wallet tail A: tonWalletTransactions / tonNfts response mapping
    # (all transaction types, unknown-type rows, NFT media fields)
    # plus panel-open request + @extra response wiring. Offline only
    # (fake hooks, fixture JSON from td_api.tl shapes).
    # (sources shared: ui/wallet.cpp pulls journal/toncenter/mapping)
    add_executable(test_wallet_mapping tests/test_wallet_mapping.cpp
                   src/ui/wallet.cpp src/wallet/wallet.cpp
                   src/wallet/wallet_mapping.cpp src/ui/kit.cpp
                   src/ui/qr.cpp src/tdlib_client.cpp src/api/managers.cpp
                   src/wallet/cell.cpp src/wallet/boc_build.cpp
                   src/wallet/boc.cpp src/wallet/mnemonic.cpp
                   src/wallet/journal.cpp src/wallet/toncenter.cpp
                   src/wallet/signer.cpp src/wallet/wallet_signer.cpp)
    target_include_directories(test_wallet_mapping PRIVATE src)
    target_compile_options(test_wallet_mapping PRIVATE -Wall -Wextra)
    target_link_libraries(test_wallet_mapping PRIVATE cui::cui
                          OpenSSL::Crypto)
    if(TELIM_ENABLE_TDLIB)
        target_link_libraries(test_wallet_mapping PRIVATE Td::TdJson)
    endif()
    add_test(NAME wallet_mapping COMMAND test_wallet_mapping)
    # Wallet tail C: passworded mnemonic import, wallet creation UI,
    # collectible transfer. Offline only (fake hooks/signer).
    add_executable(test_wallet_create tests/test_wallet_create.cpp
                   src/ui/wallet.cpp src/wallet/wallet.cpp
                   src/wallet/wallet_mapping.cpp src/ui/kit.cpp
                   src/ui/qr.cpp src/tdlib_client.cpp src/api/managers.cpp
                   src/wallet/cell.cpp src/wallet/boc_build.cpp
                   src/wallet/boc.cpp src/wallet/mnemonic.cpp
                   src/wallet/journal.cpp src/wallet/toncenter.cpp
                   src/wallet/signer.cpp src/wallet/wallet_signer.cpp)
    target_include_directories(test_wallet_create PRIVATE src)
    target_compile_options(test_wallet_create PRIVATE -Wall -Wextra)
    target_link_libraries(test_wallet_create PRIVATE cui::cui
                          OpenSSL::Crypto)
    if(TELIM_ENABLE_TDLIB)
        target_link_libraries(test_wallet_create PRIVATE Td::TdJson)
    endif()
    add_test(NAME wallet_create COMMAND test_wallet_create)
    # Wallet tail B: persistent send journal + live fee quote.
    # Offline, temp dir only; no real TON is ever sent.
    add_executable(test_wallet_journal tests/test_wallet_journal.cpp
                   src/ui/wallet.cpp src/wallet/wallet.cpp
                   src/wallet/wallet_mapping.cpp src/ui/kit.cpp
                   src/ui/qr.cpp src/tdlib_client.cpp src/api/managers.cpp
                   src/wallet/cell.cpp src/wallet/boc_build.cpp
                   src/wallet/boc.cpp src/wallet/mnemonic.cpp
                   src/wallet/journal.cpp src/wallet/toncenter.cpp
                   src/wallet/signer.cpp src/wallet/wallet_signer.cpp)
    target_include_directories(test_wallet_journal PRIVATE src)
    target_compile_options(test_wallet_journal PRIVATE -Wall -Wextra)
    target_link_libraries(test_wallet_journal PRIVATE cui::cui
                          OpenSSL::Crypto)
    if(TELIM_ENABLE_TDLIB)
        target_link_libraries(test_wallet_journal PRIVATE Td::TdJson)
    endif()
    add_test(NAME wallet_journal COMMAND test_wallet_journal)

    add_executable(test_news tests/test_news.cpp
                   src/news/news_model.cpp src/news/news_requests.cpp
                   src/ui/news.cpp
                   src/mtproto/transport.cpp src/mtproto/tl.cpp)
    target_include_directories(test_news PRIVATE src)
    target_compile_options(test_news PRIVATE -Wall -Wextra)
    target_link_libraries(test_news PRIVATE cui::cui)
    add_test(NAME news COMMAND test_news)

    # P2/P3 completion tranche (worker A): in-chat search + jump,
    # reactions, multi-line composer, GIF/masks tabs, schedule + mute
    # pickers, send-files / share / pin / delete boxes. Pure logic —
    # no display needed (render functions are link-checked via cui).
    add_executable(test_completion tests/test_completion.cpp
                   src/ui/completion.cpp src/ui/boxes/peer_list_box.cpp
                   src/ui/inline_bots.cpp src/ui/chat_helpers.cpp
                   src/ui/history.cpp src/ui/composer.cpp src/ui/history_list.cpp src/ui/history_view.cpp src/ui/rich_text.cpp src/ui/polls.cpp src/ui/dialogs.cpp src/ui/chat_actions.cpp src/ui/menu.cpp
                   src/data/model.cpp src/data/secret_chat.cpp src/data/profile.cpp
                   src/api/managers.cpp src/apiwrap/api_wrap.cpp
                   src/tdlib_client.cpp src/ui/fluid/widgets.cpp
                   src/ui/fluid/theme.cpp src/ui/kit.cpp src/ui/qr.cpp
                   src/ui/fluid_assets.cpp src/media/ffmpeg_util.cpp)
    target_include_directories(test_completion PRIVATE src
                               ${FFMPEG_INCLUDE_DIRS})
    target_compile_options(test_completion PRIVATE -Wall -Wextra)
    target_link_libraries(test_completion PRIVATE cui::cui
                          ${FFMPEG_LIBRARIES})
    add_test(NAME completion COMMAND test_completion)

    # Batch 5: polls / quizzes / checklists (parsing, vote logic, draft
    # validation, request shapes), scheduled messages (store, labels,
    # requests), pinned bar + list, reply threads / comments.
    add_executable(test_polls_threads tests/test_polls_threads.cpp
                   src/ui/sections.cpp
                   src/ui/completion.cpp src/ui/boxes/peer_list_box.cpp
                   src/ui/inline_bots.cpp src/ui/chat_helpers.cpp
                   src/ui/history.cpp src/ui/composer.cpp src/ui/history_list.cpp src/ui/history_view.cpp src/ui/rich_text.cpp src/ui/polls.cpp src/ui/dialogs.cpp src/ui/chat_actions.cpp src/ui/menu.cpp
                   src/data/model.cpp src/data/secret_chat.cpp src/data/profile.cpp
                   src/api/managers.cpp src/apiwrap/api_wrap.cpp
                   src/tdlib_client.cpp src/ui/fluid/widgets.cpp
                   src/ui/fluid/theme.cpp src/ui/kit.cpp src/ui/qr.cpp
                   src/ui/fluid_assets.cpp src/media/ffmpeg_util.cpp)
    target_include_directories(test_polls_threads PRIVATE src
                               ${FFMPEG_INCLUDE_DIRS})
    target_compile_options(test_polls_threads PRIVATE -Wall -Wextra)
    target_link_libraries(test_polls_threads PRIVATE cui::cui
                          ${FFMPEG_LIBRARIES})
    add_test(NAME polls_threads COMMAND test_polls_threads)

    # Batch 6: groups / channels administration (creation, settings,
    # permissions, admins, removed / restricted users, invite links,
    # join requests, admin log; TDLib request shapes).
    add_executable(test_groups_admin tests/test_groups_admin.cpp
                   src/ui/admin.cpp src/ui/admin_view.cpp
                   src/data/model.cpp src/data/secret_chat.cpp src/data/profile.cpp
                   src/api/managers.cpp src/apiwrap/api_wrap.cpp
                   src/tdlib_client.cpp)
    target_include_directories(test_groups_admin PRIVATE src)
    target_compile_options(test_groups_admin PRIVATE -Wall -Wextra)
    target_link_libraries(test_groups_admin PRIVATE cui::cui)
    if(TELIM_ENABLE_TDLIB)
        target_link_libraries(test_groups_admin PRIVATE Td::TdJson)
    endif()
    add_test(NAME groups_admin COMMAND test_groups_admin)

    # Batch 7: forum topics (parsing, ordering, updates, rights, menu,
    # request shapes, topic sends / histories) and Saved Messages
    # topics + tags; view routing into the thread view.
    add_executable(test_forum_topics tests/test_forum_topics.cpp
                   src/ui/forum.cpp src/ui/forum_view.cpp src/ui/admin.cpp
                   src/ui/sections.cpp
                   src/ui/completion.cpp src/ui/boxes/peer_list_box.cpp
                   src/ui/inline_bots.cpp src/ui/chat_helpers.cpp
                   src/ui/history.cpp src/ui/composer.cpp src/ui/history_list.cpp src/ui/history_view.cpp src/ui/rich_text.cpp src/ui/polls.cpp src/ui/dialogs.cpp src/ui/chat_actions.cpp src/ui/menu.cpp
                   src/data/model.cpp src/data/secret_chat.cpp src/data/profile.cpp
                   src/api/managers.cpp src/apiwrap/api_wrap.cpp
                   src/tdlib_client.cpp src/ui/fluid/widgets.cpp
                   src/ui/fluid/theme.cpp src/ui/kit.cpp src/ui/qr.cpp
                   src/ui/fluid_assets.cpp src/media/ffmpeg_util.cpp)
    target_include_directories(test_forum_topics PRIVATE src
                               ${FFMPEG_INCLUDE_DIRS})
    target_compile_options(test_forum_topics PRIVATE -Wall -Wextra)
    target_link_libraries(test_forum_topics PRIVATE cui::cui
                          ${FFMPEG_LIBRARIES})
    if(TELIM_ENABLE_TDLIB)
        target_link_libraries(test_forum_topics PRIVATE Td::TdJson)
    endif()
    add_test(NAME forum_topics COMMAND test_forum_topics)

    # Batch 8: stickers, emoji, GIFs (parsing, store and updates, set box
    # actions, emoji categories / skin tones / search, custom emoji and
    # frame caches, TGS via rlottie, WEBM via FFmpeg, request shapes,
    # view routing and sends).
    add_executable(test_stickers_emoji tests/test_stickers_emoji.cpp
                   src/ui/stickers.cpp src/ui/stickers_view.cpp
                   src/media/sticker_anim.cpp src/media/ffmpeg_util.cpp
                   src/ui/completion.cpp src/ui/boxes/peer_list_box.cpp
                   src/ui/inline_bots.cpp src/ui/chat_helpers.cpp
                   src/ui/menu.cpp
                   src/data/model.cpp src/data/secret_chat.cpp src/data/profile.cpp
                   src/api/managers.cpp src/apiwrap/api_wrap.cpp
                   src/tdlib_client.cpp src/ui/fluid/widgets.cpp
                   src/ui/fluid/theme.cpp src/ui/kit.cpp src/ui/qr.cpp
                   src/ui/fluid_assets.cpp src/ui/rich_text.cpp)
    target_include_directories(test_stickers_emoji PRIVATE src
                               ${FFMPEG_INCLUDE_DIRS})
    target_compile_options(test_stickers_emoji PRIVATE -Wall -Wextra)
    target_link_libraries(test_stickers_emoji PRIVATE cui::cui
                          ${FFMPEG_LIBRARIES} ZLIB::ZLIB)
    telim_use_rlottie(test_stickers_emoji)
    if(TELIM_ENABLE_TDLIB)
        target_link_libraries(test_stickers_emoji PRIVATE Td::TdJson)
    endif()
    add_test(NAME stickers_emoji COMMAND test_stickers_emoji)

    # Batch 9: notifications + settings fill-in (D-Bus Notify encoding
    # and a fake-bus round trip, notification policy / grouping /
    # actions / DND, the generated tone, storage, auto-download, proxy,
    # folder, background and exception request shapes and routing).
    add_executable(test_notify_settings tests/test_notify_settings.cpp
                   src/platform/notifications.cpp
                   src/platform/notify_center.cpp
                   src/media/notify_sound.cpp
                   src/media/mpris.cpp src/media/audio.cpp
                   src/media/ffmpeg_util.cpp
                   src/ui/settings_extra.cpp src/ui/settings_extra_view.cpp
                   src/data/model.cpp src/data/secret_chat.cpp src/data/profile.cpp
                   src/data/settings_store.cpp
                   src/api/managers.cpp src/apiwrap/api_wrap.cpp
                   src/tdlib_client.cpp)
    target_include_directories(test_notify_settings PRIVATE src
                               ${FFMPEG_INCLUDE_DIRS} ${PULSE_INCLUDE_DIRS})
    target_compile_options(test_notify_settings PRIVATE -Wall -Wextra)
    target_link_libraries(test_notify_settings PRIVATE cui::cui
                          ${FFMPEG_LIBRARIES} ${PULSE_LIBRARIES})
    if(TELIM_ENABLE_TDLIB)
        target_link_libraries(test_notify_settings PRIVATE Td::TdJson)
    endif()
    add_test(NAME notify_settings COMMAND test_notify_settings)

    # Batch 10: translation (language guess, bar rules, requests,
    # answers, mock), transcription (speech results, updates, errors,
    # trial), sponsored messages, bots (start links, info, start,
    # callback answers, inline paging) and the history hooks.
    add_executable(test_translate_bots tests/test_translate_bots.cpp
                   src/ui/msg_extras.cpp src/ui/bots.cpp
                   src/ui/inline_bots.cpp src/ui/chat_helpers.cpp
                   src/ui/menu.cpp
                   src/data/model.cpp src/data/secret_chat.cpp src/data/profile.cpp
                   src/api/managers.cpp src/apiwrap/api_wrap.cpp
                   src/tdlib_client.cpp src/ui/fluid/widgets.cpp
                   src/ui/fluid/theme.cpp src/ui/kit.cpp src/ui/qr.cpp
                   src/ui/fluid_assets.cpp src/media/ffmpeg_util.cpp)
    target_include_directories(test_translate_bots PRIVATE src ${FFMPEG_INCLUDE_DIRS})
    target_compile_options(test_translate_bots PRIVATE -Wall -Wextra)
    target_link_libraries(test_translate_bots PRIVATE cui::cui ${FFMPEG_LIBRARIES} ZLIB::ZLIB)
    if(TELIM_ENABLE_TDLIB)
        target_link_libraries(test_translate_bots PRIVATE Td::TdJson)
    endif()
    add_test(NAME translate_bots COMMAND test_translate_bots)

    # Batch 13: Premium, Stars, boosts, business, paid content —
    # request shapes, parsing, state transitions, Star amount
    # formatting, opening hours and the browser hand-off URLs.
    add_executable(test_premium_stars tests/test_premium_stars.cpp
                   src/ui/premium.cpp src/ui/premium_view.cpp
                   src/ui/menu.cpp
                   src/data/model.cpp src/data/secret_chat.cpp src/data/profile.cpp
                   src/api/managers.cpp src/apiwrap/api_wrap.cpp
                   src/tdlib_client.cpp src/ui/fluid/widgets.cpp
                   src/ui/fluid/theme.cpp src/ui/kit.cpp src/ui/qr.cpp
                   src/ui/fluid_assets.cpp src/media/ffmpeg_util.cpp)
    target_include_directories(test_premium_stars PRIVATE src ${FFMPEG_INCLUDE_DIRS})
    target_compile_options(test_premium_stars PRIVATE -Wall -Wextra)
    target_link_libraries(test_premium_stars PRIVATE cui::cui ${FFMPEG_LIBRARIES} ZLIB::ZLIB)
    if(TELIM_ENABLE_TDLIB)
        target_link_libraries(test_premium_stars PRIVATE Td::TdJson)
    endif()
    add_test(NAME premium_stars COMMAND test_premium_stars)

    # Batch 11: localisation — lookup, English fallback, plurals,
    # placeholders, text direction, locale formatting, pack cache and
    # the language-pack request / update shapes. Pure logic.
    add_executable(test_localisation tests/test_localisation.cpp)
    target_include_directories(test_localisation PRIVATE src)
    target_compile_options(test_localisation PRIVATE -Wall -Wextra)
    add_test(NAME localisation COMMAND test_localisation)

    add_executable(test_completion_b tests/test_completion_b.cpp
                   src/data/model.cpp src/data/profile.cpp
                   src/data/accounts.cpp src/data/secret_chat.cpp
                   src/media/mpris.cpp src/media/audio.cpp
                   src/media/ffmpeg_util.cpp
                   src/ui/shell.cpp src/api/managers.cpp
                   src/tdlib_client.cpp)
    target_include_directories(test_completion_b PRIVATE src
                               ${FFMPEG_INCLUDE_DIRS} ${PULSE_INCLUDE_DIRS})
    target_compile_options(test_completion_b PRIVATE -Wall -Wextra)
    target_link_libraries(test_completion_b PRIVATE cui::cui
                          ${FFMPEG_LIBRARIES} ${PULSE_LIBRARIES})
    if(TELIM_ENABLE_TDLIB)
        target_link_libraries(test_completion_b PRIVATE Td::TdJson)
    endif()
    add_test(NAME completion_b COMMAND test_completion_b)

    # Completion C: editor timelines (trim math + FFmpeg trim export),
    # live-stream viewer state, OCR pipeline, app-side demo media.
    # No display needed; the OCR run exercises the real tesseract
    # engine when one is installed and asserts the honest
    # Unavailable path when it is not. Tesseract is an OPTIONAL
    # runtime dependency only — never a build dependency (no
    # find_program failure, no link); see the README (OCR section).
    add_executable(test_completion_c tests/test_completion_c.cpp
                   src/ui/editor.cpp src/ui/editor_timelines.cpp
                   src/ui/live_stream.cpp src/media/ocr.cpp
                   src/media/demo_media.cpp src/media/streaming.cpp
                   src/media/audio.cpp src/media/ffmpeg_util.cpp
                   src/ui/fluid_assets.cpp)
    target_include_directories(test_completion_c PRIVATE src
                               ${FFMPEG_INCLUDE_DIRS} ${PULSE_INCLUDE_DIRS})
    target_compile_options(test_completion_c PRIVATE -Wall -Wextra)
    target_link_libraries(test_completion_c PRIVATE cui::cui
                          ${FFMPEG_LIBRARIES} ${PULSE_LIBRARIES})
    add_test(NAME completion_c COMMAND test_completion_c)

    # Stream tranche: live-stream segment feeding. Segment ordering,
    # gap handling (wait/retry/resync), end-of-stream, stream-list
    # parsing + channel pick, base64 Data decode, viewer labels, and
    # the mock segment source driving the real StreamPlayer through
    # the same fetch loop (fragmented MP4 generated in-test). Pure
    # logic + FFmpeg decode — no display, network, or TDLib needed.
    add_executable(test_live_stream tests/test_live_stream.cpp
                   src/ui/live_stream.cpp src/ui/live_stream_feeder.cpp
                   src/media/streaming.cpp src/media/ffmpeg_util.cpp
                   src/media/demo_media.cpp src/media/audio.cpp)
    target_include_directories(test_live_stream PRIVATE src
                               ${FFMPEG_INCLUDE_DIRS} ${PULSE_INCLUDE_DIRS})
    target_compile_options(test_live_stream PRIVATE -Wall -Wextra)
    target_link_libraries(test_live_stream PRIVATE cui::cui
                          ${FFMPEG_LIBRARIES} ${PULSE_LIBRARIES})
    add_test(NAME live_stream COMMAND test_live_stream)

    # Boxes-A: report-box result parsing + state machine, unpin
    # (per-message pinned state + menu flip), saved GIFs plumbing,
    # per-sticker cells, calendar-jump date math. Pure logic only.
    add_executable(test_boxes_a tests/test_boxes_a.cpp
                   src/ui/completion.cpp src/ui/boxes/peer_list_box.cpp
                   src/ui/inline_bots.cpp src/ui/chat_helpers.cpp
                   src/ui/history.cpp src/ui/composer.cpp src/ui/history_list.cpp src/ui/history_view.cpp src/ui/rich_text.cpp src/ui/polls.cpp src/ui/dialogs.cpp src/ui/chat_actions.cpp src/ui/menu.cpp
                   src/data/model.cpp src/data/secret_chat.cpp src/data/profile.cpp
                   src/api/managers.cpp src/apiwrap/api_wrap.cpp
                   src/tdlib_client.cpp src/ui/fluid/widgets.cpp
                   src/ui/fluid/theme.cpp src/ui/kit.cpp src/ui/qr.cpp
                   src/ui/fluid_assets.cpp src/media/ffmpeg_util.cpp)
    target_include_directories(test_boxes_a PRIVATE src
                               ${FFMPEG_INCLUDE_DIRS})
    target_compile_options(test_boxes_a PRIVATE -Wall -Wextra)
    target_link_libraries(test_boxes_a PRIVATE cui::cui
                          ${FFMPEG_LIBRARIES})
    add_test(NAME boxes_a COMMAND test_boxes_a)

    # Fluid Asset Pack v2: embedded-table catalogue, base64/PNG validity
    # of every entry (FFmpeg decode + dimensions), file-type mapping,
    # empty-state strings, brand/tray bytes, wallpaper ids. No display
    # needed — texture creation is verified by headless screenshots.
    add_executable(test_fluid_assets tests/test_fluid_assets.cpp
                   src/ui/fluid_assets.cpp src/media/ffmpeg_util.cpp)
    target_include_directories(test_fluid_assets PRIVATE src
                               ${FFMPEG_INCLUDE_DIRS})
    target_compile_options(test_fluid_assets PRIVATE -Wall -Wextra)
    target_link_libraries(test_fluid_assets PRIVATE cui::cui
                          ${FFMPEG_LIBRARIES})
    add_test(NAME fluid_assets COMMAND test_fluid_assets)

    # Boxes B tranche: ringtones (parse/display-name/sound-id
    # mapping), self-destruction TTL labels + option snapping,
    # username local validation + check-result parsing + mock
    # verdicts, translate request/response parsing + mock table +
    # skip list, URL-auth LoginUrlInfo parsing + state machine.
    # Pure logic — no display needed (render functions are
    # link-checked via cui).
    add_executable(test_boxes_b tests/test_boxes_b.cpp
                   src/ui/boxes_b.cpp
                   src/api/managers.cpp src/apiwrap/api_wrap.cpp
                   src/data/model.cpp src/data/secret_chat.cpp
                   src/data/profile.cpp src/tdlib_client.cpp)
    target_include_directories(test_boxes_b PRIVATE src)
    target_compile_options(test_boxes_b PRIVATE -Wall -Wextra)
    target_link_libraries(test_boxes_b PRIVATE cui::cui)
    if(TELIM_ENABLE_TDLIB)
        target_link_libraries(test_boxes_b PRIVATE Td::TdJson)
    endif()
    add_test(NAME boxes_b COMMAND test_boxes_b)
    # Boxes group C: story-draft/privacy state machines, reactions
    # settings model, gift/creator request building, owner-transfer
    # state machine. Pure logic — no display needed; rendering is
    # verified by headless screenshots.
    add_executable(test_boxes_c tests/test_boxes_c.cpp
                   src/ui/boxes_c.cpp
                   src/data/model.cpp src/data/secret_chat.cpp src/data/profile.cpp
                   src/api/managers.cpp src/apiwrap/api_wrap.cpp
                   src/tdlib_client.cpp)
    target_include_directories(test_boxes_c PRIVATE src)
    target_compile_options(test_boxes_c PRIVATE -Wall -Wextra)
    target_link_libraries(test_boxes_c PRIVATE cui::cui)
    if(TELIM_ENABLE_TDLIB)
        target_link_libraries(test_boxes_c PRIVATE Td::TdJson)
    endif()
    add_test(NAME boxes_c COMMAND test_boxes_c)

    # MTProto core foundation: TL round-trips, crypto vectors/self
    # round-trips, Pollard-rho, full auth exchange vs an in-test
    # fake server, framing round-trip/tamper, News TL serialisation,
    # honest stub states. Offline only — no network, no credentials.
    add_executable(test_mtproto tests/test_mtproto.cpp
                   src/mtproto/tl.cpp src/mtproto/crypto.cpp
                   src/mtproto/auth.cpp src/mtproto/framing.cpp
                   src/mtproto/transport.cpp src/mtproto/news_tl.cpp
                   src/mtproto/access_hash.cpp
                   src/news/news_model.cpp src/news/news_requests.cpp)
    target_include_directories(test_mtproto PRIVATE src)
    target_compile_options(test_mtproto PRIVATE -Wall -Wextra)
    target_link_libraries(test_mtproto PRIVATE OpenSSL::Crypto)
    add_test(NAME mtproto COMMAND test_mtproto)

    # MTProto stage 2: TCP transport (loopback fake server), session
    # layer state machine, access-hash cache + nested News builders,
    # and an end-to-end fake-server integration test over real
    # loopback TCP. Offline only — no DC, no credentials.
    add_executable(test_mtproto2_a tests/test_mtproto2_a.cpp
                   src/mtproto/tcp_transport.cpp src/mtproto/tl.cpp
                   src/mtproto/crypto.cpp)
    target_include_directories(test_mtproto2_a PRIVATE src)
    target_compile_options(test_mtproto2_a PRIVATE -Wall -Wextra)
    target_link_libraries(test_mtproto2_a PRIVATE OpenSSL::Crypto)
    add_test(NAME mtproto2_a COMMAND test_mtproto2_a)

    add_executable(test_mtproto2_b tests/test_mtproto2_b.cpp
                   src/mtproto/session.cpp src/mtproto/tl.cpp
                   src/mtproto/crypto.cpp src/mtproto/framing.cpp)
    target_include_directories(test_mtproto2_b PRIVATE src)
    target_compile_options(test_mtproto2_b PRIVATE -Wall -Wextra)
    target_link_libraries(test_mtproto2_b PRIVATE OpenSSL::Crypto ZLIB::ZLIB)
    add_test(NAME mtproto2_b COMMAND test_mtproto2_b)

    add_executable(test_mtproto2_c tests/test_mtproto2_c.cpp
                   src/mtproto/news_tl.cpp src/mtproto/access_hash.cpp
                   src/mtproto/tl.cpp src/mtproto/transport.cpp
                   src/news/news_requests.cpp)
    target_include_directories(test_mtproto2_c PRIVATE src)
    target_compile_options(test_mtproto2_c PRIVATE -Wall -Wextra)
    target_link_libraries(test_mtproto2_c PRIVATE OpenSSL::Crypto)
    add_test(NAME mtproto2_c COMMAND test_mtproto2_c)

    add_executable(test_mtproto2_integration
                   tests/test_mtproto2_integration.cpp
                   src/mtproto/tl.cpp src/mtproto/crypto.cpp
                   src/mtproto/auth.cpp src/mtproto/framing.cpp
                   src/mtproto/transport.cpp src/mtproto/tcp_transport.cpp
                   src/mtproto/session.cpp)
    target_include_directories(test_mtproto2_integration PRIVATE src)
    target_compile_options(test_mtproto2_integration PRIVATE -Wall -Wextra)
    target_link_libraries(test_mtproto2_integration
                          PRIVATE OpenSSL::Crypto ZLIB::ZLIB)
    add_test(NAME mtproto2_integration COMMAND test_mtproto2_integration)

    # Call media foundation: RTP/RTCP round-trips + malformed,
    # jitter buffer reorder/loss, SRTP RFC 3711 Appendix B.3 KDF
    # vectors + protect/unprotect/replay, UDP loopback exchange
    # through the jitter buffer (plain + SRTP), honest codec /
    # LiveTransport states. Offline only — 127.0.0.1, no live call.
    add_executable(test_callmedia tests/test_callmedia.cpp
                   src/calls/call_controller.cpp
                   src/ui/calls.cpp src/data/model.cpp
                   src/data/secret_chat.cpp src/tdlib_client.cpp
                   src/mtproto/transport.cpp src/mtproto/tl.cpp
                   src/calls/media/rtp.cpp src/calls/media/jitter.cpp
                   src/calls/media/codec.cpp src/calls/media/srtp.cpp
                   src/calls/media/udp_transport.cpp)
    target_include_directories(test_callmedia PRIVATE src)
    target_compile_options(test_callmedia PRIVATE -Wall -Wextra)
    target_link_libraries(test_callmedia PRIVATE cui::cui OpenSSL::Crypto
                          telim_call_engine)
    if(TELIM_ENABLE_TDLIB)
        target_link_libraries(test_callmedia PRIVATE Td::TdJson)
    endif()
    add_test(NAME callmedia COMMAND test_callmedia)

    # Batch 12: call engine + controller (state machine, protocol /
    # library_versions request shapes, signalling routing, emoji
    # fingerprint, devices, video frames).
    add_executable(test_calls_engine tests/test_calls_engine.cpp
                   src/calls/call_controller.cpp
                   src/ui/calls.cpp src/data/model.cpp
                   src/data/secret_chat.cpp src/tdlib_client.cpp
                   src/mtproto/transport.cpp src/mtproto/tl.cpp
                   src/calls/media/rtp.cpp src/calls/media/jitter.cpp
                   src/calls/media/codec.cpp src/calls/media/srtp.cpp
                   src/calls/media/udp_transport.cpp)
    target_include_directories(test_calls_engine PRIVATE src)
    target_compile_options(test_calls_engine PRIVATE -Wall -Wextra)
    target_link_libraries(test_calls_engine PRIVATE cui::cui OpenSSL::Crypto
                          telim_call_engine)
    if(TELIM_ENABLE_TDLIB)
        target_link_libraries(test_calls_engine PRIVATE Td::TdJson)
    endif()
    add_test(NAME calls_engine COMMAND test_calls_engine)
endif()

# Batch 11: every executable (the app and each test) links the
# localisation library, since the shared screens call tr().
get_property(_telim_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
foreach(_t IN LISTS _telim_targets)
    get_target_property(_type ${_t} TYPE)
    if(_type STREQUAL "EXECUTABLE")
        target_link_libraries(${_t} PRIVATE telim_i18n)
    endif()
endforeach()
