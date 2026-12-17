// Telim — polls, quizzes and checklists (batch 5).
//
// Behaviour reference: tdesktop `history/view/media/history_view_poll`,
// `boxes/create_poll_box`, `info/polls/` as documented behaviour only
// (tdesktop is GPLv3, no code copied). Fluid (DESIGN_SYSTEM "Message":
// polls render inside the bubble; COMPONENT_ACTIONS "Media": polls
// submit only when permitted).
//
// TDLib (td_api.tl master, checked 18 Dec 2026):
//   poll id question:formattedText options:vector<pollOption>
//        total_voter_count recent_voter_ids can_get_voters is_anonymous
//        allows_multiple_answers allows_revoting type:PollType
//        close_date is_closed ...
//   pollTypeQuiz correct_option_ids:vector<int32> explanation
//   setPollAnswer chat_id message_id option_ids:vector<int32> = Ok
//        (empty option_ids retracts the vote)
//   stopPoll chat_id message_id reply_markup = Ok
//   getPollVoters chat_id message_id option_id offset limit = PollVoters
//        pollVoters total_count voters:vector<pollVoter voter_id date>
//   inputMessagePoll question options:vector<inputPollOption text media>
//        description media is_anonymous allows_multiple_answers
//        allows_revoting members_only country_codes shuffle_options
//        hide_results_until_closes type:InputPollType open_period
//        close_date is_closed
//   inputPollTypeRegular allow_adding_options
//   inputPollTypeQuiz correct_option_ids explanation explanation_media
//   checklist title tasks:vector<checklistTask id text completed_by
//        completion_date> others_can_add_tasks can_add_tasks
//        others_can_mark_tasks_as_done can_mark_tasks_as_done
//   inputMessageChecklist checklist:inputChecklist title tasks
//        others_can_add_tasks others_can_mark_tasks_as_done
//   markChecklistTasksAsDone chat_id message_id marked_as_done_task_ids
//        marked_as_not_done_task_ids = Ok
// Sending a checklist needs Telegram Premium (the server refuses it
// otherwise; the box says so).

#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include <cui/cui.h>

#include "apiwrap/api_wrap.h"
#include "data/model.h"
#include "json.h"

