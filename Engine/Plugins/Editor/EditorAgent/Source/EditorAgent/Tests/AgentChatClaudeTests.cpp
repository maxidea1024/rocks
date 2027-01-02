#include "../Private/AgentChatMode.h"
#include "AgentChatScene.h"

using namespace rocks;

// Claude Code와 나누는 대화의 시험이다: 시작, 답과 생각, 도구, 허락, 모드, 오류.
namespace agent_chat_claude_tests_file {

using agent_chat_test::ChatScene;
using agent_chat_test::FakeTime;
using editor::AgentChatAnswerRole;
using editor::AgentChatEntryKind;
using editor::AgentChatFault;
using editor::AgentChatGate;
using editor::AgentChatMode;
using editor::AgentChatOutcome;
using editor::AgentChatRequestKind;
using editor::AgentChatToolKind;
using editor::AgentChatToolState;
using editor::AgentChatTurnState;

namespace {

constexpr StringView Init = R"({"type":"system","subtype":"init","session_id":"c1",)"
                            R"("mcp_servers":[{"name":"rocks","status":"connected"}]})";

bool Start(ChatScene& scene, StringView text) noexcept {
    return scene.Send(text) && scene.Ready() && scene.Hear(Init);
}

} // namespace

TEST(AgentChatClaude_SpeaksWhenReady) {
    ChatScene scene(false);
    CHECK(!scene.Send("   "));
    CHECK(scene.link.starts == 0);
    REQUIRE(scene.Send(" Add a \"lamp\" "));
    CHECK(scene.chat.IsStarting());
    CHECK(scene.link.TookSent("\"subtype\":\"initialize\""));
    REQUIRE(scene.ReplyToClaude(ChatScene::Models));
    CHECK(scene.link.TookSent("\"subtype\":\"get_settings\""));
    REQUIRE(scene.ReplyToClaude(R"({"applied":{"model":"big-1","effort":"high"}})"));
    CHECK(!scene.chat.IsStarting());
    CHECK(scene.link.TookSent(R"("content":[{"type":"text","text":"Add a \"lamp\""}])"));
    CHECK(scene.chat.Title() == "Add a \"lamp\"");

    // 고를 것은 프로그램이 준 그대로다.
    const editor::AgentChatOption* model = scene.chat.Option("model");
    REQUIRE(model != nullptr && model->choices.Size() == 2);
    CHECK(model->current.View() == "default");
    const editor::AgentChatOption* effort = scene.chat.Option("effort");
    REQUIRE(effort != nullptr);
    CHECK(effort->current.View() == "high" && effort->choices.Size() == 2);
    REQUIRE(scene.chat.Option(AgentChatMode::Option) != nullptr);
    CHECK(scene.chat.Option(AgentChatMode::Option)->current.View() == AgentChatMode::Level);
    CHECK(scene.chat.Gate() == AgentChatGate::Edit);
}

