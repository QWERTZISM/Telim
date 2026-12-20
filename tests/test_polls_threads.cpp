// Telim — batch 5 tests: polls / quizzes / checklists (TDLib parsing,
// vote logic, labels, draft validation, request shapes, voters),
// scheduled messages (Session store, routing of scheduled updates,
// labels, requests), the pinned bar (list, cycling, removal, rights)
// and the pinned list, reply threads / comments (requests, thread info
// and history merge, live observation), captions with entities, menu
// items, and sends into a thread.
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

#include "apiwrap/api_wrap.h"
#include "data/model.h"
#include "json.h"
#include "tdlib_client.h"
#include "ui/history.h"
#include "ui/history_list.h"
#include "ui/menu.h"
#include "ui/polls.h"
#include "ui/sections.h"

static int failures = 0;
static int checks = 0;
#define CHECK(cond) do { \
    checks++; \
    if (!(cond)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } \
} while (0)

namespace {

using telim::Json;
using telim::data::Chat;
using telim::data::Message;
using telim::data::Session;
namespace po = telim::polls;
namespace se = telim::sections;
namespace hi = telim::history;

Json parse(const std::string &s) {
    Json j;
    bool ok = telim::JsonParser(s).parse(j);
    if (!ok) std::printf("bad json: %s\n", s.c_str());
    return j;
}

std::string str(const Json &j, const char *k) {
    const Json *v = j.find(k);
    return v ? v->asString() : std::string();
}
int64_t num(const Json &j, const char *k) {
    const Json *v = j.find(k);
    return v ? v->asInt() : -999;
}
bool isNull(const Json &j, const char *k) {
    const Json *v = j.find(k);
    return v && v->isNull();
}

Chat makeChat(int64_t id, const char *kind) {
    Chat c;
    c.id = id;
    c.title = "Chat";
    c.kind = kind;
    c.historyLoaded = true;
    return c;
}

const char *kPollJson = R"({"@type":"poll","id":"5551","question":{"@type":"formattedText","text":"Lunch?","entities":[]},
 "options":[{"@type":"pollOption","id":"a","text":{"@type":"formattedText","text":"Pizza","entities":[]},"voter_count":3,"vote_percentage":60,"is_chosen":true,"is_being_chosen":false},
            {"@type":"pollOption","id":"b","text":{"@type":"formattedText","text":"Sushi","entities":[]},"voter_count":2,"vote_percentage":40,"is_chosen":false,"is_being_chosen":false}],
 "total_voter_count":5,"recent_voter_ids":[{"@type":"messageSenderUser","user_id":7},{"@type":"messageSenderChat","chat_id":-100}],
 "can_get_voters":true,"is_anonymous":false,"allows_multiple_answers":false,"allows_revoting":true,
 "type":{"@type":"pollTypeRegular"},"open_period":0,"close_date":0,"is_closed":false})";

const char *kQuizJson = R"({"@type":"poll","id":"5552","question":{"@type":"formattedText","text":"2+2?","entities":[]},
 "options":[{"@type":"pollOption","text":{"text":"3"},"voter_count":1,"vote_percentage":25,"is_chosen":true},
            {"@type":"pollOption","text":{"text":"4"},"voter_count":3,"vote_percentage":75,"is_chosen":false}],
 "total_voter_count":4,"is_anonymous":true,"allows_multiple_answers":false,
 "type":{"@type":"pollTypeQuiz","correct_option_ids":[1],"explanation":{"@type":"formattedText","text":"Basic maths","entities":[]}},
 "is_closed":false})";