namespace telim::polls {

using Poll = data::Message::Poll;
using Checklist = data::Message::Checklist;

// Telegram's limits for a new poll / checklist.
constexpr int kMinOptions = 2;
constexpr int kMaxOptions = 12;
constexpr int kQuestionMax = 255;
constexpr int kOptionMax = 100;
constexpr int kExplanationMax = 200;
constexpr int kMaxTasks = 30;
constexpr int kTaskMax = 100;

// ------------------------------------------------------------ vote logic
bool hasVoted(const Poll &p);
// Results show once the user voted or the poll is closed.
bool showResults(const Poll &p);
bool canVote(const Poll &p);
// Retract: voted, open, not a quiz, revoting allowed.
bool canRetract(const Poll &p);
// Stop: the sender's own open poll (not scheduled, not a local echo).
bool canStop(const data::Message &m);
// Voters list: non-anonymous with results visible and at least a vote.
bool canViewVoters(const Poll &p);
// Selection toggle before submitting: single-answer polls replace the
// selection, multiple-answer polls toggle the option.
std::vector<int> toggleSelection(const std::vector<int> &sel, int option,
                                 bool multiple);
// "Anonymous poll", "Public poll", "Anonymous quiz", "Quiz",
// "Final results" (closed).
std::string typeLabel(const Poll &p);
// "No votes yet" / "1 vote" / "12 votes" ("answer(s)" for quizzes).
std::string votersLabel(const Poll &p);
// Per-option mark in results: the user's choice, the quiz's correct
// answer, or the user's wrong quiz answer.
enum class Mark { None, Chosen, Correct, Wrong };
Mark optionMark(const Poll &p, int index);
// The user answered a quiz wrong (the explanation is offered).
bool answeredWrong(const Poll &p);
// Result bar fraction 0..1 for an option (its share of the voters).
float barFraction(const Poll &p, int index);

// ------------------------------------------------------------- requests
Json setPollAnswerRequest(int64_t chatId, int64_t messageId,
                          const std::vector<int> &optionIds);
Json stopPollRequest(int64_t chatId, int64_t messageId);
Json pollVotersRequest(int64_t chatId, int64_t messageId, int option,
                       int offset, int limit);
Json markTasksRequest(int64_t chatId, int64_t messageId,
                      const std::vector<int32_t> &done,
                      const std::vector<int32_t> &notDone);

// ------------------------------------------------------------- creation
struct PollDraft {
    char question[kQuestionMax + 1] = "";
    char options[kMaxOptions][kOptionMax + 1] = {};
    int optionCount = 2;
    bool anonymous = true;
    bool multiple = false;
    bool quiz = false;
    int correct = -1;  // quiz: the correct option index
    char explanation[kExplanationMax + 1] = "";
};
struct ChecklistDraft {
    char title[kQuestionMax + 1] = "";
    char tasks[kMaxTasks][kTaskMax + 1] = {};
    int taskCount = 2;
    bool othersCanAdd = true;
    bool othersCanMark = true;
};
// Trimmed non-empty options, in order.
std::vector<std::string> filledOptions(const PollDraft &d);
// "" when the draft can be sent, else the reason shown in the box.
std::string validate(const PollDraft &d);
std::string validate(const ChecklistDraft &d);
// Add an empty option / task row (false at the limit); remove one.
bool addOption(PollDraft &d);
void removeOption(PollDraft &d, int index);
bool addTask(ChecklistDraft &d);
void removeTask(ChecklistDraft &d, int index);
// input_message_content for sendMessage. The quiz correct index is
// remapped to the filled options (empty rows are dropped).
Json inputMessagePoll(const PollDraft &d);
Json inputMessageChecklist(const ChecklistDraft &d);
// Full sendMessage request (topic_id = the thread, when set).
Json sendPollRequest(int64_t chatId, const Json &content, int64_t threadId,
                     int64_t replyToId);
// A Message for the mock echo / tests built from a draft.
data::Message mockMessage(const PollDraft &d, int64_t id, int64_t now);
data::Message mockMessage(const ChecklistDraft &d, int64_t id, int64_t now);

// ------------------------------------------------------------ box state
struct CreateState {
    bool open = false;
    int64_t chatId = 0;
    int64_t threadId = 0;
    bool checklist = false;  // the box's Checklist tab
    PollDraft poll;
    ChecklistDraft list;
    std::string error;   // last validation / server error
    bool submitted = false;  // validation errors show after a try
};
void openCreate(CreateState &st, int64_t chatId, int64_t threadId,
                bool checklist = false);
// What the box asks the caller to do this frame.
struct CreateResult {
    bool send = false;  // content is ready (validated)
    Json content;       // inputMessagePoll / inputMessageChecklist
    bool isChecklist = false;
};
CreateResult drawCreateBox(cui_ctx *ui, CreateState &st, bool premium);

// --------------------------------------------------------- voters dialog
struct Voter {
    int64_t id = 0;
    int32_t date = 0;
};
struct VotersState {
    bool open = false;
    int64_t chatId = 0;
    int64_t messageId = 0;
    int option = 0;           // option tab shown
    std::map<int, std::vector<Voter>> voters;   // per option
    std::map<int, int> totals;                  // per option total_count
    std::map<int64_t, int> pending;             // @extra -> option
    std::string error;
};
void openVoters(VotersState &st, int64_t chatId, int64_t messageId);
// Parse a pollVoters object (also accepts the older messageSenders /
// chatMembers shapes): voters in order.
std::vector<Voter> parseVoters(const Json &frame, int *totalOut);
bool applyVotersResponse(VotersState &st, const Json &frame);
// Draw the dialog for the poll in `m` (requests a page per option tab
// live; mock lists the poll's recent voters).
void drawVoters(cui_ctx *ui, VotersState &st, const data::Message *m,
                data::Session &session, ApiWrap &api, bool mock);

}  // namespace telim::polls
