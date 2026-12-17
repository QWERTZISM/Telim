// Telim — polls, quizzes and checklists (batch 5). See polls.h.
#include "polls.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include <cui/cui_icons.h>

namespace telim::polls {

namespace {

Json obj(const char *type) {
    Json j = Json::makeObj();
    j.set("@type", Json::makeStr(type));
    return j;
}

Json formatted(const std::string &text) {
    Json f = obj("formattedText");
    f.set("text", Json::makeStr(text));
    f.set("entities", Json::makeArr());
    return f;
}

std::string trim(const char *s) {
    std::string t = s ? s : "";
    size_t a = t.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = t.find_last_not_of(" \t\r\n");
    return t.substr(a, b - a + 1);
}

// UTF-8 code points (the limits are in characters, not bytes).
int charCount(const std::string &s) {
    int n = 0;
    for (unsigned char c : s)
        if ((c & 0xC0) != 0x80) n++;
    return n;
}

}  // namespace

// ------------------------------------------------------------ vote logic
bool hasVoted(const Poll &p) {
    for (const auto &o : p.options)
        if (o.chosen) return true;
    return false;
}

bool showResults(const Poll &p) { return p.valid && (p.closed || hasVoted(p)); }

bool canVote(const Poll &p) { return p.valid && !p.closed && !hasVoted(p); }

bool canRetract(const Poll &p) {
    return p.valid && !p.closed && !p.quiz && p.revoting && hasVoted(p);
}

bool canStop(const data::Message &m) {
    return m.poll.valid && m.mine && !m.poll.closed && !m.scheduled && m.id > 0;
}

bool canViewVoters(const Poll &p) {
    return p.valid && !p.anonymous && p.totalVoters > 0 && showResults(p);
}

std::vector<int> toggleSelection(const std::vector<int> &sel, int option,
                                 bool multiple) {
    if (!multiple) return {option};
    std::vector<int> out = sel;
    auto it = std::find(out.begin(), out.end(), option);
    if (it == out.end())
        out.push_back(option);
    else
        out.erase(it);
    std::sort(out.begin(), out.end());
    return out;
}

std::string typeLabel(const Poll &p) {
    if (p.closed) return "Final results";
    if (p.quiz) return p.anonymous ? "Anonymous quiz" : "Quiz";
    return p.anonymous ? "Anonymous poll" : "Public poll";
}

std::string votersLabel(const Poll &p) {
    const char *one = p.quiz ? "answer" : "vote";
    if (p.totalVoters <= 0) return p.quiz ? "No answers yet" : "No votes yet";
    char buf[48];
    std::snprintf(buf, sizeof buf, "%d %s%s", p.totalVoters, one,
                  p.totalVoters == 1 ? "" : "s");
    return buf;
}

Mark optionMark(const Poll &p, int index) {
    if (index < 0 || index >= (int)p.options.size()) return Mark::None;
    bool chosen = p.options[index].chosen;
    if (p.quiz && showResults(p) && !p.correct.empty()) {
        bool correct = std::find(p.correct.begin(), p.correct.end(), index) !=
                       p.correct.end();
        if (correct) return Mark::Correct;
        if (chosen) return Mark::Wrong;
        return Mark::None;
    }
    return chosen ? Mark::Chosen : Mark::None;
}

bool answeredWrong(const Poll &p) {
    if (!p.quiz || !hasVoted(p) || p.correct.empty()) return false;
    for (int i = 0; i < (int)p.options.size(); i++)
        if (optionMark(p, i) == Mark::Wrong) return true;
    return false;
}

float barFraction(const Poll &p, int index) {
    if (index < 0 || index >= (int)p.options.size()) return 0;
    float f = p.options[index].percent / 100.0f;
    return std::clamp(f, 0.0f, 1.0f);
}

// ------------------------------------------------------------- requests
Json setPollAnswerRequest(int64_t chatId, int64_t messageId,
                          const std::vector<int> &optionIds) {
    Json r = obj("setPollAnswer");
    r.set("chat_id", Json::makeInt(chatId));
    r.set("message_id", Json::makeInt(messageId));
    Json ids = Json::makeArr();
    for (int id : optionIds) ids.push(Json::makeInt(id));
    r.set("option_ids", std::move(ids));
    return r;
}

Json stopPollRequest(int64_t chatId, int64_t messageId) {
    Json r = obj("stopPoll");
    r.set("chat_id", Json::makeInt(chatId));
    r.set("message_id", Json::makeInt(messageId));
    r.set("reply_markup", Json());
    return r;
}

Json pollVotersRequest(int64_t chatId, int64_t messageId, int option,
                       int offset, int limit) {
    Json r = obj("getPollVoters");
    r.set("chat_id", Json::makeInt(chatId));
    r.set("message_id", Json::makeInt(messageId));
    r.set("option_id", Json::makeInt(option));
    r.set("offset", Json::makeInt(offset));
    r.set("limit", Json::makeInt(limit));
    return r;
}

Json markTasksRequest(int64_t chatId, int64_t messageId,
                      const std::vector<int32_t> &done,
                      const std::vector<int32_t> &notDone) {
    Json r = obj("markChecklistTasksAsDone");
    r.set("chat_id", Json::makeInt(chatId));
    r.set("message_id", Json::makeInt(messageId));
    Json d = Json::makeArr(), n = Json::makeArr();
    for (int32_t id : done) d.push(Json::makeInt(id));
    for (int32_t id : notDone) n.push(Json::makeInt(id));
    r.set("marked_as_done_task_ids", std::move(d));
    r.set("marked_as_not_done_task_ids", std::move(n));
    return r;
}

// ------------------------------------------------------------- creation
std::vector<std::string> filledOptions(const PollDraft &d) {
    std::vector<std::string> out;
    for (int i = 0; i < d.optionCount && i < kMaxOptions; i++) {
        std::string t = trim(d.options[i]);
        if (!t.empty()) out.push_back(t);
    }
    return out;
}

namespace {
// Index of option row `row` among the filled options, or -1.
int filledIndex(const PollDraft &d, int row) {
    if (row < 0 || row >= d.optionCount) return -1;
    if (trim(d.options[row]).empty()) return -1;
    int idx = 0;
    for (int i = 0; i < row; i++)
        if (!trim(d.options[i]).empty()) idx++;
    return idx;
}
}  // namespace

std::string validate(const PollDraft &d) {
    std::string q = trim(d.question);
    if (q.empty()) return "Enter a question.";
    if (charCount(q) > kQuestionMax) return "The question is too long.";
    std::vector<std::string> opts = filledOptions(d);
    if ((int)opts.size() < kMinOptions) return "Add at least two options.";
    for (const std::string &o : opts)
        if (charCount(o) > kOptionMax) return "An option is too long.";
    for (size_t i = 0; i < opts.size(); i++)
        for (size_t j = i + 1; j < opts.size(); j++)
            if (opts[i] == opts[j]) return "Options must be different.";
    if (d.quiz) {
        if (filledIndex(d, d.correct) < 0) return "Choose the correct answer.";
        if (charCount(trim(d.explanation)) > kExplanationMax)
            return "The explanation is too long.";
    }
    return "";
}

std::string validate(const ChecklistDraft &d) {
    std::string t = trim(d.title);
    if (t.empty()) return "Enter a title.";
    if (charCount(t) > kQuestionMax) return "The title is too long.";
    int n = 0;
    for (int i = 0; i < d.taskCount && i < kMaxTasks; i++) {
        std::string s = trim(d.tasks[i]);
        if (s.empty()) continue;
        if (charCount(s) > kTaskMax) return "A task is too long.";
        n++;
    }
    if (n < 1) return "Add at least one task.";
    return "";
}

bool addOption(PollDraft &d) {
    if (d.optionCount >= kMaxOptions) return false;
    d.options[d.optionCount][0] = '\0';
    d.optionCount++;
    return true;
}

void removeOption(PollDraft &d, int index) {
    if (index < 0 || index >= d.optionCount || d.optionCount <= kMinOptions)
        return;
    for (int i = index; i + 1 < d.optionCount; i++)
        std::memcpy(d.options[i], d.options[i + 1], sizeof d.options[i]);
    d.optionCount--;
    d.options[d.optionCount][0] = '\0';
    if (d.correct == index) d.correct = -1;
    else if (d.correct > index) d.correct--;
}

bool addTask(ChecklistDraft &d) {
    if (d.taskCount >= kMaxTasks) return false;
    d.tasks[d.taskCount][0] = '\0';
    d.taskCount++;
    return true;
}

void removeTask(ChecklistDraft &d, int index) {
    if (index < 0 || index >= d.taskCount || d.taskCount <= 1) return;
    for (int i = index; i + 1 < d.taskCount; i++)
        std::memcpy(d.tasks[i], d.tasks[i + 1], sizeof d.tasks[i]);
    d.taskCount--;
    d.tasks[d.taskCount][0] = '\0';
}

Json inputMessagePoll(const PollDraft &d) {
    Json c = obj("inputMessagePoll");
    c.set("question", formatted(trim(d.question)));
    Json opts = Json::makeArr();
    for (const std::string &o : filledOptions(d)) {
        Json po = obj("inputPollOption");
        po.set("text", formatted(o));
        po.set("media", Json());
        opts.push(std::move(po));
    }
    c.set("options", std::move(opts));
    c.set("description", formatted(""));
    c.set("media", Json());
    c.set("is_anonymous", Json::makeBool(d.anonymous));
    c.set("allows_multiple_answers", Json::makeBool(d.quiz ? false : d.multiple));
    c.set("allows_revoting", Json::makeBool(!d.quiz));
    c.set("members_only", Json::makeBool(false));
    c.set("country_codes", Json::makeArr());
    c.set("shuffle_options", Json::makeBool(false));
    c.set("hide_results_until_closes", Json::makeBool(false));
    if (d.quiz) {
        Json t = obj("inputPollTypeQuiz");
        Json ids = Json::makeArr();
        ids.push(Json::makeInt(filledIndex(d, d.correct)));
        t.set("correct_option_ids", std::move(ids));
        t.set("explanation", formatted(trim(d.explanation)));
        t.set("explanation_media", Json());
        c.set("type", std::move(t));
    } else {
        Json t = obj("inputPollTypeRegular");
        t.set("allow_adding_options", Json::makeBool(false));
        c.set("type", std::move(t));
    }
    c.set("open_period", Json::makeInt(0));
    c.set("close_date", Json::makeInt(0));
    c.set("is_closed", Json::makeBool(false));
    return c;
}

Json inputMessageChecklist(const ChecklistDraft &d) {
    Json list = obj("inputChecklist");
    list.set("title", formatted(trim(d.title)));
    Json tasks = Json::makeArr();
    int id = 1;
    for (int i = 0; i < d.taskCount && i < kMaxTasks; i++) {
        std::string s = trim(d.tasks[i]);
        if (s.empty()) continue;
        Json t = obj("inputChecklistTask");
        t.set("id", Json::makeInt(id++));
        t.set("text", formatted(s));
        tasks.push(std::move(t));
    }
    list.set("tasks", std::move(tasks));
    list.set("others_can_add_tasks", Json::makeBool(d.othersCanAdd));
    list.set("others_can_mark_tasks_as_done", Json::makeBool(d.othersCanMark));
    Json c = obj("inputMessageChecklist");
    c.set("checklist", std::move(list));
    return c;
}

Json sendPollRequest(int64_t chatId, const Json &content, int64_t threadId,
                     int64_t replyToId) {
    Json r = obj("sendMessage");
    r.set("chat_id", Json::makeInt(chatId));
    r.set("topic_id", messageTopicJson(threadId));
    if (replyToId != 0) {
        Json rt = obj("inputMessageReplyToMessage");
        rt.set("message_id", Json::makeInt(replyToId));
        rt.set("quote", Json());
        rt.set("checklist_task_id", Json::makeInt(0));
        rt.set("poll_option_id", Json::makeStr(""));
        r.set("reply_to", std::move(rt));
    } else {
        r.set("reply_to", Json());
    }
    r.set("options", Json());
    r.set("reply_markup", Json());
    r.set("input_message_content", content);
    return r;
}

data::Message mockMessage(const PollDraft &d, int64_t id, int64_t now) {
    data::Message m;
    m.id = id;
    m.mine = true;
    m.date = now;
    m.kind = "messagePoll";
    m.text = "[Poll] " + trim(d.question);
    Poll &p = m.poll;
    p.valid = true;
    p.id = id;
    p.question = trim(d.question);
    for (const std::string &o : filledOptions(d)) {
        data::Message::PollOption po;
        po.text = o;
        p.options.push_back(po);
    }
    p.anonymous = d.anonymous;
    p.quiz = d.quiz;
    p.multiple = d.quiz ? false : d.multiple;
    p.revoting = !d.quiz;
    p.canGetVoters = !d.anonymous;
    if (d.quiz) {
        p.correct.push_back(filledIndex(d, d.correct));
        p.explanation = trim(d.explanation);
    }
    return m;
}

data::Message mockMessage(const ChecklistDraft &d, int64_t id, int64_t now) {
    data::Message m;
    m.id = id;
    m.mine = true;
    m.date = now;
    m.kind = "messageChecklist";
    m.text = "[Checklist] " + trim(d.title);
    Checklist &c = m.checklist;
    c.valid = true;
    c.title = trim(d.title);
    int tid = 1;
    for (int i = 0; i < d.taskCount && i < kMaxTasks; i++) {
        std::string s = trim(d.tasks[i]);
        if (s.empty()) continue;
        data::Message::ChecklistTask t;
        t.id = tid++;
        t.text = s;
        c.tasks.push_back(t);
    }
    c.canMarkDone = true;
    c.canAddTasks = true;
    c.othersCanMarkDone = d.othersCanMark;
    return m;
}

// ------------------------------------------------------------ box drawing
void openCreate(CreateState &st, int64_t chatId, int64_t threadId,
                bool checklist) {
    st = CreateState{};
    st.open = true;
    st.chatId = chatId;
    st.threadId = threadId;
    st.checklist = checklist;
}

namespace {
void text(cui_ctx *ui, const std::string &s, float size, cui_color color,
          cui_font font = CUI_FONT_BODY, bool nowrap = true) {
    cui_text_opts o{};
    o.font = font;
    o.size = size;
    o.color = color;
    o.nowrap = nowrap;
    o.width = CUI_FILL;
    cui_text_ex(ui, s.c_str(), &o);
}

void sectionLabel(cui_ctx *ui, const char *label) {
    text(ui, label, 12, CUI_COLOR_TEXT_SECONDARY, CUI_FONT_MEDIUM);
}

std::string counter(const char *buf, int max) {
    char b[24];
    std::snprintf(b, sizeof b, "%d", max - charCount(buf ? buf : ""));
    return b;
}
}  // namespace

CreateResult drawCreateBox(cui_ctx *ui, CreateState &st, bool premium) {
    CreateResult res;
    if (!st.open) return res;
    cui_dialog_opts dopt{};
    dopt.width = 460;
    const char *title = st.checklist ? "New checklist"
                        : st.poll.quiz ? "New quiz"
                                       : "New poll";
    if (!cui_dialog_begin(ui, title, &st.open, &dopt)) return res;
    const char *tabs[] = {"Poll", "Checklist"};
    int tab = st.checklist ? 1 : 0;
    if (cui_segmented_ex(ui, "poll-create-kind", tabs, 2, &tab, nullptr)) {
        st.checklist = tab == 1;
        st.error.clear();
        st.submitted = false;
    }
    cui_scroll_opts sc{};
    sc.id = "poll-create-scroll";
    sc.width = CUI_FILL;
    sc.height = CUI_PX(380);
    sc.gap = 8;
    cui_scroll_begin(ui, &sc);
    if (!st.checklist) {
        PollDraft &d = st.poll;
        sectionLabel(ui, "QUESTION");
        cui_input_opts qi{};
        qi.placeholder = "Ask a question";
        qi.width = CUI_FILL;
        cui_input_ex(ui, "poll-question", d.question, sizeof d.question, &qi);
        cui_box hdr{};
        hdr.dir = CUI_ROW;
        hdr.width = CUI_FILL;
        cui_row_begin(ui, &hdr);
        sectionLabel(ui, "OPTIONS");
        char cnt[32];
        std::snprintf(cnt, sizeof cnt, "%d of %d", (int)filledOptions(d).size(),
                      kMaxOptions);
        cui_text_opts co{};
        co.size = 12;
        co.color = CUI_COLOR_TEXT_SECONDARY;
        cui_text_ex(ui, cnt, &co);
        cui_box_end(ui);
        int remove = -1;
        for (int i = 0; i < d.optionCount; i++) {
            cui_push_id_int(ui, i);
            cui_box r{};
            r.dir = CUI_ROW;
            r.width = CUI_FILL;
            r.gap = 8;
            r.align = CUI_ALIGN_CENTER;
            cui_row_begin(ui, &r);
            if (d.quiz) {
                cui_radio_ex(ui, "", &d.correct, i, nullptr);
            }
            cui_input_opts oi{};
            char ph[24];
            std::snprintf(ph, sizeof ph, "Option %d", i + 1);
            oi.placeholder = ph;
            oi.width = CUI_FILL;
            cui_input_ex(ui, "poll-option", d.options[i], sizeof d.options[i], &oi);
            if (d.optionCount > kMinOptions) {
                cui_button_opts xb{};
                xb.variant = CUI_BUTTON_GHOST;
                xb.size = CUI_SIZE_SM;
                xb.tooltip = "Remove option";
                if (cui_icon_button_ex(ui, CUI_ICON_X, &xb)) remove = i;
            }
            cui_box_end(ui);
            cui_pop_id(ui);
        }
        if (remove >= 0) removeOption(d, remove);
        if (d.optionCount < kMaxOptions) {
            cui_button_opts ab{};
            ab.variant = CUI_BUTTON_GHOST;
            ab.icon = CUI_ICON_PLUS;
            ab.size = CUI_SIZE_SM;
            if (cui_button_ex(ui, "Add an option", &ab)) addOption(d);
        } else {
            text(ui, "You have added the maximum number of options.", 12,
                 CUI_COLOR_TEXT_SECONDARY);
        }
        cui_separator(ui);
        sectionLabel(ui, "SETTINGS");
        cui_switch_ex(ui, "Anonymous voting", &d.anonymous, nullptr);
        cui_check_opts mo{};
        mo.disabled = d.quiz;
        bool multi = d.quiz ? false : d.multiple;
        if (cui_switch_ex(ui, "Multiple answers", &multi, &mo) && !d.quiz)
            d.multiple = multi;
        if (cui_switch_ex(ui, "Quiz mode", &d.quiz, nullptr) && d.quiz)
            d.multiple = false;
        if (d.quiz) {
            text(ui, "Quizzes have one correct answer. Pick it with the circle "
                     "next to the option; voters can't change their answer.",
                 12, CUI_COLOR_TEXT_SECONDARY, CUI_FONT_BODY, false);
            sectionLabel(ui, "EXPLANATION");
            cui_input_opts ei{};
            ei.placeholder = "Shown after a wrong answer (optional)";
            ei.width = CUI_FILL;
            cui_textarea_ex(ui, "poll-explanation", d.explanation,
                            sizeof d.explanation, &ei);
            text(ui, counter(d.explanation, kExplanationMax) + " characters left", 12,
                 CUI_COLOR_TEXT_SECONDARY);
        }
    } else {
        ChecklistDraft &d = st.list;
        if (!premium)
            text(ui, "Sending checklists needs Telegram Premium.", 12,
                 CUI_COLOR_WARNING, CUI_FONT_MEDIUM);
        sectionLabel(ui, "TITLE");
        cui_input_opts ti{};
        ti.placeholder = "Checklist title";
        ti.width = CUI_FILL;
        cui_input_ex(ui, "checklist-title", d.title, sizeof d.title, &ti);
        sectionLabel(ui, "TASKS");
        int remove = -1;
        for (int i = 0; i < d.taskCount; i++) {
            cui_push_id_int(ui, i);
            cui_box r{};
            r.dir = CUI_ROW;
            r.width = CUI_FILL;
            r.gap = 8;
            r.align = CUI_ALIGN_CENTER;
            cui_row_begin(ui, &r);
            cui_input_opts oi{};
            char ph[24];
            std::snprintf(ph, sizeof ph, "Task %d", i + 1);
            oi.placeholder = ph;
            oi.width = CUI_FILL;
            cui_input_ex(ui, "checklist-task", d.tasks[i], sizeof d.tasks[i], &oi);
            if (d.taskCount > 1) {
                cui_button_opts xb{};
                xb.variant = CUI_BUTTON_GHOST;
                xb.size = CUI_SIZE_SM;
                xb.tooltip = "Remove task";
                if (cui_icon_button_ex(ui, CUI_ICON_X, &xb)) remove = i;
            }
            cui_box_end(ui);
            cui_pop_id(ui);
        }
        if (remove >= 0) removeTask(d, remove);
        if (d.taskCount < kMaxTasks) {
            cui_button_opts ab{};
            ab.variant = CUI_BUTTON_GHOST;
            ab.icon = CUI_ICON_PLUS;
            ab.size = CUI_SIZE_SM;
            if (cui_button_ex(ui, "Add a task", &ab)) addTask(d);
        }
        cui_separator(ui);
        sectionLabel(ui, "SETTINGS");
        cui_switch_ex(ui, "Others can add tasks", &d.othersCanAdd, nullptr);
        cui_switch_ex(ui, "Others can mark tasks as done", &d.othersCanMark, nullptr);
    }
    cui_scroll_end(ui);
    std::string err = st.checklist ? validate(st.list) : validate(st.poll);
    if (st.submitted && !err.empty())
        text(ui, err, 12, CUI_COLOR_DANGER, CUI_FONT_MEDIUM);
    else if (!st.error.empty())
        text(ui, st.error, 12, CUI_COLOR_DANGER, CUI_FONT_MEDIUM);
    cui_dialog_footer_begin(ui);
    cui_button_opts cb{};
    cb.variant = CUI_BUTTON_GHOST;
    if (cui_button_ex(ui, "Cancel", &cb)) st.open = false;
    cui_button_opts sb{};
    sb.variant = CUI_BUTTON_PRIMARY;
    sb.disabled = st.checklist && !premium;
    if (cui_button_ex(ui, "Send", &sb)) {
        st.submitted = true;
        if (err.empty()) {
            res.send = true;
            res.isChecklist = st.checklist;
            res.content = st.checklist ? inputMessageChecklist(st.list)
                                       : inputMessagePoll(st.poll);
        }
    }
    cui_dialog_footer_end(ui);
    cui_dialog_end(ui);
    return res;
}

// --------------------------------------------------------- voters dialog
void openVoters(VotersState &st, int64_t chatId, int64_t messageId) {
    st = VotersState{};
    st.open = true;
    st.chatId = chatId;
    st.messageId = messageId;
}

std::vector<Voter> parseVoters(const Json &frame, int *totalOut) {
    std::vector<Voter> out;
    int total = 0;
    if (const Json *t = frame.find("total_count")) total = (int)t->asInt();
    auto senderId = [](const Json &s) -> int64_t {
        if (!s.isObject()) return 0;
        if (const Json *u = s.find("user_id")) return u->asInt();
        if (const Json *c = s.find("chat_id")) return c->asInt();
        return 0;
    };
    const std::string type = frame.tdType();
    if (type == "pollVoters") {
        if (const Json *v = frame.find("voters"); v && v->isArray())
            for (const Json &pv : v->arr) {
                Voter x;
                if (const Json *id = pv.find("voter_id")) x.id = senderId(*id);
                if (const Json *d = pv.find("date")) x.date = (int32_t)d->asInt();
                if (x.id) out.push_back(x);
            }
    } else if (type == "messageSenders") {
        if (const Json *v = frame.find("senders"); v && v->isArray())
            for (const Json &s : v->arr)
                if (int64_t id = senderId(s)) out.push_back(Voter{id, 0});
    } else if (type == "chatMembers") {
        if (const Json *v = frame.find("members"); v && v->isArray())
            for (const Json &m : v->arr)
                if (const Json *id = m.find("member_id"))
                    if (int64_t uid = senderId(*id)) out.push_back(Voter{uid, 0});
    }
    if (totalOut) *totalOut = total;
    return out;
}

bool applyVotersResponse(VotersState &st, const Json &frame) {
    const Json *extra = frame.find("@extra");
    if (!extra) return false;
    auto it = st.pending.find(extra->asInt());
    if (it == st.pending.end()) return false;
    int option = it->second;
    st.pending.erase(it);
    if (frame.tdType() == "error") {
        if (const Json *m = frame.find("message")) st.error = m->asString();
        else st.error = "Couldn't load voters.";
        return true;
    }
    int total = 0;
    std::vector<Voter> v = parseVoters(frame, &total);
    auto &list = st.voters[option];
    list.insert(list.end(), v.begin(), v.end());
    st.totals[option] = total;
    return true;
}

void drawVoters(cui_ctx *ui, VotersState &st, const data::Message *m,
                data::Session &session, ApiWrap &api, bool mock) {
    if (!st.open) return;
    if (!m || !m->poll.valid) {
        st.open = false;
        return;
    }
    const Poll &p = m->poll;
    if (st.option < 0 || st.option >= (int)p.options.size()) st.option = 0;
    // Live: one page per option tab, on first view.
    if (!mock && st.voters.count(st.option) == 0) {
        bool inFlight = false;
        for (const auto &kv : st.pending) inFlight = inFlight || kv.second == st.option;
        if (!inFlight && st.error.empty()) {
            int64_t extra = api.client().send(
                pollVotersRequest(st.chatId, st.messageId, st.option, 0, 50));
            st.pending[extra] = st.option;
        }
    }
    cui_dialog_opts d{};
    d.width = 420;
    std::string title = p.quiz ? "Quiz answers" : "Poll results";
    d.description = p.question.c_str();
    if (!cui_dialog_begin(ui, title.c_str(), &st.open, &d)) return;
    text(ui, votersLabel(p), 12, CUI_COLOR_TEXT_SECONDARY);
    cui_scroll_opts sc{};
    sc.id = "poll-voters";
    sc.width = CUI_FILL;
    sc.height = CUI_PX(340);
    sc.gap = 4;
    cui_scroll_begin(ui, &sc);
    for (int i = 0; i < (int)p.options.size(); i++) {
        const auto &o = p.options[i];
        cui_push_id_int(ui, i);
        cui_box hr{};
        hr.dir = CUI_ROW;
        hr.width = CUI_FILL;
        hr.gap = 8;
        hr.align = CUI_ALIGN_CENTER;
        hr.pad_y = 4;
        cui_row_begin(ui, &hr);
        bool sel = st.option == i;
        cui_button_opts ob{};
        ob.variant = sel ? CUI_BUTTON_SECONDARY : CUI_BUTTON_GHOST;
        ob.size = CUI_SIZE_SM;
        ob.icon = sel ? CUI_ICON_CHEVRON_DOWN : CUI_ICON_CHEVRON_RIGHT;
        if (cui_button_ex(ui, o.text.c_str(), &ob)) st.option = i;
        cui_spacer(ui);
        char pc[40];
        std::snprintf(pc, sizeof pc, "%d%% · %d", o.percent, o.voterCount);
        cui_text_opts po{};
        po.size = 12;
        po.color = CUI_COLOR_TEXT_SECONDARY;
        cui_text_ex(ui, pc, &po);
        cui_box_end(ui);
        if (sel) {
            std::vector<Voter> shown;
            if (mock) {
                // Mock: per-option voters are not tracked; the poll's
                // recent voters are listed under the leading option.
                int lead = 0;
                for (int k = 1; k < (int)p.options.size(); k++)
                    if (p.options[k].voterCount > p.options[lead].voterCount) lead = k;
                if (i == lead)
                    for (int64_t id : p.recentVoters) shown.push_back(Voter{id, 0});
            } else if (st.voters.count(i)) {
                shown = st.voters[i];
            }
            if (!mock && !st.voters.count(i) && st.error.empty()) {
                cui_spinner_opts so{};
                cui_spinner_ex(ui, 18, &so);
            } else if (!st.error.empty()) {
                text(ui, st.error, 12, CUI_COLOR_DANGER);
            } else if (o.voterCount == 0) {
                text(ui, "Nobody chose this option.", 12, CUI_COLOR_TEXT_SECONDARY);
            } else if (shown.empty()) {
                text(ui, "Voters for this option aren't loaded.", 12,
                     CUI_COLOR_TEXT_SECONDARY);
            } else {
                for (const Voter &v : shown) {
                    cui_push_id_int(ui, (int)(v.id & 0x7fffffff));
                    cui_box r{};
                    r.dir = CUI_ROW;
                    r.width = CUI_FILL;
                    r.gap = 10;
                    r.align = CUI_ALIGN_CENTER;
                    r.pad_x = 8;
                    r.pad_y = 3;
                    cui_row_begin(ui, &r);
                    const data::Peer *pr = session.peer(v.id);
                    std::string name = pr && !pr->name.empty()
                                           ? pr->name
                                           : (v.id == session.myUserId() ? "You"
                                                                         : "User");
                    cui_avatar_opts ao{};
                    ao.size = 30;
                    cui_avatar_ex(ui, name.c_str(), &ao);
                    text(ui, name, 13, CUI_COLOR_FOREGROUND, CUI_FONT_MEDIUM);
                    cui_box_end(ui);
                    cui_pop_id(ui);
                }
                int total = st.totals.count(i) ? st.totals[i] : o.voterCount;
                if (!mock && total > (int)shown.size()) {
                    cui_button_opts lb{};
                    lb.variant = CUI_BUTTON_GHOST;
                    lb.size = CUI_SIZE_SM;
                    bool inFlight = false;
                    for (const auto &kv : st.pending)
                        inFlight = inFlight || kv.second == i;
                    if (!inFlight && cui_button_ex(ui, "Show more", &lb)) {
                        int64_t extra = api.client().send(pollVotersRequest(
                            st.chatId, st.messageId, i, (int)shown.size(), 50));
                        st.pending[extra] = i;
                    }
                }
            }
        }
        cui_pop_id(ui);
    }
    cui_scroll_end(ui);
    cui_dialog_footer_begin(ui);
    cui_button_opts cb{};
    cb.variant = CUI_BUTTON_GHOST;
    if (cui_button_ex(ui, "Close", &cb)) st.open = false;
    cui_dialog_footer_end(ui);
    cui_dialog_end(ui);
}

}  // namespace telim::polls