void testPollParsing() {
    Message::Poll p;
    CHECK(telim::data::parsePoll(parse(kPollJson), p));
    CHECK(p.valid && p.id == 5551 && p.question == "Lunch?");
    CHECK(p.options.size() == 2 && p.options[0].text == "Pizza" && p.options[0].chosen);
    CHECK(p.options[0].voterCount == 3 && p.options[0].percent == 60);
    CHECK(p.totalVoters == 5 && !p.anonymous && !p.multiple && !p.quiz && p.revoting);
    CHECK(p.canGetVoters && !p.closed);
    CHECK(p.recentVoters.size() == 2 && p.recentVoters[0] == 7 && p.recentVoters[1] == -100);

    Message::Poll q;
    CHECK(telim::data::parsePoll(parse(kQuizJson), q));
    CHECK(q.quiz && !q.revoting && q.correct.size() == 1 && q.correct[0] == 1);
    CHECK(q.explanation == "Basic maths" && q.anonymous);
    CHECK(q.options[1].text == "4");

    // Older schema: plain-string question, correct_option_id.
    Message::Poll o;
    CHECK(telim::data::parsePoll(parse(R"({"@type":"poll","id":1,"question":"Old?",
        "options":[{"text":"x"},{"text":"y"}],"type":{"@type":"pollTypeQuiz","correct_option_id":0,"explanation":{"text":""}}})"), o));
    CHECK(o.question == "Old?" && o.quiz && o.correct.size() == 1 && o.correct[0] == 0);
    // Not a poll.
    Message::Poll none;
    CHECK(!telim::data::parsePoll(parse(R"({"@type":"checklist"})"), none) && !none.valid);

    // Checklist.
    Message::Checklist c;
    CHECK(telim::data::parseChecklist(parse(R"({"@type":"checklist","title":{"text":"Trip"},
        "tasks":[{"@type":"checklistTask","id":1,"text":{"text":"Tickets"},"completed_by":{"@type":"messageSenderUser","user_id":9},"completion_date":100},
                 {"@type":"checklistTask","id":2,"text":{"text":"Bags"},"completed_by":null,"completion_date":0}],
        "others_can_add_tasks":true,"can_add_tasks":true,"others_can_mark_tasks_as_done":true,"can_mark_tasks_as_done":true})"), c));
    CHECK(c.valid && c.title == "Trip" && c.tasks.size() == 2);
    CHECK(c.tasks[0].done() && c.tasks[0].completedBy == 9 && !c.tasks[1].done());
    CHECK(c.canMarkDone && c.canAddTasks && c.othersCanMarkDone);

    // messageContentText: formattedText question and checklists.
    Json pc = Json::makeObj();
    pc.set("@type", Json::makeStr("messagePoll"));
    pc.set("poll", parse(kPollJson));
    CHECK(telim::messageContentText(pc) == "[Poll] Lunch?");
    CHECK(telim::messageContentText(parse(R"({"@type":"messageChecklist","list":{"title":{"text":"Trip"}}})")) ==
          "[Checklist] Trip");
    // Call entries in history and the chat list.
    CHECK(telim::messageContentText(parse(
              R"({"@type":"messageCall","is_video":false,"discard_reason":{"@type":"callDiscardReasonHungUp"},"duration":192})")) ==
          "\xF0\x9F\x93\x9E Call (3:12)");
    CHECK(telim::messageContentText(parse(
              R"({"@type":"messageCall","is_video":true,"discard_reason":{"@type":"callDiscardReasonMissed"},"duration":0})")) ==
          "\xF0\x9F\x93\xB9 Missed video call");
    CHECK(telim::messageContentText(parse(
              R"({"@type":"messageCall","is_video":false,"discard_reason":{"@type":"callDiscardReasonDeclined"},"duration":0})")) ==
          "\xF0\x9F\x93\x9E Declined call");
    CHECK(telim::messageContentText(parse(
              R"({"@type":"messageCall","is_video":false,"discard_reason":{"@type":"callDiscardReasonHungUp"},"duration":3725})")) ==
          "\xF0\x9F\x93\x9E Call (1:02:05)");
}

Json messageJson(int64_t chat, int64_t id, const std::string &extra) {
    return parse(R"({"@type":"message","id":)" + std::to_string(id) + R"(,"chat_id":)" +
                 std::to_string(chat) +
                 R"(,"is_outgoing":false,"date":1000,"content":{"@type":"messageText","text":{"text":"hi","entities":[]}})" +
                 extra + "}");
}

void testMessageFields() {
    Session s;
    s.addChat(makeChat(10, "Channel"));
    // Scheduling + thread + reply info + channel post.
    Message m = s.parseMessage(messageJson(10, 5,
        R"(,"scheduling_state":{"@type":"messageSchedulingStateSendAtDate","send_date":5000,"repeat_period":0},
           "topic_id":{"@type":"messageTopicThread","message_thread_id":77},"is_channel_post":true,
           "interaction_info":{"@type":"messageInteractionInfo","view_count":1,"reply_info":{"@type":"messageReplyInfo","reply_count":4}})"));
    CHECK(m.scheduled && m.scheduleDate == 5000 && !m.sendWhenOnline);
    CHECK(m.threadId == 77 && m.isChannelPost && m.hasReplyInfo && m.replyCount == 4);
    Message w = s.parseMessage(messageJson(10, 6,
        R"(,"scheduling_state":{"@type":"messageSchedulingStateSendWhenOnline"},"message_thread_id":12)"));
    CHECK(w.scheduled && w.sendWhenOnline && w.threadId == 12);
    Message plain = s.parseMessage(messageJson(10, 7, ""));
    CHECK(!plain.scheduled && plain.threadId == 0 && !plain.hasReplyInfo);
    // Poll content.
    Json pm = messageJson(10, 8, "");
    Json content = Json::makeObj();
    content.set("@type", Json::makeStr("messagePoll"));
    content.set("poll", parse(kPollJson));
    pm.set("content", content);
    Message pmsg = s.parseMessage(pm);
    CHECK(pmsg.poll.valid && pmsg.poll.question == "Lunch?" && pmsg.kind == "messagePoll");
    // Caption entities.
    Message cap = s.parseMessage(parse(R"({"@type":"message","id":9,"chat_id":10,"content":{"@type":"messagePhoto",
        "photo":{"sizes":[]},"caption":{"@type":"formattedText","text":"bold caption",
        "entities":[{"@type":"textEntity","offset":0,"length":4,"type":{"@type":"textEntityTypeBold"}}]}}})"));
    CHECK(cap.media.caption == "bold caption" && cap.media.captionEntities.size() == 1 &&
          cap.media.captionEntities[0].type == "textEntityTypeBold");
    // Chat flags.
    s.upsertChat(parse(R"({"@type":"chat","id":20,"title":"G","type":{"@type":"chatTypeBasicGroup","basic_group_id":3},
        "has_scheduled_messages":true,"permissions":{"can_send_basic_messages":true,"can_pin_messages":true}})"));
    CHECK(s.chat(20) && s.chat(20)->hasScheduledMessages && s.chat(20)->canPinMessages);
}

void testScheduledStore() {
    Session s;
    s.addChat(makeChat(10, "Chat"));
    size_t before = s.chat(10)->messages.size();
    // A scheduled message from updateNewMessage lands in the scheduled
    // list, never in the history window.
    s.applyNewMessage(messageJson(10, 5,
        R"(,"is_outgoing":true,"scheduling_state":{"@type":"messageSchedulingStateSendAtDate","send_date":9000,"repeat_period":0})"),
        true);
    CHECK(s.chat(10)->messages.size() == before);
    CHECK(s.scheduledMessages(10).size() == 1 && s.chat(10)->hasScheduledMessages);
    // getChatScheduledMessages: sorted by date, when-online last.
    s.setScheduledMessages(10, parse(R"({"@type":"messages","total_count":3,"messages":[
        {"@type":"message","id":3,"chat_id":10,"scheduling_state":{"@type":"messageSchedulingStateSendWhenOnline"},"content":{"@type":"messageText","text":{"text":"c"}}},
        {"@type":"message","id":2,"chat_id":10,"scheduling_state":{"@type":"messageSchedulingStateSendAtDate","send_date":800},"content":{"@type":"messageText","text":{"text":"b"}}},
        {"@type":"message","id":1,"chat_id":10,"scheduling_state":{"@type":"messageSchedulingStateSendAtDate","send_date":900},"content":{"@type":"messageText","text":{"text":"a"}}}]})"));
    const auto &l = s.scheduledMessages(10);
    CHECK(l.size() == 3 && l[0].id == 2 && l[1].id == 1 && l[2].id == 3);
    CHECK(s.hasScheduledLoaded(10) && !s.hasScheduledLoaded(11));
    // Upsert moves by date; find; remove; delete update.
    Message moved = l[0];
    moved.scheduleDate = 950;
    s.upsertScheduled(moved);
    CHECK(s.scheduledMessages(10)[1].id == 2);
    CHECK(s.findScheduled(10, 1) != nullptr && s.findScheduled(10, 99) == nullptr);
    CHECK(s.removeScheduled(10, 1) && !s.removeScheduled(10, 1));
    s.applyDeleteMessages(10, {2});
    CHECK(s.scheduledMessages(10).size() == 1);
    s.applyDeleteMessages(10, {3});
    CHECK(s.scheduledMessages(10).empty() && !s.chat(10)->hasScheduledMessages);
    s.setHasScheduledMessages(10, true);
    CHECK(s.chat(10)->hasScheduledMessages);
    // Unknown chat: empty, no crash.
    CHECK(s.scheduledMessages(999).empty());
}

Message pollMessage(int64_t chat, int64_t id, bool mine) {
    Message m;
    m.id = id;
    m.chatId = chat;
    m.mine = mine;
    m.kind = "messagePoll";
    telim::data::parsePoll(parse(kPollJson), m.poll);
    return m;
}

void testPollLogic() {
    Message m = pollMessage(1, 2, true);
    po::Poll &p = m.poll;
    CHECK(po::hasVoted(p) && po::showResults(p) && !po::canVote(p));
    CHECK(po::canRetract(p) && po::canStop(m) && po::canViewVoters(p));
    CHECK(po::typeLabel(p) == "Public poll" && po::votersLabel(p) == "5 votes");
    CHECK(po::optionMark(p, 0) == po::Mark::Chosen && po::optionMark(p, 1) == po::Mark::None);
    CHECK(po::optionMark(p, 5) == po::Mark::None);
    CHECK(po::barFraction(p, 0) > 0.59f && po::barFraction(p, 0) < 0.61f && po::barFraction(p, 9) == 0);
    // Fresh poll: vote mode.
    po::Poll fresh = p;
    for (auto &o : fresh.options) o.chosen = false;
    CHECK(!po::hasVoted(fresh) && po::canVote(fresh) && !po::showResults(fresh));
    CHECK(!po::canRetract(fresh) && !po::canViewVoters(fresh));
    fresh.anonymous = true;
    CHECK(po::typeLabel(fresh) == "Anonymous poll");
    fresh.totalVoters = 1;
    CHECK(po::votersLabel(fresh) == "1 vote");
    fresh.totalVoters = 0;
    CHECK(po::votersLabel(fresh) == "No votes yet");
    // Closed: results, no vote, no retract, no stop.
    po::Poll closed = fresh;
    closed.closed = true;
    CHECK(po::showResults(closed) && !po::canVote(closed) && po::typeLabel(closed) == "Final results");
    Message closedMsg = m;
    closedMsg.poll.closed = true;
    CHECK(!po::canStop(closedMsg) && !po::canRetract(closedMsg.poll));
    // Others' polls and scheduled polls cannot be stopped.
    Message other = pollMessage(1, 3, false);
    CHECK(!po::canStop(other));
    Message sched = m;
    sched.scheduled = true;
    CHECK(!po::canStop(sched));
    // Quiz.
    po::Poll q;
    telim::data::parsePoll(parse(kQuizJson), q);
    CHECK(po::typeLabel(q) == "Anonymous quiz" && po::votersLabel(q) == "4 answers");
    CHECK(po::optionMark(q, 0) == po::Mark::Wrong && po::optionMark(q, 1) == po::Mark::Correct);
    CHECK(po::answeredWrong(q) && !po::canRetract(q));
    q.options[0].chosen = false;
    q.options[1].chosen = true;
    CHECK(!po::answeredWrong(q));
    // Selection toggling.
    CHECK((po::toggleSelection({}, 2, false) == std::vector<int>{2}));
    CHECK((po::toggleSelection({1}, 2, false) == std::vector<int>{2}));
    CHECK((po::toggleSelection({3}, 1, true) == std::vector<int>{1, 3}));
    CHECK((po::toggleSelection({1, 3}, 3, true) == std::vector<int>{1}));
}

void testSessionPolls() {
    Session s;
    Chat c = makeChat(1, "Group");
    c.messages.push_back(pollMessage(1, 2, false));
    s.addChat(c);
    // Retract: no option chosen, counts drop.
    CHECK(s.applyLocalPollVote(1, 2, {}, 42));
    const Message &m = s.chat(1)->messages.back();
    CHECK(!po::hasVoted(m.poll) && m.poll.totalVoters == 4 && m.poll.options[0].voterCount == 2);
    // Vote for option 1: counts and percentages recomputed.
    CHECK(s.applyLocalPollVote(1, 2, {1}, 42));
    const Message &m2 = s.chat(1)->messages.back();
    CHECK(m2.poll.options[1].chosen && m2.poll.options[1].voterCount == 3 && m2.poll.totalVoters == 5);
    CHECK(m2.poll.options[1].percent == 60 && m2.poll.options[0].percent == 40);
    CHECK(!m2.poll.recentVoters.empty() && m2.poll.recentVoters[0] == 42);
    // Close; a closed poll refuses votes.
    CHECK(s.applyLocalPollClose(1, 2) && s.chat(1)->messages.back().poll.closed);
    CHECK(!s.applyLocalPollVote(1, 2, {0}, 42));
    CHECK(!s.applyLocalPollVote(1, 77, {0}, 42));
    // updatePoll refreshes the loaded copy.
    Json up = parse(kPollJson);
    CHECK(s.applyPollUpdate(up) == 1);
    CHECK(!s.chat(1)->messages.back().poll.closed && s.chat(1)->messages.back().poll.options[0].chosen);
    Json other = parse(kQuizJson);
    CHECK(s.applyPollUpdate(other) == 0);
    // Checklist toggle.
    Message cl;
    cl.id = 3;
    cl.chatId = 1;
    cl.checklist.valid = true;
    Message::ChecklistTask t;
    t.id = 1;
    t.text = "A";
    cl.checklist.tasks.push_back(t);
    s.addMessage(1, cl);
    CHECK(s.applyLocalChecklistToggle(1, 3, 1, true, 42, 100));
    CHECK(s.chat(1)->messages.back().checklist.tasks[0].done());
    CHECK(s.applyLocalChecklistToggle(1, 3, 1, false, 42, 100));
    CHECK(!s.chat(1)->messages.back().checklist.tasks[0].done());
    CHECK(!s.applyLocalChecklistToggle(1, 3, 9, true, 42, 100));
}

void testPollRequests() {
    Json v = po::setPollAnswerRequest(5, 6, {0, 2});
    CHECK(str(v, "@type") == "setPollAnswer" && num(v, "chat_id") == 5 && num(v, "message_id") == 6);
    const Json *ids = v.find("option_ids");
    CHECK(ids && ids->isArray() && ids->arr.size() == 2 && ids->arr[1].asInt() == 2);
    Json r = po::setPollAnswerRequest(5, 6, {});
    CHECK(r.find("option_ids")->arr.empty());  // retract
    Json st = po::stopPollRequest(5, 6);
    CHECK(str(st, "@type") == "stopPoll" && isNull(st, "reply_markup"));
    Json pv = po::pollVotersRequest(5, 6, 1, 50, 25);
    CHECK(str(pv, "@type") == "getPollVoters" && num(pv, "option_id") == 1 &&
          num(pv, "offset") == 50 && num(pv, "limit") == 25);
    Json mk = po::markTasksRequest(5, 6, {1}, {2, 3});
    CHECK(str(mk, "@type") == "markChecklistTasksAsDone" &&
          mk.find("marked_as_done_task_ids")->arr.size() == 1 &&
          mk.find("marked_as_not_done_task_ids")->arr.size() == 2);

    // Drafts.
    po::PollDraft d;
    CHECK(po::validate(d) == "Enter a question.");
    std::snprintf(d.question, sizeof d.question, "  Where?  ");
    CHECK(po::validate(d) == "Add at least two options.");
    std::snprintf(d.options[0], sizeof d.options[0], "Here");
    std::snprintf(d.options[1], sizeof d.options[1], "Here");
    CHECK(po::validate(d) == "Options must be different.");
    std::snprintf(d.options[1], sizeof d.options[1], "There");
    CHECK(po::validate(d).empty());
    // Limits: add up to 12, then refuse; remove keeps two minimum.
    for (int i = 2; i < po::kMaxOptions; i++) CHECK(po::addOption(d));
    CHECK(d.optionCount == po::kMaxOptions && !po::addOption(d));
    while (d.optionCount > 2) po::removeOption(d, d.optionCount - 1);
    po::removeOption(d, 0);
    CHECK(d.optionCount == 2);
    // Quiz: correct answer required; index remapped past empty rows.
    po::addOption(d);  // row 2 empty
    po::addOption(d);  // row 3
    std::snprintf(d.options[3], sizeof d.options[3], "Nowhere");
    d.quiz = true;
    CHECK(po::validate(d) == "Choose the correct answer.");
    d.correct = 2;  // the empty row
    CHECK(po::validate(d) == "Choose the correct answer.");
    d.correct = 3;
    std::snprintf(d.explanation, sizeof d.explanation, "Because");
    CHECK(po::validate(d).empty());
    CHECK((po::filledOptions(d) == std::vector<std::string>{"Here", "There", "Nowhere"}));
    Json content = po::inputMessagePoll(d);
    CHECK(str(content, "@type") == "inputMessagePoll");
    CHECK(str(*content.find("question"), "text") == "Where?");
    CHECK(content.find("options")->arr.size() == 3);
    CHECK(str(content.find("options")->arr[2], "@type") == "inputPollOption");
    const Json *type = content.find("type");
    CHECK(type && str(*type, "@type") == "inputPollTypeQuiz");
    CHECK(type->find("correct_option_ids")->arr.size() == 1 &&
          type->find("correct_option_ids")->arr[0].asInt() == 2);
    CHECK(str(*type->find("explanation"), "text") == "Because");
    CHECK(!content.find("allows_multiple_answers")->asBool(true) &&
          !content.find("allows_revoting")->asBool(true));
    CHECK(content.find("is_anonymous")->asBool(false));
    // removeOption shifts the correct answer.
    po::removeOption(d, 0);
    CHECK(d.correct == 2);
    // Regular multiple-answer poll.
    po::PollDraft r2;
    std::snprintf(r2.question, sizeof r2.question, "Q");
    std::snprintf(r2.options[0], sizeof r2.options[0], "A");
    std::snprintf(r2.options[1], sizeof r2.options[1], "B");
    r2.multiple = true;
    r2.anonymous = false;
    Json c2 = po::inputMessagePoll(r2);
    CHECK(str(*c2.find("type"), "@type") == "inputPollTypeRegular");
    CHECK(c2.find("allows_multiple_answers")->asBool(false) && !c2.find("is_anonymous")->asBool(true));
    Json send = po::sendPollRequest(9, c2, 33, 4);
    CHECK(str(send, "@type") == "sendMessage" && num(send, "chat_id") == 9);
    CHECK(str(*send.find("topic_id"), "@type") == "messageTopicThread" &&
          num(*send.find("topic_id"), "message_thread_id") == 33);
    CHECK(num(*send.find("reply_to"), "message_id") == 4);
    CHECK(str(*send.find("input_message_content"), "@type") == "inputMessagePoll");
    Json send2 = po::sendPollRequest(9, c2, 0, 0);
    CHECK(isNull(send2, "topic_id") && isNull(send2, "reply_to"));
    // Mock echo from a draft.
    Message mm = po::mockMessage(r2, 77, 1000);
    CHECK(mm.poll.valid && mm.mine && mm.poll.options.size() == 2 && mm.poll.multiple);

    // Checklist draft.
    po::ChecklistDraft cl;
    CHECK(po::validate(cl) == "Enter a title.");
    std::snprintf(cl.title, sizeof cl.title, "Trip");
    CHECK(po::validate(cl) == "Add at least one task.");
    std::snprintf(cl.tasks[1], sizeof cl.tasks[1], "Tickets");
    CHECK(po::validate(cl).empty());
    Json cc = po::inputMessageChecklist(cl);
    CHECK(str(cc, "@type") == "inputMessageChecklist");
    const Json *list = cc.find("checklist");
    CHECK(list && str(*list, "@type") == "inputChecklist" && list->find("tasks")->arr.size() == 1);
    CHECK(num(list->find("tasks")->arr[0], "id") == 1);
    CHECK(list->find("others_can_mark_tasks_as_done")->asBool(false));
    for (int i = 2; i < po::kMaxTasks; i++) CHECK(po::addTask(cl));
    CHECK(!po::addTask(cl));
    Message cm = po::mockMessage(cl, 78, 1000);
    CHECK(cm.checklist.valid && cm.checklist.tasks.size() == 1);

    // Voters responses.
    int total = 0;
    std::vector<po::Voter> vs = po::parseVoters(parse(R"({"@type":"pollVoters","total_count":7,
        "voters":[{"@type":"pollVoter","voter_id":{"@type":"messageSenderUser","user_id":3},"date":50},
                  {"@type":"pollVoter","voter_id":{"@type":"messageSenderChat","chat_id":-9},"date":51}]})"), &total);
    CHECK(total == 7 && vs.size() == 2 && vs[0].id == 3 && vs[0].date == 50 && vs[1].id == -9);
    vs = po::parseVoters(parse(R"({"@type":"messageSenders","total_count":1,"senders":[{"@type":"messageSenderUser","user_id":4}]})"), &total);
    CHECK(vs.size() == 1 && vs[0].id == 4 && total == 1);
    po::VotersState vst;
    po::openVoters(vst, 1, 2);
    vst.pending[555] = 1;
    CHECK(!po::applyVotersResponse(vst, parse(R"({"@type":"pollVoters","@extra":556})")));
    CHECK(po::applyVotersResponse(vst, parse(R"({"@type":"pollVoters","@extra":555,"total_count":1,
        "voters":[{"voter_id":{"@type":"messageSenderUser","user_id":3}}]})")));
    CHECK(vst.voters[1].size() == 1 && vst.totals[1] == 1 && vst.pending.empty());
    vst.pending[600] = 0;
    CHECK(po::applyVotersResponse(vst, parse(R"({"@type":"error","@extra":600,"code":400,"message":"POLL_VOTE_REQUIRED"})")));
    CHECK(vst.error == "POLL_VOTE_REQUIRED");
}

void testSectionsRequests() {
    Json a = se::scheduledMessagesRequest(4);
    CHECK(str(a, "@type") == "getChatScheduledMessages" && num(a, "chat_id") == 4);
    Json now = se::sendNowRequest(4, 8);
    CHECK(str(now, "@type") == "editMessageSchedulingState" && isNull(now, "scheduling_state"));
    Json rs = se::rescheduleRequest(4, 8, 12345);
    const Json *ss = rs.find("scheduling_state");
    CHECK(ss && str(*ss, "@type") == "messageSchedulingStateSendAtDate" &&
          num(*ss, "send_date") == 12345 && num(*ss, "repeat_period") == 0);
    Json ro = se::rescheduleRequest(4, 8, 0, true);
    CHECK(str(*ro.find("scheduling_state"), "@type") == "messageSchedulingStateSendWhenOnline");
    Json del = se::deleteMessagesRequest(4, {8, 9});
    CHECK(str(del, "@type") == "deleteMessages" && del.find("message_ids")->arr.size() == 2 &&
          del.find("revoke")->asBool(false));
    Json ed = se::editTextRequest(4, 8, "new");
    CHECK(str(ed, "@type") == "editMessageText" &&
          str(*ed.find("input_message_content"), "@type") == "inputMessageText");
    CHECK(str(*ed.find("input_message_content")->find("text"), "text") == "new");
    Json pl = se::pinnedListRequest(4, 0, 100);
    CHECK(str(pl, "@type") == "searchChatMessages" &&
          str(*pl.find("filter"), "@type") == "searchMessagesFilterPinned" && num(pl, "limit") == 100);
    CHECK(str(se::unpinRequest(4, 8), "@type") == "unpinChatMessage");
    CHECK(str(se::unpinAllRequest(4), "@type") == "unpinAllChatMessages");
    Json th = se::messageThreadRequest(4, 8);
    CHECK(str(th, "@type") == "getMessageThread" && num(th, "message_id") == 8);
    Json thh = se::threadHistoryRequest(4, 8, 100, 50);
    CHECK(str(thh, "@type") == "getMessageThreadHistory" && num(thh, "from_message_id") == 100 &&
          num(thh, "offset") == 0 && num(thh, "limit") == 50);
}

void testScheduledLabels() {
    std::time_t t = std::time(nullptr);
    struct tm l {};
    localtime_r(&t, &l);
    l.tm_hour = 12;
    l.tm_min = 0;
    l.tm_sec = 0;
    int64_t noon = (int64_t)mktime(&l);
    Message m;
    m.scheduled = true;
    m.scheduleDate = (int32_t)(noon + 3600 * 6);  // 18:00 today
    CHECK(se::scheduledWhen(m, noon) == "Today at 18:00");
    CHECK(se::scheduledDayLabel(m, noon) == "Today");
    m.scheduleDate = (int32_t)(noon + 86400 - 3 * 3600);  // 09:00 tomorrow
    CHECK(se::scheduledWhen(m, noon) == "Tomorrow at 09:00");
    CHECK(se::scheduledDayLabel(m, noon) == "Tomorrow");
    m.scheduleDate = (int32_t)(noon + 5 * 86400);
    std::string far = se::scheduledWhen(m, noon);
    CHECK(far.find(" at 12:00") != std::string::npos && far.find("Today") == std::string::npos);
    m.sendWhenOnline = true;
    CHECK(se::scheduledWhen(m, noon) == "When online" && se::scheduledDayLabel(m, noon) == "When online");
    // Preview text.
    Message p;
    p.text = "line one\nline two";
    CHECK(se::previewText(p) == "line one line two");
    Message pm = pollMessage(1, 2, true);
    CHECK(se::previewText(pm) == "Poll: Lunch?");
    Message ph;
    ph.media.kind = "photo";
    ph.media.caption = "sunset";
    CHECK(se::previewText(ph) == "Photo, sunset");
    // Mock seeds.
    Session s;
    s.addChat(makeChat(10, "Group"));
    se::seedMockScheduled(s, 10, noon);
    CHECK(s.scheduledMessages(10).size() >= 4 && s.chat(10)->hasScheduledMessages);
    CHECK(s.scheduledMessages(10).back().sendWhenOnline);
}

void testPinnedBar() {
    hi::HistoryState st;
    st.pinnedMessageId = 40;
    st.pinnedText = "old";
    hi::setPinnedList(st, {60, 50, 40}, {"c", "b", "a"});
    CHECK(st.pinnedIndex == 2 && st.pinnedMessageId == 40 && st.pinnedText == "a");
    CHECK(hi::pinnedTitle(st) == "Pinned message #1");
    hi::pinnedCycleNext(st);  // wraps to the newest
    CHECK(st.pinnedIndex == 0 && st.pinnedMessageId == 60 && hi::pinnedTitle(st) == "Pinned message #3");
    hi::pinnedCycleNext(st);
    CHECK(st.pinnedMessageId == 50 && st.pinnedText == "b");
    hi::pinnedRemove(st, 50);
    CHECK(st.pinnedIds.size() == 2 && st.pinnedMessageId == 40);
    hi::pinnedRemove(st, 60);
    CHECK(st.pinnedIds.size() == 1 && st.pinnedMessageId == 40 && hi::pinnedTitle(st) == "Pinned message");
    hi::pinnedRemove(st, 40);
    CHECK(st.pinnedIds.empty() && st.pinnedMessageId == 0 && st.pinnedText.empty());
    hi::pinnedCycleNext(st);  // no-op on empty
    CHECK(st.pinnedMessageId == 0);
    // Not-shown id: newest shown first.
    hi::HistoryState s2;
    hi::setPinnedList(s2, {9, 8}, {"x", ""});
    CHECK(s2.pinnedIndex == 0 && s2.pinnedMessageId == 9);
    hi::pinnedCycleNext(s2);
    CHECK(s2.pinnedText == "Message");  // empty text gets a label
    // List response routing.
    hi::HistoryState s3;
    s3.pinnedListExtra = 70;
    CHECK(!hi::applyPinnedListResponse(s3, parse(R"({"@type":"foundChatMessages","@extra":71})")));
    CHECK(hi::applyPinnedListResponse(s3, parse(R"({"@type":"foundChatMessages","@extra":70,"total_count":2,
        "messages":[{"@type":"message","id":12,"content":{"@type":"messageText","text":{"text":"new"}}},
                    {"@type":"message","id":11,"content":{"@type":"messageText","text":{"text":"old"}}}]})")));
    CHECK(s3.pinnedIds.size() == 2 && s3.pinnedIds[0] == 12 && s3.pinnedMessageId == 12 &&
          s3.pinnedText == "new" && s3.pinnedListExtra == 0);
    hi::HistoryState s4;
    s4.pinnedListExtra = 5;
    s4.pinnedMessageId = 3;
    s4.pinnedText = "single";
    CHECK(hi::applyPinnedListResponse(s4, parse(R"({"@type":"error","@extra":5,"message":"x"})")));
    CHECK(s4.pinnedMessageId == 3 && s4.pinnedText == "single");  // error keeps the bar
    // Rights.
    Chat priv = makeChat(1, "Chat");
    Chat grp = makeChat(2, "Group");
    Chat ch = makeChat(3, "Channel");
    Chat sec = makeChat(4, "Secret");
    CHECK(hi::canPinIn(priv) && !hi::canPinIn(grp) && !hi::canPinIn(ch) && !hi::canPinIn(sec));
    grp.canPinMessages = true;
    CHECK(hi::canPinIn(grp));
    ch.memberStatus = 2;
    CHECK(hi::canPinIn(ch));
}

void testThreads() {
    CHECK(telim::history_list::commentsLabel(0, true) == "Leave a comment");
    CHECK(telim::history_list::commentsLabel(1, true) == "1 comment");
    CHECK(telim::history_list::commentsLabel(12, true) == "12 comments");
    CHECK(telim::history_list::commentsLabel(1, false) == "1 reply");
    CHECK(telim::history_list::commentsLabel(3, false) == "3 replies");

    Session s;
    s.addChat(makeChat(-100, "Channel"));
    se::Thread t;
    t.open = true;
    t.comments = true;
    t.sourceChatId = -100;
    t.sourceMessageId = 5;
    CHECK(se::threadTitle(t) == "Comments");
    se::applyThreadInfo(t, s, parse(R"({"@type":"messageThreadInfo","chat_id":-200,"message_thread_id":900,
        "reply_info":{"@type":"messageReplyInfo","reply_count":3},"unread_message_count":0,
        "messages":[{"@type":"message","id":900,"chat_id":-200,"content":{"@type":"messageText","text":{"text":"post"}}}]})"));
    CHECK(t.chatId == -200 && t.threadId == 900 && t.replyCount == 3 && t.hasRoot && t.root.id == 900);
    CHECK(se::threadTitle(t) == "Comments · 3");
    // History page: newest first in, oldest first stored, root dropped.
    se::applyThreadHistory(t, s, parse(R"({"@type":"messages","total_count":3,"messages":[
        {"@type":"message","id":903,"chat_id":-200,"content":{"@type":"messageText","text":{"text":"c"}}},
        {"@type":"message","id":902,"chat_id":-200,"content":{"@type":"messageText","text":{"text":"b"}}},
        {"@type":"message","id":900,"chat_id":-200,"content":{"@type":"messageText","text":{"text":"post"}}}]})"));
    CHECK(t.messages.size() == 2 && t.messages[0].id == 902 && t.messages[1].id == 903 && !t.atStart);
    // Older page with a duplicate and one new message.
    se::applyThreadHistory(t, s, parse(R"({"@type":"messages","messages":[
        {"@type":"message","id":902,"chat_id":-200,"content":{"@type":"messageText","text":{"text":"b"}}},
        {"@type":"message","id":901,"chat_id":-200,"content":{"@type":"messageText","text":{"text":"a"}}}]})"));
    CHECK(t.messages.size() == 3 && t.messages[0].id == 901 && !t.atStart);
    se::applyThreadHistory(t, s, parse(R"({"@type":"messages","messages":[]})"));
    CHECK(t.atStart);
    // Live message in the thread / elsewhere.
    CHECK(se::observeThreadMessage(t, s, parse(R"({"@type":"message","id":904,"chat_id":-200,
        "topic_id":{"@type":"messageTopicThread","message_thread_id":900},"content":{"@type":"messageText","text":{"text":"d"}}})")));
    CHECK(t.messages.size() == 4 && t.replyCount == 4);
    CHECK(!se::observeThreadMessage(t, s, parse(R"({"@type":"message","id":905,"chat_id":-200,
        "topic_id":{"@type":"messageTopicThread","message_thread_id":1},"content":{"@type":"messageText","text":{"text":"x"}}})")));
    CHECK(!se::observeThreadMessage(t, s, parse(R"({"@type":"message","id":906,"chat_id":-300,"message_thread_id":900})")));
    CHECK(!se::observeThreadMessage(t, s, parse(R"({"@type":"message","id":904,"chat_id":-200,"message_thread_id":900})")));
    // Synthetic chat: root first, then replies; group kind for names.
    Chat c = se::threadChat(t, s);
    CHECK(c.id == -200 && c.kind == "Group" && c.messages.size() == 5 && c.messages[0].id == 900);
    CHECK(c.historyLoaded && c.historyAtStart && c.historyAtEnd);

    // applyFrame routing through State.
    se::State st;
    st.thread = t;
    st.thread.infoExtra = 0;
    st.thread.historyExtra = 41;
    CHECK(se::applyFrame(st, s, parse(R"({"@type":"messages","@extra":41,"messages":[
        {"@type":"message","id":899,"chat_id":-200,"content":{"@type":"messageText","text":{"text":"z"}}}]})")));
    CHECK(st.thread.messages.front().id == 899);
    // New message update: observed, not consumed.
    CHECK(!se::applyFrame(st, s, parse(R"({"@type":"updateNewMessage","message":{"@type":"message","id":910,"chat_id":-200,"message_thread_id":900,"content":{"@type":"messageText","text":{"text":"live"}}}})")));
    CHECK(st.thread.messages.back().id == 910);
    // Deleted in the thread.
    CHECK(!se::applyFrame(st, s, parse(R"({"@type":"updateDeleteMessages","chat_id":-200,"message_ids":[910],"is_permanent":true})")));
    CHECK(st.thread.messages.back().id == 904);
    // Thread info error.
    st.thread.infoExtra = 50;
    CHECK(se::applyFrame(st, s, parse(R"({"@type":"error","@extra":50,"message":"MSG_ID_INVALID"})")));
    CHECK(st.thread.error == "MSG_ID_INVALID");

    // Scheduled and pinned responses.
    s.addChat(makeChat(10, "Group"));
    st.scheduledOpen = true;
    st.scheduledChatId = 10;
    st.scheduledExtra = 60;
    CHECK(se::applyFrame(st, s, parse(R"({"@type":"messages","@extra":60,"messages":[
        {"@type":"message","id":1,"chat_id":10,"scheduling_state":{"@type":"messageSchedulingStateSendAtDate","send_date":800},"content":{"@type":"messageText","text":{"text":"a"}}}]})")));
    CHECK(s.scheduledMessages(10).size() == 1 && !st.scheduledLoading && st.scheduledExtra == 0);
    st.scheduledExtra = 61;
    CHECK(se::applyFrame(st, s, parse(R"({"@type":"error","@extra":61,"message":"CHAT_ADMIN_REQUIRED"})")));
    CHECK(st.scheduledError == "CHAT_ADMIN_REQUIRED");
    st.pinnedChatId = 10;
    st.pinnedExtra = 62;
    CHECK(se::applyFrame(st, s, parse(R"({"@type":"foundChatMessages","@extra":62,"messages":[
        {"@type":"message","id":7,"chat_id":10,"is_pinned":true,"content":{"@type":"messageText","text":{"text":"p"}}},
        {"@type":"message","id":3,"chat_id":10,"is_pinned":true,"content":{"@type":"messageText","text":{"text":"q"}}}]})")));
    CHECK(st.pinned.size() == 2 && st.pinned[0].id == 7 && st.pinned[0].isPinned);
    CHECK(!se::applyFrame(st, s, parse(R"({"@type":"updateDeleteMessages","chat_id":10,"message_ids":[7]})")));
    CHECK(st.pinned.size() == 1 && st.pinned[0].id == 3);
    // An op: error toasts, ok asks the scheduled list to reload.
    st.ops.emplace_back(70, "send the message");
    CHECK(se::applyFrame(st, s, parse(R"({"@type":"ok","@extra":70})")));
    CHECK(st.ops.empty() && st.scheduledExtra == -1);
    st.ops.emplace_back(71, "unpin the message");
    CHECK(se::applyFrame(st, s, parse(R"({"@type":"error","@extra":71,"message":"MESSAGE_ID_INVALID"})")));
    CHECK(st.toast.find("Couldn't unpin the message") == 0);
    CHECK(!se::applyFrame(st, s, parse(R"({"@type":"ok","@extra":999})")));

    // Mock thread replies.
    std::vector<Message> rep = se::mockThreadReplies(10, 5, 3, 1000, {101, 102});
    CHECK(rep.size() == 3 && rep[0].threadId == 5 && rep[1].senderId == 102 && rep[2].date > rep[0].date);
    CHECK(se::mockThreadReplies(10, 5, 50, 1000, {}).size() == 8);
}

void testMenuAndSend() {
    namespace mn = telim::menu;
    auto has = [](const mn::Menu &m, mn::MenuAction a) {
        for (const auto &i : m.items)
            if (i.action == static_cast<int>(a)) return true;
        return false;
    };
    Message own = pollMessage(1, 2, true);
    mn::Menu m = mn::messageContextMenu(own, true, true);
    CHECK(has(m, mn::MenuAction::kRetractVote) && has(m, mn::MenuAction::kStopPoll) &&
          has(m, mn::MenuAction::kPollResults));
    Message quiz;
    quiz.id = 3;
    telim::data::parsePoll(parse(kQuizJson), quiz.poll);
    mn::Menu mq = mn::messageContextMenu(quiz, false, true);
    CHECK(!has(mq, mn::MenuAction::kRetractVote) && !has(mq, mn::MenuAction::kStopPoll) &&
          !has(mq, mn::MenuAction::kPollResults));  // anonymous quiz
    Message post;
    post.id = 5;
    post.text = "news";
    post.hasReplyInfo = true;
    post.isChannelPost = true;
    mn::Menu mp = mn::messageContextMenu(post, false, true);
    CHECK(has(mp, mn::MenuAction::kViewReplies));
    bool label = false;
    for (const auto &i : mp.items) label = label || i.label == "View comments";
    CHECK(label);
    Message plain;
    plain.id = 6;
    plain.text = "x";
    CHECK(!has(mn::messageContextMenu(plain, false, true), mn::MenuAction::kViewReplies));
    plain.hasReplyInfo = true;
    plain.replyCount = 2;
    CHECK(has(mn::messageContextMenu(plain, false, true), mn::MenuAction::kViewReplies));

    // Sends into a thread / scheduled sends leave no history echo.
    Session s;
    s.addChat(makeChat(10, "Group"));
    telim::TdClient td;
    telim::ApiWrap api(td, s);
    size_t before = s.chat(10)->messages.size();
    telim::SendOptions th;
    th.threadId = 900;
    CHECK(api.sendText(10, "in thread", th) != 0);
    CHECK(s.chat(10)->messages.size() == before);
    telim::SendOptions sc;
    sc.scheduleDate = 99999;
    CHECK(api.sendText(10, "later", sc) != 0);
    CHECK(s.chat(10)->messages.size() == before);
    // A plain send still echoes.
    api.sendText(10, "now", telim::SendOptions());
    CHECK(s.chat(10)->messages.size() == before + 1);
    // messageTopicJson shapes.
    CHECK(telim::messageTopicJson(0).isNull());
    CHECK(str(telim::messageTopicJson(4), "@type") == "messageTopicThread");
}

}  // namespace

int main() {
    testPollParsing();
    testMessageFields();
    testScheduledStore();
    testPollLogic();
    testSessionPolls();
    testPollRequests();
    testSectionsRequests();
    testScheduledLabels();
    testPinnedBar();
    testThreads();
    testMenuAndSend();
    std::printf("polls_threads: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