TEST(AgentChatClaude_ShowsAnswerThoughtAndTool) {
    ChatScene scene(false);
    REQUIRE(Start(scene, "hi"));
    CHECK(scene.chat.Session() == "c1");
    REQUIRE(scene.Hear(
        R"({"type":"stream_event","event":{"type":"content_block_start","content_block":{"type":"thinking"}}})"));
    CHECK(scene.Last().kind == AgentChatEntryKind::Thought);
    FakeTime::Now() += 2500;
    REQUIRE(scene.Hear(
        R"({"type":"stream_event","event":{"delta":{"type":"text_delta","text":"Do"}}})"));
    const editor::AgentChatEntry& thought = scene.chat.Entries()[1];
    CHECK(thought.ended - thought.started == 2500);
    REQUIRE(scene.Hear(
        R"({"type":"stream_event","event":{"delta":{"type":"text_delta","text":"ne"}}})"));
    CHECK(scene.Last().kind == AgentChatEntryKind::Answer && scene.Last().text.View() == "Done");
    // 하위 에이전트의 말은 섞지 않는다.
    REQUIRE(scene.Hear(
        R"({"type":"assistant","parent_tool_use_id":"x","message":{"content":[{"type":"text","text":"inner"}]}})"));

    REQUIRE(scene.Hear(
        R"({"type":"assistant","message":{"usage":{"input_tokens":20000},"content":[{"type":"text","text":"Done."},{"type":"tool_use","id":"t1","name":"mcp__rocks__edit","input":{"title":"Add lamp","ops":[1,2]}}]}})"));
    CHECK(scene.chat.Entries()[2].text.View() == "Done.");
    REQUIRE(scene.Last().kind == AgentChatEntryKind::Tool);
    const editor::AgentChatTool& tool = *scene.Last().tool;
    CHECK(tool.kind == AgentChatToolKind::Level && tool.name.View() == "edit");
    CHECK(tool.subject.View() == "Add lamp" && tool.count == 2);
    CHECK(tool.state == AgentChatToolState::Running);
    REQUIRE(scene.Hear(
        R"({"type":"user","message":{"content":[{"type":"tool_result","tool_use_id":"t1","content":[{"type":"text","text":"created #12"}]}]}})"));
    CHECK(scene.Last().tool->state == AgentChatToolState::Done);
    CHECK(scene.Last().tool->output.View() == "created #12");

    REQUIRE(scene.Hear(
        R"({"type":"result","subtype":"success","is_error":false,"usage":{"input_tokens":5,"cache_read_input_tokens":90,"cache_creation_input_tokens":10,"output_tokens":7},"modelUsage":{"big-1":{"contextWindow":200000}}})"));
    CHECK(!scene.chat.IsWorking());
    const editor::AgentChatTurn& turn = scene.chat.Turns()[0];
    CHECK(turn.state == AgentChatTurnState::Completed);
    CHECK(turn.tokens.read == 105 && turn.tokens.cached == 90 && turn.tokens.written == 7);
    CHECK(scene.chat.ContextUsed() == 20000 && scene.chat.ContextSize() == 200000);
    CHECK(scene.chat.IsUnseen());
    CHECK(scene.link.running);
    // 첫 차례가 끝나면 제목을 지어 달라고 한다.
    CHECK(scene.link.TookSent("\"subtype\":\"generate_session_title\""));
    REQUIRE(scene.ReplyToClaude(R"({"title":"Lamp above the crate"})"));
    CHECK(scene.chat.Title() == "Lamp above the crate");
}

TEST(AgentChatClaude_AsksBeforeCommands) {
    ChatScene scene(false);
    REQUIRE(Start(scene, "run it"));
    REQUIRE(scene.Hear(
        R"({"type":"assistant","message":{"content":[{"type":"tool_use","id":"b1","name":"Bash","input":{"command":"ls"}}]}})"));
    scene.link.sent.Clear();
    REQUIRE(scene.Hear(
        R"({"type":"control_request","request_id":"q1","request":{"subtype":"can_use_tool","tool_name":"Bash","tool_use_id":"b1","description":"List files","input":{"command":"ls","n":1.50},"permission_suggestions":[{"type":"setMode","mode":"acceptEdits"},{"type":"addRules","behavior":"allow","rules":[{"toolName":"Bash","ruleContent":"ls"}]}]}})"));
    // 대신 답하지 않는다.
    CHECK(scene.link.sent.IsEmpty());
    REQUIRE(scene.chat.Requests().Size() == 1);
    const editor::AgentChatRequest& request = scene.chat.Requests()[0];
    CHECK(request.kind == AgentChatRequestKind::Command && request.detail.View() == "ls");
    REQUIRE(request.answers.Size() == 3);
    CHECK(request.answers[1].role == AgentChatAnswerRole::AllowInChat);
    CHECK(scene.Last().tool->state == AgentChatToolState::Waiting);
    // 사용자를 기다리는 동안은 에이전트가 조용한 것이 아니다.
    FakeTime::Now() += 60'000;
    CHECK(scene.chat.SilentFor() == 0);

    // 규칙만 이 세션에 더한다. 모드의 제안은 쓰지 않고 입력은 받은 그대로다.
    scene.chat.Answer(request.number, 1, {});
    CHECK(scene.link.sent.View().Contains(R"("updatedInput":{"command":"ls","n":1.50})"));
    CHECK(scene.link.sent.View().Contains(
        R"("rules":[{"toolName":"Bash","ruleContent":"ls"}],"behavior":"allow","destination":"session")"));
    CHECK(!scene.link.sent.View().Contains("acceptEdits"));
    CHECK(scene.chat.Requests().IsEmpty());
    CHECK(scene.Last().tool->state == AgentChatToolState::Running);
    // 무엇을 허락했는지 그 도구에 남는다.
    REQUIRE(scene.Last().decision);
    CHECK(scene.Last().decision->outcome == AgentChatOutcome::AllowedInChat);

    // 거절하면 까닭을 전하고, 프로그램이 실패라고 알려도 거절로 남는다.
    REQUIRE(scene.Hear(
        R"({"type":"control_request","request_id":"q2","request":{"subtype":"can_use_tool","tool_name":"Bash","tool_use_id":"b1","input":{"command":"rm x"}}})"));
    scene.link.sent.Clear();
    scene.chat.Answer(scene.chat.Requests()[0].number, 99, "use git");
    CHECK(scene.link.TookSent(R"("behavior":"deny","message":"use git")"));
    REQUIRE(scene.Hear(
        R"({"type":"user","message":{"content":[{"type":"tool_result","tool_use_id":"b1","is_error":true,"content":"no"}]}})"));
    CHECK(scene.Last().tool->state == AgentChatToolState::Declined);
    REQUIRE(scene.Last().decision);
    CHECK(scene.Last().decision->outcome == AgentChatOutcome::Declined);
    CHECK(scene.Last().decision->note.View() == "use git");

    // 거둔 물음은 사라지고 모르는 물음에는 오류로 답한다.
    REQUIRE(scene.Hear(
        R"({"type":"control_request","request_id":"q3","request":{"subtype":"can_use_tool","tool_name":"WebFetch","input":{"url":"u"}}})"));
    CHECK(scene.chat.Requests().Size() == 1);
    REQUIRE(scene.Hear(R"({"type":"control_cancel_request","request_id":"q3"})"));
    CHECK(scene.chat.Requests().IsEmpty());
    // 도구가 아직 없는 물음은 자기 항목으로 남는다.
    REQUIRE(scene.Last().kind == AgentChatEntryKind::Request && scene.Last().decision);
    CHECK(scene.Last().decision->outcome == AgentChatOutcome::Withdrawn);
    scene.link.sent.Clear();
    REQUIRE(scene.Hear(
        R"({"type":"control_request","request_id":"q4","request":{"subtype":"hook_callback"}})"));
    CHECK(scene.link.TookSent("\"subtype\":\"error\",\"request_id\":\"q4\""));
}

TEST(AgentChatClaude_FilesModeAllowsProjectText) {
    ChatScene scene(false);
    REQUIRE(Start(scene, "fix the script"));
    constexpr StringView Edit =
        R"({"type":"control_request","request_id":"q1","request":{"subtype":"can_use_tool","tool_name":"Edit","input":{"file_path":"/project/Scripts/Door.spark","old_string":"a","new_string":"b"}}})";
    REQUIRE(scene.Hear(Edit));
    REQUIRE(scene.chat.Requests().Size() == 1);
    CHECK(scene.chat.Requests()[0].kind == AgentChatRequestKind::FileEdit);
    REQUIRE(scene.chat.Requests()[0].files.Size() == 1);
    CHECK(scene.chat.Requests()[0].files[0].after.View() == "b");

    // 이 대화 동안 허용은 모드를 바꾼다.
    scene.link.sent.Clear();
    scene.chat.Answer(scene.chat.Requests()[0].number, 1, {});
    CHECK(scene.chat.IsChoosing(AgentChatMode::Option));
    CHECK(scene.link.sent.View().Contains("\"behavior\":\"allow\""));
    // 넓은 허락을 뜻하는 프로그램의 모드는 쓰지 않는다.
    CHECK(!scene.link.sent.View().Contains("acceptEdits"));
    REQUIRE(scene.ReplyToClaude("{}"));
    REQUIRE(scene.ReplyToClaude(R"({"applied":{"model":"big-1","effort":"high"}})"));
    CHECK(!scene.chat.IsChoosing(AgentChatMode::Option));
    CHECK(scene.chat.Option(AgentChatMode::Option)->current.View() == AgentChatMode::Files);

    scene.link.sent.Clear();
    REQUIRE(scene.Hear(Edit));
    CHECK(scene.chat.Requests().IsEmpty());
    CHECK(scene.link.TookSent("\"behavior\":\"allow\""));
    // 프로젝트 밖의 파일은 그래도 묻는다.
    REQUIRE(scene.Hear(
        R"({"type":"control_request","request_id":"q2","request":{"subtype":"can_use_tool","tool_name":"Write","input":{"file_path":"/etc/hosts","content":"x"}}})"));
    CHECK(scene.chat.Requests().Size() == 1);
}

TEST(AgentChatClaude_PlansThenOpensTheGate) {
    ChatScene scene(false);
    REQUIRE(scene.chat.Choose(AgentChatMode::Option, AgentChatMode::Plan));
    REQUIRE(scene.Send("plan a room"));
    REQUIRE(scene.ReplyToClaude(ChatScene::Models));
    scene.link.sent.Clear();
    REQUIRE(scene.ReplyToClaude(R"({"applied":{"model":"big-1"}})"));
    // 모드를 먼저 전하고 받아들인 뒤에 말한다. 그 사이의 문은 엄한 쪽이다.
    CHECK(scene.link.sent.View().Contains(R"("subtype":"set_permission_mode","mode":"plan")"));
    CHECK(!scene.link.sent.View().Contains("plan a room"));
    CHECK(scene.chat.Gate() == AgentChatGate::ReadOnly);
    REQUIRE(scene.ReplyToClaude("{}"));
    REQUIRE(scene.ReplyToClaude(R"({"applied":{"model":"big-1"}})"));
    CHECK(scene.link.TookSent("plan a room"));
    CHECK(scene.chat.Gate() == AgentChatGate::ReadOnly);

    REQUIRE(scene.Hear(Init));
    REQUIRE(scene.Hear(
        R"({"type":"control_request","request_id":"p1","request":{"subtype":"can_use_tool","tool_name":"ExitPlanMode","input":{"plan":"1. Walls"}}})"));
    REQUIRE(scene.chat.Requests().Size() == 1);
    CHECK(scene.chat.Requests()[0].kind == AgentChatRequestKind::Plan);
    CHECK(scene.Last().text.View() == "1. Walls");
    CHECK(scene.chat.Requests()[0].answers.Size() == 2);
    scene.chat.Answer(scene.chat.Requests()[0].number, 0, {});
    // 모드를 허락보다 먼저 바꾼다.
    const StringView sent = scene.link.sent.View();
    const usize mode = sent.Find("\"mode\":\"default\"");
    const usize allowed = sent.Find("\"behavior\":\"allow\"");
    CHECK(mode != IndexNone && allowed != IndexNone && mode < allowed);
}

TEST(AgentChatClaude_AsksQuestions) {
    ChatScene scene(false);
    REQUIRE(Start(scene, "make a door"));
    // 물음은 카드가 보이므로 도구 줄로 또 보이지 않는다.
    REQUIRE(scene.Hear(
        R"({"type":"assistant","message":{"content":[{"type":"tool_use","id":"a1","name":"AskUserQuestion","input":{"questions":[]}}]}})"));
    CHECK(scene.Count(AgentChatEntryKind::Tool) == 0);
    REQUIRE(scene.Hear(
        R"({"type":"control_request","request_id":"q1","request":{"subtype":"can_use_tool","tool_name":"AskUserQuestion","input":{"questions":[{"question":"Which side?","options":[{"label":"Left","description":"near"},{"label":"Right"}]}]}}})"));
    REQUIRE(scene.chat.Requests().Size() == 1);
    const editor::AgentChatRequest& request = scene.chat.Requests()[0];
    CHECK(request.kind == AgentChatRequestKind::Question);
    REQUIRE(request.questions.Size() == 1 && request.questions[0].choices.Size() == 2);
    scene.chat.SetQuestionAnswer(request.number, 0, "Left");
    scene.chat.Answer(request.number, 0, {});
    CHECK(scene.link.TookSent(R"("answers":{"Which side?":"Left"}})"));
    REQUIRE(scene.Last().kind == AgentChatEntryKind::Request && scene.Last().decision);
    const editor::AgentChatDecision& decision = *scene.Last().decision;
    CHECK(decision.outcome == AgentChatOutcome::Allowed);
    REQUIRE(decision.questions.Size() == 1);
    CHECK(decision.questions[0].text.View() == "Which side?");
    CHECK(decision.questions[0].answer.View() == "Left");
}

TEST(AgentChatClaude_ShowsWhatASubagentDid) {
    ChatScene scene(false);
    REQUIRE(Start(scene, "look around"));
    REQUIRE(scene.Hear(
        R"({"type":"assistant","message":{"content":[{"type":"tool_use","id":"t1","name":"Task","input":{"description":"Look"}}]}})"));
    const usize shown = scene.chat.Entries().Size();
    REQUIRE(scene.Hear(
        R"({"type":"assistant","parent_tool_use_id":"t1","message":{"content":[{"type":"tool_use","id":"s1","name":"Read","input":{"file_path":"/project/a.txt"}}]}})"));
    REQUIRE(scene.Hear(
        R"({"type":"assistant","parent_tool_use_id":"t1","message":{"content":[{"type":"tool_use","id":"s2","name":"Bash","input":{"command":"ls"}}]}})"));
    // 대화에 줄을 더하지 않고 맡긴 도구에 모은다.
    REQUIRE(scene.chat.Entries().Size() == shown && scene.Last().tool);
    const StringView activity = scene.Last().tool->activity.View();
    CHECK(activity.Contains("a.txt") && activity.Contains("ls"));
    CHECK(activity.Find("a.txt") < activity.Find("ls"));
    // 모르는 도구의 것은 버린다.
    REQUIRE(scene.Hear(
        R"({"type":"assistant","parent_tool_use_id":"gone","message":{"content":[{"type":"tool_use","id":"s3","name":"Read","input":{"file_path":"b"}}]}})"));
    CHECK(scene.chat.Entries().Size() == shown);
}

TEST(AgentChatClaude_StopsAndGoesOn) {
    ChatScene scene(false);
    REQUIRE(Start(scene, "build a city"));
    REQUIRE(scene.Hear(
        R"({"type":"assistant","message":{"content":[{"type":"tool_use","id":"t1","name":"Read","input":{"file_path":"/project/a/b.txt"}}]}})"));
    CHECK(scene.Last().tool->subject.View() == "b.txt");
    scene.chat.Stop();
    CHECK(scene.chat.IsStopping());
    CHECK(scene.chat.Gate() == AgentChatGate::Closed);
    CHECK(scene.link.TookSent("\"subtype\":\"interrupt\""));
    REQUIRE(scene.Hear(
        R"({"type":"result","subtype":"error_during_execution","is_error":true,"errors":["aborted"]})"));
    CHECK(scene.chat.Turns()[0].state == AgentChatTurnState::Stopped);
    CHECK(scene.Last().kind == AgentChatEntryKind::Tool);
    CHECK(scene.Last().tool->state == AgentChatToolState::Cancelled);
    // 다음 말까지 문이 닫혀 있다.
    CHECK(scene.chat.Gate() == AgentChatGate::Closed);
    REQUIRE(scene.Send("smaller"));
    CHECK(scene.chat.Gate() == AgentChatGate::Edit);
    CHECK(scene.link.starts == 1);

    // 대답이 없으면 한 번 더 눌러 끝낸다.
    scene.chat.Stop();
    CHECK(scene.link.running);
    scene.chat.Stop();
    CHECK(!scene.link.running && !scene.chat.IsWorking());
}

TEST(AgentChatClaude_TellsWhatWentWrong) {
    ChatScene scene(false);
    REQUIRE(scene.Send("hi"));
    REQUIRE(scene.Ready());
    REQUIRE(scene.Hear(
        R"({"type":"system","subtype":"init","session_id":"a","mcp_servers":[{"name":"rocks","status":"failed"}]})"));
    CHECK(scene.Last().fault == AgentChatFault::NoEditor);
    REQUIRE(scene.Hear(R"({"type":"system","subtype":"api_retry","error":"overloaded"})"));
    CHECK(scene.chat.IsRetrying());
    REQUIRE(scene.Hear(
        R"({"type":"result","subtype":"success","is_error":true,"result":"Rate limit reached"})"));
    CHECK(scene.Last().fault == AgentChatFault::Reported);
    CHECK(scene.Last().text.View() == "Rate limit reached");
    CHECK(scene.chat.Turns()[0].state == AgentChatTurnState::Failed);
    CHECK(!scene.chat.IsRetrying() && scene.link.running);

    REQUIRE(scene.Send("again"));
    REQUIRE(scene.Hear(
        R"({"type":"result","subtype":"success","is_error":true,"result":"Please run /login"})"));
    CHECK(scene.Last().fault == AgentChatFault::SignIn);
    CHECK(!scene.link.running);
}

// 로그인이 끝난 프로그램은 오류를 답처럼 한 번, 차례의 끝으로 한 번 보낸다(2.1.358의 글). 안내는
// 하나이고 로그인 안내다.
TEST(AgentChatClaude_TellsAnExpiredSignInOnce) {
    ChatScene scene(false);
    REQUIRE(Start(scene, "hi"));
    const usize before = scene.chat.Entries().Size();
    REQUIRE(scene.Hear(
        R"({"type":"assistant","error":"authentication_failed","message":{"role":"assistant","content":[{"type":"text","text":"Failed to authenticate"}]}})"));
    CHECK(scene.chat.Entries().Size() == before);
    REQUIRE(scene.Hear(
        R"({"type":"result","subtype":"success","is_error":true,"result":"Failed to authenticate"})"));
    CHECK(scene.chat.Entries().Size() == before + 1);
    CHECK(scene.Last().fault == AgentChatFault::SignIn);
    CHECK(scene.Last().text.View() == "Failed to authenticate");
    CHECK(!scene.link.running);
}

// 오류 뒤에 진짜 답이 오면 차례는 실패가 아니다.
TEST(AgentChatClaude_ForgetsAnErrorItGotOver) {
    ChatScene scene(false);
    REQUIRE(Start(scene, "hi"));
    REQUIRE(scene.Hear(
        R"({"type":"assistant","error":"server_error","message":{"role":"assistant","content":[{"type":"text","text":"Overloaded"}]}})"));
    REQUIRE(scene.Hear(
        R"({"type":"assistant","message":{"id":"m1","role":"assistant","content":[{"type":"text","text":"Done"}]}})"));
    REQUIRE(scene.Hear(R"({"type":"result","subtype":"success","result":"Done"})"));
    CHECK(scene.chat.Turns()[0].state == AgentChatTurnState::Completed);
}

TEST(AgentChatClaude_BypassNeedsNewProgram) {
    ChatScene scene(false);
    REQUIRE(Start(scene, "hi"));
    CHECK(!scene.bypassed);
    // 일하는 중에는 바꿀 수 없다.
    CHECK(!scene.chat.Choose(AgentChatMode::Option, AgentChatMode::Bypass));
    REQUIRE(scene.FinishTurn());
    REQUIRE(scene.chat.Choose(AgentChatMode::Option, AgentChatMode::Bypass));
    CHECK(!scene.link.running);
    // 저장할 선택에는 넣지 않는다.
    Array<editor::AgentChatPick> picks(scene.allocator);
    REQUIRE(scene.chat.CopyPicks(picks));
    CHECK(picks.IsEmpty());
    REQUIRE(scene.Send("go"));
    CHECK(scene.bypassed && scene.resumed.View() == "c1");
}

} // namespace agent_chat_claude_tests_file
