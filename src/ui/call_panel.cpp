// Telim — 1:1 call panel (batch 12).
//
// One panel for every 1:1 call state: incoming (ring + accept/decline),
// outgoing (ringing, cancel), in call (timer, connection state, signal
// bars, encryption emoji, mute, camera, screen share, audio devices,
// hang up), remote + local video drawn as CUI image textures (CUI 1.5
// has no video widget; frames arrive as RGBA from the engine), and the
// end card with the rating. Everything goes through CallController, so
// what the panel shows is the real TDLib + engine state (Fluid
// COMPONENT_ACTIONS: "show real connection state, not mock indicators").
//
// Behaviour reference: tdesktop calls_panel.cpp (GPLv3, read only).

#include <algorithm>
#include <cmath>
#include <ctime>
#include <memory>
#include <string>
#include <vector>

#include "calls/call_controller.h"
#include "calls/engine/devices.h"
#include "ui/calls.h"

namespace telim::calls {

namespace {

CallController *g_controller = nullptr;
std::unique_ptr<devices::Probe> g_probe;

struct VideoTex {
    cui_texture tex = 0;
    int w = 0, h = 0;
    uint64_t seq = 0;
};
VideoTex g_remote;
VideoTex g_local;

devices::Probe &probe() {
    if (!g_probe) g_probe = std::make_unique<devices::Probe>();
    return *g_probe;
}

std::string peerName(const data::Session &session, const Call &call) {
    if (!call.peerName.empty()) return call.peerName;
    if (const data::Chat *c = session.chat(call.userId)) return c->title;
    return "User " + std::to_string(call.userId);
}

bool updateTexture(cui_ctx *ui, VideoTex &t, const engine::VideoFrame &f) {
    if (f.width <= 0 || f.height <= 0 ||
        f.rgba.size() < (size_t)f.width * f.height * 4)
        return false;
    if (!t.tex || t.w != f.width || t.h != f.height) {
        if (t.tex) cui_image_destroy(ui, t.tex);
        t.tex = cui_image_create(ui, f.width, f.height, f.rgba.data());
        t.w = f.width;
        t.h = f.height;
    } else {
        cui_image_update(ui, t.tex, 0, 0, f.width, f.height, f.rgba.data(),
                         f.width * 4);
    }
    t.seq = f.sequence;
    return t.tex != 0;
}

void dropTextures(cui_ctx *ui) {
    for (VideoTex *t : {&g_remote, &g_local}) {
        if (t->tex) cui_image_destroy(ui, t->tex);
        *t = VideoTex{};
    }
}

void centeredText(cui_ctx *ui, const std::string &s, cui_font font, float size,
                  cui_color color) {
    cui_text_opts o{};
    o.font = font;
    o.size = size;
    o.color = color;
    o.align = CUI_TEXT_CENTER;
    o.width = CUI_FILL;
    cui_text_ex(ui, s.c_str(), &o);
}

std::string discardLabel(const Call &call) {
    const std::string &r = call.discardReason;
    if (r == "callDiscardReasonMissed")
        return call.isOutgoing ? "No answer" : "Missed call";
    if (r == "callDiscardReasonDeclined")
        return call.isOutgoing ? "Call declined" : "You declined the call";
    if (r == "callDiscardReasonDisconnected") return "Call disconnected";
    return "Call ended";
}

std::string statusLine(const Call &call, const CallController *ctl) {
    switch (call.state) {
        case CallState::Idle: return "";
        case CallState::Pending:
            return call.isOutgoing ? "Ringing…" : "Incoming call…";
        case CallState::WaitingConfirmation: return "Waiting…";
        case CallState::Ringing:
            return call.isVideo ? "Incoming video call" : "Incoming voice call";
        case CallState::Busy: return "Line busy";
        case CallState::ExchangingKeys: return "Exchanging encryption keys…";
        case CallState::Ready: {
            engine::EngineState es =
                ctl && ctl->engine() ? ctl->engine()->state()
                                     : engine::EngineState::Idle;
            if (es == engine::EngineState::Connecting) return "Connecting…";
            if (es == engine::EngineState::Reconnecting) return "Reconnecting…";
            if (es == engine::EngineState::Failed) return "Connection failed";
            return formatCallDuration(call.durationSec);
        }
        case CallState::HangingUp: return "Hanging up…";
        case CallState::Discarded: {
            std::string s = discardLabel(call);
            if (call.durationSec > 0)
                s += " · " + formatCallDuration(call.durationSec);
            return s;
        }
        case CallState::Error: return "Call failed";
    }
    return "";
}

// Round action: a large icon button with a caption underneath.
bool roundAction(cui_ctx *ui, const char *icon, const char *caption,
                 cui_button_variant variant, bool selected,
                 const char *tooltip) {
    cui_box col{};
    col.dir = CUI_COLUMN;
    col.align = CUI_ALIGN_CENTER;
    col.gap = 6;
    col.width = CUI_PX(76);
    cui_column_begin(ui, &col);
    cui_button_opts bo{};
    bo.variant = variant;
    bo.size = CUI_SIZE_LG;
    bo.selected = selected;
    bo.tooltip = tooltip;
    if (variant == CUI_BUTTON_GHOST) bo.color = CUI_COLOR_FOREGROUND;
    bool hit = cui_icon_button_ex(ui, icon, &bo);
    cui_text_opts to{};
    to.size = 12;
    to.color = CUI_COLOR_TEXT_SECONDARY;
    to.align = CUI_TEXT_CENTER;
    to.width = CUI_FILL;
    cui_text_ex(ui, caption, &to);
    cui_box_end(ui);
    return hit;
}

void signalBars(cui_ctx *ui, int bars) {
    cui_box row{};
    row.dir = CUI_ROW;
    row.gap = 2;
    row.align = CUI_ALIGN_END;
    cui_row_begin(ui, &row);
    for (int i = 0; i < 4; i++) {
        cui_box b{};
        b.width = CUI_PX(4);
        b.height = CUI_PX(4 + i * 3);
        b.radius = 1;
        b.bg = i < bars ? CUI_COLOR_ACCENT : CUI_COLOR_BORDER_STRONG;
        cui_box_begin(ui, &b);
        cui_box_end(ui);
    }
    cui_box_end(ui);
}

void devicesSection(cui_ctx *ui, CallsState &state, CallController *ctl,
                    bool mock) {
    devices::Probe &p = probe();
    devices::DeviceLists lists = p.lists();
    if (!lists.loaded && !p.busy()) p.startEnumerate(mock);
    cui_box card{};
    card.dir = CUI_COLUMN;
    card.gap = 8;
    card.pad = 12;
    card.radius = 12;
    card.bg = CUI_COLOR_SURFACE_MUTED;
    card.width = CUI_FILL;
    cui_column_begin(ui, &card);
    cui_label(ui, "Audio and video");
    if (!lists.loaded) {
        cui_muted(ui, "Looking for devices…");
        cui_box_end(ui);
        return;
    }
    auto names = [](const std::vector<devices::Device> &v) {
        std::vector<const char *> out;
        for (const auto &d : v) out.push_back(d.name.c_str());
        return out;
    };
    auto in = names(lists.inputs);
    auto out = names(lists.outputs);
    state.settingsMicIndex =
        std::clamp(state.settingsMicIndex, 0, (int)in.size() - 1);
    state.settingsSpeakerIndex =
        std::clamp(state.settingsSpeakerIndex, 0, (int)out.size() - 1);
    bool changed = false;
    cui_select_opts so{};
    so.label = "Microphone";
    so.width = CUI_FILL;
    changed |= cui_select_ex(ui, "call-mic", in.data(), (int)in.size(),
                             &state.settingsMicIndex, &so);
    so.label = "Speaker";
    changed |= cui_select_ex(ui, "call-speaker", out.data(), (int)out.size(),
                             &state.settingsSpeakerIndex, &so);
    if (!lists.cameras.empty()) {
        auto cams = names(lists.cameras);
        state.settingsCameraIndex =
            std::clamp(state.settingsCameraIndex, 0, (int)cams.size() - 1);
        so.label = "Camera";
        if (cui_select_ex(ui, "call-camera", cams.data(), (int)cams.size(),
                          &state.settingsCameraIndex, &so) &&
            ctl && state.activeCall.cameraOn)
            ctl->setCamera(state.activeCall, true,
                           lists.cameras[state.settingsCameraIndex].id);
    } else {
        cui_muted(ui, "No camera found.");
    }
    if (changed && ctl)
        ctl->setAudioDevices(lists.inputs[state.settingsMicIndex].id,
                             lists.outputs[state.settingsSpeakerIndex].id);
    if (!lists.audioError.empty()) {
        cui_text_opts eo{};
        eo.size = 12;
        eo.color = CUI_COLOR_DANGER;
        eo.width = CUI_FILL;
        cui_text_ex(ui, lists.audioError.c_str(), &eo);
    }
    cui_box row{};
    row.dir = CUI_ROW;
    row.gap = 8;
    row.width = CUI_FILL;
    cui_row_begin(ui, &row);
    cui_button_opts bo{};
    bo.size = CUI_SIZE_SM;
    bo.icon = CUI_ICON_VOLUME_2;
    bo.disabled = p.busy();
    if (cui_button_ex(ui, "Test speaker", &bo))
        p.startTestTone(lists.outputs[state.settingsSpeakerIndex].id, mock);
    bo.icon = CUI_ICON_MIC;
    if (cui_button_ex(ui, "Check microphone", &bo))
        p.startMicCheck(lists.inputs[state.settingsMicIndex].id, mock);
    cui_box_end(ui);
    std::string st = p.status();
    if (!st.empty()) {
        cui_muted(ui, st.c_str());
        if (st == "Microphone works.") {
            cui_progress_opts po{};
            po.height = 4;
            po.width = CUI_FILL;
            cui_progress_ex(ui, std::min(1.f, p.micLevel()), &po);
        }
    }
    cui_box_end(ui);
}

void ratingSection(cui_ctx *ui, CallsState &state, CallController *ctl) {
    Call &call = state.activeCall;
    cui_box card{};
    card.dir = CUI_COLUMN;
    card.gap = 8;
    card.pad = 12;
    card.radius = 12;
    card.bg = CUI_COLOR_SURFACE_MUTED;
    card.width = CUI_FILL;
    card.align = CUI_ALIGN_CENTER;
    cui_column_begin(ui, &card);
    if (state.ratingSent) {
        centeredText(ui, "Thanks for the feedback!", CUI_FONT_MEDIUM, 14,
                     CUI_COLOR_FOREGROUND);
        cui_box_end(ui);
        return;
    }
    centeredText(ui, "How was the sound quality?", CUI_FONT_MEDIUM, 14,
                 CUI_COLOR_FOREGROUND);
    cui_box row{};
    row.dir = CUI_ROW;
    row.gap = 2;
    cui_row_begin(ui, &row);
    for (int star = 1; star <= 5; star++) {
        cui_button_opts bo{};
        bo.variant = CUI_BUTTON_GHOST;
        bo.size = CUI_SIZE_LG;
        bo.color = star <= state.rating ? CUI_COLOR_WARNING
                                        : CUI_COLOR_TEXT_MUTED;
        std::string tip = std::to_string(star) + (star == 1 ? " star" : " stars");
        bo.tooltip = tip.c_str();
        if (cui_icon_button_ex(ui, CUI_ICON_STAR, &bo)) state.rating = star;
    }
    cui_box_end(ui);
    if (state.rating > 0 && state.rating < 5) {
        static const struct { CallProblem p; const char *label; } kProblems[] = {
            {CallProblem::Echo, "Echo"},
            {CallProblem::Noise, "Noise"},
            {CallProblem::Interruptions, "Interruptions"},
            {CallProblem::DistortedSpeech, "Distorted speech"},
            {CallProblem::SilentLocal, "I couldn't hear them"},
            {CallProblem::SilentRemote, "They couldn't hear me"},
            {CallProblem::Dropped, "The call dropped"},
            {CallProblem::DistortedVideo, "Distorted video"},
            {CallProblem::PixelatedVideo, "Pixelated video"},
        };
        cui_box grid{};
        grid.dir = CUI_ROW;
        grid.wrap = true;
        grid.gap = 6;
        grid.width = CUI_FILL;
        cui_row_begin(ui, &grid);
        for (const auto &pr : kProblems) {
            if (!call.isVideo && (pr.p == CallProblem::DistortedVideo ||
                                  pr.p == CallProblem::PixelatedVideo))
                continue;
            bool on = std::find(state.ratingProblems.begin(),
                                state.ratingProblems.end(),
                                pr.p) != state.ratingProblems.end();
            if (cui_checkbox_ex(ui, pr.label, &on, nullptr)) {
                if (on)
                    state.ratingProblems.push_back(pr.p);
                else
                    state.ratingProblems.erase(
                        std::remove(state.ratingProblems.begin(),
                                    state.ratingProblems.end(), pr.p),
                        state.ratingProblems.end());
            }
        }
        cui_box_end(ui);
        cui_input_opts fo{};
        fo.placeholder = "Comment (optional)";
        (void)cui_input_ex(ui, "call-rating-comment", state.ratingComment,
                           sizeof state.ratingComment, &fo);
    }
    cui_button_opts send{};
    send.variant = CUI_BUTTON_PRIMARY;
    send.disabled = state.rating == 0;
    if (cui_button_ex(ui, "Send", &send) && ctl) {
        ctl->sendRating(call, state.rating, state.ratingComment,
                        callProblemTypes(state.ratingProblems));
        state.ratingSent = true;
    }
    cui_box_end(ui);
}

}  // namespace

void setCallController(CallController *ctl) { g_controller = ctl; }
CallController *callController() { return g_controller; }

// Minimised 1:1 call: a slim in-window bar (peer, status/timer, mute,
// open, hang up) while the panel is folded away.
void drawCallBar(cui_ctx *ui, CallsState &state, const std::string &name,
                 CallController *ctl) {
    Call &call = state.activeCall;
    cui_box bar{};
    bar.dir = CUI_ROW;
    bar.width = CUI_FILL;
    bar.gap = 10;
    bar.align = CUI_ALIGN_CENTER;
    bar.pad_left = bar.pad_right = 14;
    bar.pad_top = bar.pad_bottom = 6;
    bar.bg = CUI_COLOR_ACCENT;
    cui_row_begin(ui, &bar);
    cui_text_opts to{};
    to.color = CUI_COLOR_ACCENT_FOREGROUND;
    to.font = CUI_FONT_MEDIUM;
    const std::string title =
        (call.isVideo ? std::string("Video call with ") : std::string("Call with ")) + name;
    cui_text_ex(ui, title.c_str(), &to);
    cui_text_opts so{};
    so.color = CUI_COLOR_ACCENT_FOREGROUND;
    cui_text_ex(ui, statusLine(call, ctl).c_str(), &so);
    if (call.muted) cui_text_ex(ui, "Muted", &so);
    cui_box spacer{};
    spacer.width = CUI_FILL;
    cui_row_begin(ui, &spacer);
    cui_box_end(ui);
    cui_button_opts bo{};
    bo.variant = CUI_BUTTON_GHOST;
    bo.color = CUI_COLOR_ACCENT_FOREGROUND;
    bo.tooltip = call.muted ? "Unmute" : "Mute";
    bo.selected = call.muted;
    if (cui_icon_button_ex(ui, CUI_ICON_MIC, &bo) && ctl) ctl->setMuted(call, !call.muted);
    bo.selected = false;
    bo.tooltip = "Open call";
    if (cui_icon_button_ex(ui, CUI_ICON_MAXIMIZE_2, &bo)) state.callMinimised = false;
    cui_button_opts ho{};
    ho.variant = CUI_BUTTON_DANGER;
    ho.tooltip = "Hang up";
    if (cui_icon_button_ex(ui, CUI_ICON_PHONE, &ho) && ctl) ctl->hangUp(call);
    cui_box_end(ui);
}

bool drawCallPanel(cui_ctx *ui, CallsState &state, data::Session &session,
                   TdClient &, bool mock) {
    Call &call = state.activeCall;
    CallController *ctl = g_controller;
    if (call.state == CallState::Idle) {
        if (g_remote.tex || g_local.tex) dropTextures(ui);
        return false;
    }
    bool open = true;
    cui_dialog_opts dopts{};
    dopts.width = 500;  // six round actions (incl. Minimise) fit
    dopts.persistent = true;
    dopts.draggable = true;
    std::string name = peerName(session, call);
    bool ended = call.state == CallState::Discarded ||
                 call.state == CallState::Error || call.state == CallState::Busy;
    const char *title = ended ? "Call"
                        : call.isVideo ? "Video call"
                                       : "Voice call";
    // A live call is ended with the red button, never by closing the
    // window (tdesktop keeps the call running; Telim has one window, so
    // the panel stays until the call ends).
    dopts.no_close_button = !ended;
    // Incoming ring and the ended/rating card always show the full panel.
    if (ended || call.state == CallState::Ringing) state.callMinimised = false;
    if (state.callMinimised) {
        drawCallBar(ui, state, name, ctl);
        return true;
    }
    if (!cui_dialog_begin(ui, title, &open, &dopts)) return true;
    if (!open) {
        // Closing never hangs up by itself: an ended call is dismissed,
        // a live one keeps running behind the top bar.
        if (ended && ctl) {
            ctl->dismissEnded(call);
            state.rating = 0;
            state.ratingSent = false;
            state.ratingProblems.clear();
            state.ratingComment[0] = 0;
            state.showDevices = false;
        }
        cui_dialog_end(ui);
        return true;
    }
    engine::CallEngine *eng = ctl ? ctl->engine() : nullptr;

    cui_box body{};
    body.dir = CUI_COLUMN;
    body.gap = 12;
    body.width = CUI_FILL;
    body.align = CUI_ALIGN_CENTER;
    cui_column_begin(ui, &body);

    // --- video (remote big, local self-view below it)
    bool showVideo = !ended && call.state == CallState::Ready && eng &&
                     (call.isVideo || call.cameraOn || call.screenSharing);
    if (showVideo) {
        engine::VideoFrame f;
        if (eng->remoteFrame(f, g_remote.seq)) updateTexture(ui, g_remote, f);
        if (eng->localFrame(f, g_local.seq)) updateTexture(ui, g_local, f);
        else if (!call.cameraOn && !call.screenSharing && g_local.tex) {
            cui_image_destroy(ui, g_local.tex);
            g_local = VideoTex{};
        }
        cui_box stage{};
        stage.dir = CUI_COLUMN;
        stage.width = CUI_FILL;
        stage.height = CUI_PX(225);
        stage.radius = 14;
        stage.bg = CUI_COLOR_SURFACE_MUTED;
        stage.clip = true;
        stage.align = CUI_ALIGN_CENTER;
        stage.justify = CUI_JUSTIFY_CENTER;
        cui_column_begin(ui, &stage);
        if (g_remote.tex && ctl && ctl->remoteVideoOn()) {
            cui_image_opts io{};
            io.width = CUI_FILL;
            io.height = CUI_FILL;
            io.radius = 14;
            cui_image_ex(ui, g_remote.tex, &io);
        } else {
            cui_avatar_opts ao{};
            ao.size = 72;
            cui_avatar_ex(ui, name.c_str(), &ao);
            centeredText(ui, name + "'s camera is off", CUI_FONT_BODY, 12,
                         CUI_COLOR_TEXT_SECONDARY);
        }
        cui_box_end(ui);
        if (g_local.tex) {
            cui_box selfRow{};
            selfRow.dir = CUI_ROW;
            selfRow.width = CUI_FILL;
            selfRow.gap = 8;
            selfRow.align = CUI_ALIGN_CENTER;
            cui_row_begin(ui, &selfRow);
            cui_spacer(ui);
            cui_muted(ui, call.screenSharing ? "Your screen" : "You");
            cui_image_opts io{};
            io.width = CUI_PX(120);
            io.height = CUI_PX(120.f * g_local.h / std::max(1, g_local.w));
            io.radius = 10;
            cui_image_ex(ui, g_local.tex, &io);
            cui_box_end(ui);
        }
    } else {
        cui_gap(ui, 8);
        cui_avatar_opts ao{};
        ao.size = 96;
        cui_avatar_ex(ui, name.c_str(), &ao);
    }

    // --- name, status, connection
    centeredText(ui, name, CUI_FONT_MEDIUM, 20, CUI_COLOR_FOREGROUND);
    std::string status = statusLine(call, ctl);
    cui_box srow{};
    srow.dir = CUI_ROW;
    srow.gap = 8;
    srow.align = CUI_ALIGN_CENTER;
    cui_row_begin(ui, &srow);
    if (call.state == CallState::Ready) signalBars(ui, call.signalBars);
    cui_text_opts so{};
    so.size = 14;
    so.tabular = true;
    so.color = call.state == CallState::Error ? CUI_COLOR_DANGER
                                              : CUI_COLOR_TEXT_SECONDARY;
    cui_text_ex(ui, status.c_str(), &so);
    cui_box_end(ui);
    if (call.remoteAudioMuted && call.state == CallState::Ready)
        centeredText(ui, name + "'s microphone is off", CUI_FONT_BODY, 12,
                     CUI_COLOR_TEXT_MUTED);
    if (call.remoteLowBattery && call.state == CallState::Ready)
        centeredText(ui, name + "'s battery is low", CUI_FONT_BODY, 12,
                     CUI_COLOR_TEXT_MUTED);

    // --- encryption emoji (only TDLib's own emojis are shown)
    if (call.state == CallState::Ready && call.emojis.size() == 4) {
        std::string em;
        for (const auto &e : call.emojis) em += e + "  ";
        cui_box er{};
        er.dir = CUI_ROW;
        er.gap = 6;
        er.align = CUI_ALIGN_CENTER;
        er.pad_x = 12;
        er.pad_y = 6;
        er.radius = 16;
        er.bg = CUI_COLOR_SURFACE_MUTED;
        cui_row_begin(ui, &er);
        cui_button_opts lo{};
        lo.variant = CUI_BUTTON_GHOST;
        lo.size = CUI_SIZE_SM;
        lo.tooltip = "Encryption key";
        if (cui_icon_button_ex(ui, CUI_ICON_LOCK, &lo))
            state.showEmojiInfo = !state.showEmojiInfo;
        cui_text_opts eo{};
        eo.size = 18;
        cui_text_ex(ui, em.c_str(), &eo);
        cui_box_end(ui);
        if (state.showEmojiInfo)
            centeredText(ui,
                         "If these emoji are the same on " + name +
                             "'s screen, this call is end-to-end encrypted.",
                         CUI_FONT_BODY, 12, CUI_COLOR_TEXT_SECONDARY);
    }

    // --- mic level while talking
    if (call.state == CallState::Ready && !call.muted && ctl) {
        cui_progress_opts po{};
        po.height = 3;
        po.width = CUI_PX(160);
        cui_progress_ex(ui, std::min(1.f, ctl->micLevel()), &po);
    }

    // --- errors (engine missing, permission, setup failures)
    std::string err = call.error;
    if (!state.callError.empty()) err = state.callError;
    if (!err.empty()) {
        cui_text_opts eo{};
        eo.size = 12;
        eo.color = CUI_COLOR_DANGER;
        eo.align = CUI_TEXT_CENTER;
        eo.width = CUI_FILL;
        cui_text_ex(ui, err.c_str(), &eo);
    }

    if (state.showDevices && !ended) devicesSection(ui, state, ctl, mock);
    if (ended && call.needRating) ratingSection(ui, state, ctl);

    // --- actions
    cui_box acts{};
    acts.dir = CUI_ROW;
    acts.gap = 4;
    acts.justify = CUI_JUSTIFY_CENTER;
    acts.width = CUI_FILL;
    acts.pad_top = 6;
    cui_row_begin(ui, &acts);
    if (call.state == CallState::Ringing) {
        if (roundAction(ui, CUI_ICON_X, "Decline", CUI_BUTTON_DANGER, false,
                        "Decline") &&
            ctl)
            ctl->decline(call);
        if (call.isVideo &&
            roundAction(ui, CUI_ICON_VIDEO, "Video", CUI_BUTTON_PRIMARY, false,
                        "Answer with video") &&
            ctl) {
            std::string e;
            if (!ctl->accept(call, e)) state.callError = e;
            else call.cameraOn = true;
        }
        if (roundAction(ui, CUI_ICON_PHONE, "Accept", CUI_BUTTON_PRIMARY, false,
                        "Accept") &&
            ctl) {
            std::string e;
            if (!ctl->accept(call, e)) state.callError = e;
            else call.cameraOn = false;
        }
    } else if (ended) {
        if (roundAction(ui, CUI_ICON_X, "Close", CUI_BUTTON_SECONDARY, false,
                        "Close") &&
            ctl) {
            ctl->dismissEnded(call);
            state.rating = 0;
            state.ratingSent = false;
            state.ratingProblems.clear();
            state.ratingComment[0] = 0;
            state.callError.clear();
        }
        if (roundAction(ui, CUI_ICON_PHONE, "Call back", CUI_BUTTON_PRIMARY,
                        false, "Call again") &&
            ctl) {
            int64_t uid = call.userId;
            bool video = call.isVideo;
            std::string nm = call.peerName;
            std::string e;
            ctl->dismissEnded(call);
            state.rating = 0;
            state.ratingSent = false;
            if (!ctl->startOutgoing(call, uid, nm, video, e)) state.callError = e;
            else state.callError.clear();
        }
    } else {
        bool live = call.state == CallState::Ready;
        if (roundAction(ui, CUI_ICON_MINIMIZE_2, "Minimise", CUI_BUTTON_GHOST,
                        false, "Fold the call into a bar"))
            state.callMinimised = true;
        if (roundAction(ui, CUI_ICON_SETTINGS, "Devices", CUI_BUTTON_GHOST,
                        state.showDevices, "Microphone, speaker and camera"))
            state.showDevices = !state.showDevices;
        if (roundAction(ui, CUI_ICON_VIDEO, call.cameraOn ? "Stop video" : "Video",
                        CUI_BUTTON_GHOST, call.cameraOn,
                        call.cameraOn ? "Turn camera off" : "Turn camera on") &&
            ctl) {
            if (!live) {
                call.cameraOn = !call.cameraOn;  // applied when media starts
            } else if (!ctl->setCamera(call, !call.cameraOn, "")) {
                state.callError = "The camera could not be started.";
            }
        }
        if (live &&
            roundAction(ui, CUI_ICON_MONITOR,
                        call.screenSharing ? "Stop sharing" : "Screen",
                        CUI_BUTTON_GHOST, call.screenSharing,
                        "Share your screen") &&
            ctl) {
            if (call.screenSharing) {
                ctl->setScreenShare(call, false, "");
            } else {
                std::vector<devices::Device> screens =
                    mock ? devices::mockLists().screens : devices::listScreens();
                if (screens.empty())
                    state.callError = "No screen to share (screen sharing "
                                      "needs an X11 session).";
                else if (!ctl->setScreenShare(call, true, screens.front().id))
                    state.callError = "Screen sharing could not start.";
            }
        }
        if (roundAction(ui, call.muted ? CUI_ICON_MIC : CUI_ICON_MIC,
                        call.muted ? "Unmute" : "Mute", CUI_BUTTON_GHOST,
                        call.muted, call.muted ? "Unmute" : "Mute") &&
            ctl)
            ctl->setMuted(call, !call.muted);
        if (roundAction(ui, CUI_ICON_PHONE,
                        call.state == CallState::Pending ? "Cancel" : "End call",
                        CUI_BUTTON_DANGER, false, "Hang up") &&
            ctl)
            ctl->hangUp(call);
    }
    cui_box_end(ui);
    if (ctl && !ended && !ctl->engine() && call.state != CallState::Ringing) {
        // Should not happen (startOutgoing refuses), but never pretend.
        cui_muted(ui, "No call engine attached.");
    }
    cui_box_end(ui);
    cui_dialog_end(ui);
    return true;
}

}  // namespace telim::calls
