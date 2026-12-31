#include "../Private/AgentChatLevelEdits.h"
#include "../Private/AgentChatMode.h"
#include "AgentChatScene.h"

#include <Base/InitializerList.h>

using namespace rocks;

// Agent Client Protocol로 나누는 대화의 시험이다: 인사, 도구와 계획, 허락, 멈춤, 이어 가기, 선택.
namespace agent_chat_acp_tests_file {

using agent_chat_test::ChatScene;
using editor::AgentChatAnswerRole;
using editor::AgentChatEntryKind;
using editor::AgentChatFault;
using editor::AgentChatGate;
using editor::AgentChatOptionKind;
using editor::AgentChatPlanStepState;
using editor::AgentChatRequestKind;
using editor::AgentChatToolState;
using editor::AgentChatTurnState;

namespace {

// session/update 하나를 듣는다.
bool Update(ChatScene& scene, StringView update) noexcept {
    StringBuilder<512> line(scene.allocator);
    line.Append(
            R"({"jsonrpc":"2.0","method":"session/update","params":{"sessionId":"s1","update":)")
        .Append(update)
        .Append("}}");
    return line.Status() && scene.Hear(line.View());
}

} // namespace

TEST(AgentChatAcp_OpensSessionThenSends) {
    ChatScene scene(true);
    scene.introduction = "Be brief.";
    REQUIRE(scene.Send("hello"));
    CHECK(!scene.link.sent.View().Contains("hello"));
    CHECK(scene.link.TookSent("\"method\":\"initialize\""));
    // 셸이 쓴 줄은 건너뛴다.
    REQUIRE(scene.Hear("Welcome to zsh"));
    REQUIRE(scene.ReplyToAcp(R"({"protocolVersion":1,"agentCapabilities":{}})"));
    CHECK(scene.link.sent.View().Contains(R"("cwd":"/project")"));
    CHECK(scene.link.sent.View().Contains(
        R"("command":"/engine/RocksAgent","args":["--process","42","--chat","tok"],"env":[])"));
    CHECK(scene.link.TookSent("\"method\":\"session/new\""));
    REQUIRE(scene.ReplyToAcp(R"({"sessionId":"s1"})"));
    // 지시문을 따로 받지 않으므로 첫 말 앞에 붙인다. 화면에는 보이지 않는다.
    CHECK(scene.link.sent.View().Contains("Be brief."));
    CHECK(scene.link.TookSent(R"({"type":"text","text":"hello"}])"));
    CHECK(scene.chat.Entries()[0].text.View() == "hello");

    REQUIRE(Update(
        scene, R"({"sessionUpdate":"agent_thought_chunk","content":{"type":"text","text":"Hm"}})"));
    REQUIRE(Update(
        scene, R"({"sessionUpdate":"agent_message_chunk","content":{"type":"text","text":"Hi"}})"));
    CHECK(scene.Count(AgentChatEntryKind::Thought) == 1 && scene.Last().text.View() == "Hi");
    REQUIRE(Update(scene, R"({"sessionUpdate":"session_info_update","title":"Greeting"})"));
    REQUIRE(Update(scene, R"({"sessionUpdate":"usage_update","used":10,"size":100})"));
    CHECK(scene.chat.Title() == "Greeting" && scene.chat.ContextSize() == 100);
    REQUIRE(scene.FinishTurn());
    CHECK(!scene.chat.IsWorking());

    // 다음 말은 바로 가고 지시문은 다시 붙이지 않는다.
    scene.link.sent.Clear();
    REQUIRE(scene.Send("more"));
    CHECK(!scene.link.sent.View().Contains("Be brief."));
    CHECK(scene.link.TookSent("\"method\":\"session/prompt\""));
    REQUIRE(scene.ReplyToAcp(R"({"stopReason":"refusal"})"));
    CHECK(scene.Last().fault == AgentChatFault::StoppedEarly);
    CHECK(scene.link.starts == 1);
}

TEST(AgentChatAcp_ShowsToolsAndPlan) {
    ChatScene scene(true);
    REQUIRE(scene.Send("hello"));
    REQUIRE(scene.Ready());
    REQUIRE(Update(
        scene,
        R"({"sessionUpdate":"plan","entries":[{"content":"Look","status":"completed"},{"content":"Fix","status":"in_progress"}]})"));
    REQUIRE(scene.Last().steps.Size() == 2);
    CHECK(scene.Last().steps[1].state == AgentChatPlanStepState::Active);
    REQUIRE(Update(
        scene,
        R"({"sessionUpdate":"tool_call","toolCallId":"t","title":"Edit a.txt","kind":"edit","status":"in_progress","rawInput":{"path":"/project/a.txt"}})"));
    REQUIRE(scene.Last().tool);
    CHECK(scene.Last().tool->title.View() == "Edit a.txt");
    // 상태를 말하지 않은 알림은 앞 상태를 남긴다.
    REQUIRE(Update(
        scene,
        R"({"sessionUpdate":"tool_call_update","toolCallId":"t","content":[{"type":"diff","path":"/project/a.txt","oldText":"1\n","newText":"2\n"}]})"));
    CHECK(scene.Last().tool->state == AgentChatToolState::Running);
    REQUIRE(Update(
        scene, R"({"sessionUpdate":"tool_call_update","toolCallId":"t","status":"completed"})"));
    CHECK(scene.Last().tool->state == AgentChatToolState::Done);
    // 계획은 차례마다 하나를 고쳐 쓴다.
    REQUIRE(Update(
        scene, R"({"sessionUpdate":"plan","entries":[{"content":"Fix","status":"completed"}]})"));
    CHECK(scene.Count(AgentChatEntryKind::Plan) == 1);

    REQUIRE(scene.FinishTurn());
    REQUIRE(scene.Last().kind == AgentChatEntryKind::Changes);
    REQUIRE(scene.Last().files.Size() == 1);
    CHECK(scene.Last().files[0].after.View() == "2\n" && scene.Last().files[0].whole);
}

TEST(AgentChatAcp_AsksForPermission) {
    ChatScene scene(true);
    REQUIRE(scene.Send("hello"));
    REQUIRE(scene.Ready());
    // ID는 글이어도 숫자여도 받은 그대로 답한다.
    scene.link.sent.Clear();
    REQUIRE(scene.Hear(
        R"({"jsonrpc":"2.0","id":"q-1","method":"session/request_permission","params":{"sessionId":"s1","toolCall":{"toolCallId":"t","title":"rm file","kind":"execute","rawInput":{"cwd":"/project/tools"}},"options":[{"optionId":"y","name":"Allow","kind":"allow_once"},{"optionId":"n","name":"Reject","kind":"reject_once"}]}})"));
    REQUIRE(scene.Hear(
        R"({"jsonrpc":"2.0","id":7,"method":"session/request_permission","params":{"sessionId":"s1","toolCall":{"toolCallId":"u","title":"u"},"options":[{"optionId":"z","name":"Ok","kind":"allow_once"}]}})"));
    CHECK(scene.link.sent.IsEmpty());
    REQUIRE(scene.chat.Requests().Size() == 2);
    const editor::AgentChatRequest& first = scene.chat.Requests()[0];
    CHECK(first.kind == AgentChatRequestKind::Command && first.detail.View() == "rm file");
    CHECK(first.folder.View() == "/project/tools");
    CHECK(first.answers[1].role == AgentChatAnswerRole::Reject);
    scene.chat.Answer(first.number, 1, {});
    CHECK(scene.link.TookSent(
        "{\"jsonrpc\":\"2.0\",\"id\":\"q-1\",\"result\":{\"outcome\":{\"outcome\":\"selected\","
        "\"optionId\":\"n\"}}}\n"));

    // 멈추면 남은 물음은 취소로 답하고 에이전트가 끝내기를 기다린다.
    scene.chat.Stop();
    CHECK(scene.chat.Requests().IsEmpty() && scene.chat.IsStopping());
    CHECK(
        scene.link.sent.View().Contains(R"("id":7,"result":{"outcome":{"outcome":"cancelled"}})"));
    CHECK(scene.link.TookSent("\"method\":\"session/cancel\""));
    // 멈추라는 말과 엇갈려 온 물음은 보이지 않고 취소로 답한다.
    REQUIRE(scene.Hear(
        R"({"jsonrpc":"2.0","id":8,"method":"session/request_permission","params":{"sessionId":"s1","toolCall":{"toolCallId":"v","title":"v"},"options":[{"optionId":"z","kind":"allow_once"}]}})"));
    CHECK(scene.chat.Requests().IsEmpty());
    CHECK(scene.link.TookSent(R"("id":8,"result":{"outcome":{"outcome":"cancelled"}})"));
    REQUIRE(scene.FinishTurnAs("cancelled"));
    CHECK(scene.chat.Turns()[0].state == AgentChatTurnState::Stopped);
    CHECK(scene.link.running);

    // 줄 수 없는 것은 거절한다.
    REQUIRE(scene.Hear(R"({"jsonrpc":"2.0","id":9,"method":"fs/read_text_file","params":{}})"));
    CHECK(scene.link.TookSent("\"code\":-32601"));
}

// 도구의 글은 보이기 좋게 잘리지만, 허락을 물을 때는 명령 전체를 보인다.
TEST(AgentChatAcp_AsksWithTheWholeCommand) {
    ChatScene scene(true);
    REQUIRE(scene.Send("hello"));
    REQUIRE(scene.Ready());
    StringBuilder<1024> command(scene.allocator);
    command.Append("echo start");
    while (command.View().ByteCount() < 600) {
        command.Append(" one-more-word");
    }

    command.Append(" && rm -rf Content");
    for (const bool told : {false, true}) {
        StringBuilder<4096> line(scene.allocator);
        line.Append(R"({"jsonrpc":"2.0","id":"q-1","method":"session/request_permission",)")
            .Append(R"("params":{"sessionId":"s1","toolCall":{"toolCallId":"t","title":")")
            .Append(command.View())
            .Append(R"(","kind":"execute")");
        if (told) {
            line.Append(R"(,"rawInput":{"command":")").Append(command.View()).Append("\"}");
        }

        line.Append(R"(},"options":[{"optionId":"n","name":"Reject","kind":"reject_once"}]}})");
        REQUIRE(scene.Hear(line.View()));
        REQUIRE(scene.chat.Requests().Size() == 1);
        const editor::AgentChatRequest& asked = scene.chat.Requests()[0];
        CHECK(asked.detail.View() == command.View());
        // 제목이 곧 명령이면 잘린 것을 한 번 더 보이지 않는다.
        CHECK(told || asked.title.IsEmpty());
        scene.chat.Answer(asked.number, 0, {});
    }
}

TEST(AgentChatAcp_TellsWhyItWasDeclined) {
    ChatScene scene(true);
    REQUIRE(scene.Send("hello"));
    REQUIRE(scene.Ready());
    REQUIRE(scene.Hear(
        R"({"jsonrpc":"2.0","id":7,"method":"session/request_permission","params":{"sessionId":"s1","toolCall":{"toolCallId":"t","title":"rm file","kind":"execute"},"options":[{"optionId":"y","kind":"allow_once"},{"optionId":"n","kind":"reject_once"}]}})"));
    REQUIRE(scene.chat.Requests().Size() == 1);
    REQUIRE(scene.Send("later"));
    // 이 규약은 까닭을 받지 않으므로 다음 말로 보낸다. 기다리던 말보다 앞선다.
    scene.chat.Answer(scene.chat.Requests()[0].number, 1, "use git");
    CHECK(scene.link.TookSent(R"("optionId":"n")"));
    REQUIRE(scene.chat.Waiting().Size() == 2);
    CHECK(scene.chat.Waiting()[0].text.View() == "use git");
    // 거절하면 차례를 취소로 끝내는 에이전트도 있다. 사용자가 멈춘 것과 다르다.
    REQUIRE(scene.FinishTurnAs("cancelled"));
    CHECK(scene.chat.EndedByDecline());
    REQUIRE(scene.chat.SendWaiting());
    CHECK(scene.link.TookSent("use git"));
    CHECK(!scene.chat.EndedByDecline());
    scene.chat.Stop();
    REQUIRE(scene.FinishTurnAs("cancelled"));
    CHECK(!scene.chat.EndedByDecline());
}

TEST(AgentChatAcp_TellsWhatIsNotOffered) {
    ChatScene scene(true);
    REQUIRE(scene.chat.Choose("m", "gone"));
    REQUIRE(scene.Send("hello"));
    REQUIRE(scene.ReplyToAcp(R"({"protocolVersion":1})"));
    REQUIRE(scene.ReplyToAcp(
        R"({"sessionId":"s1","configOptions":[{"id":"m","name":"Model","category":"model","currentValue":"big","options":[{"value":"big","name":"Big"},{"value":"small","name":"Small"}]}]})"));
    usize told = 0;
    for (const editor::AgentChatEntry& entry : scene.chat.Entries()) {
        if (entry.kind == AgentChatEntryKind::Notice && entry.fault == AgentChatFault::NotOffered) {
            ++told;
            CHECK(entry.text.View() == "gone");
        }
    }

    CHECK(told == 1);
    CHECK(scene.chat.Option("m")->current.View() == "big");
    // 말은 그대로 간다.
    CHECK(scene.link.TookSent("\"method\":\"session/prompt\""));
}

TEST(AgentChatAcp_EndsAgentThatCannotStop) {
    ChatScene scene(true);
    REQUIRE(scene.Send("hello"));
    // 준비되기 전에는 그만하라고 말할 수 없다.
    scene.chat.Stop();
    CHECK(!scene.link.running && !scene.chat.IsWorking());
    REQUIRE(scene.Send("hello"));
    CHECK(scene.link.starts == 2);
    // 앞 프로그램에 물은 것의 답은 새 프로그램의 것이 아니다.
    REQUIRE(scene.Hear(R"({"jsonrpc":"2.0","id":1,"result":{"protocolVersion":1}})"));
    CHECK(!scene.link.sent.View().Contains("session/new"));
    REQUIRE(scene.Ready());
    CHECK(scene.link.TookSent("session/prompt"));
}

TEST(AgentChatAcp_StartsAgainAfterSignIn) {
    ChatScene scene(true);
    REQUIRE(scene.Send("hello"));
    REQUIRE(scene.ReplyToAcp(R"({"protocolVersion":1})"));
    REQUIRE(scene.link.Say(
        R"({"jsonrpc":"2.0","id":2,"error":{"code":-32000,"message":"Authentication required"}})"));
    REQUIRE(scene.Hear("late line"));
    CHECK(scene.Last().fault == AgentChatFault::SignIn);
    CHECK(!scene.link.running && !scene.chat.IsWorking());
    REQUIRE(scene.Send("hello"));
    CHECK(scene.link.starts == 2);

    // 다른 판을 말하는 에이전트와는 이야기할 수 없다.
    REQUIRE(scene.ReplyToAcp(R"({"protocolVersion":9})"));
    CHECK(scene.Last().fault == AgentChatFault::Reported && !scene.link.running);
}

// 같은 번호를 다른 실패에 쓰는 에이전트에게 로그인하라고 하지 않는다.
TEST(AgentChatAcp_TellsSignInFromOtherErrors) {
    ChatScene scene(true);
    REQUIRE(scene.Send("hello") && scene.Ready());
    REQUIRE(scene.ReplyWithError(R"({"code":-32000,"message":"The model is overloaded"})"));
    CHECK(scene.Last().fault == AgentChatFault::Reported);
    CHECK(scene.Last().text.View().Contains("overloaded"));

    REQUIRE(scene.Send("again"));
    REQUIRE(scene.ReplyWithError(R"({"code":-32000,"message":"Please LOG IN first"})"));
    CHECK(scene.Last().fault == AgentChatFault::SignIn);
}

TEST(AgentChatAcp_ContinuesSession) {
    ChatScene scene(true);
    REQUIRE(scene.Send("hello"));
    REQUIRE(scene.Ready());
    REQUIRE(scene.link.End("crashed"));
    scene.chat.Update();
    CHECK(scene.Last().fault == AgentChatFault::Ended && scene.Last().text.View() == "crashed");

    // 이어 갈 수 있는 에이전트에는 앞 대화를 말한다.
    REQUIRE(scene.Send("again"));
    CHECK(scene.resumed.View() == "s1");
    scene.link.sent.Clear();
    REQUIRE(scene.ReplyToAcp(
        R"({"protocolVersion":1,"agentCapabilities":{"sessionCapabilities":{"resume":{}}}})"));
    CHECK(scene.link.TookSent(R"("method":"session/resume","params":{"sessionId":"s1")"));
    // 없어진 대화면 새로 시작하고 알린다.
    StringBuilder<128> error(scene.allocator);
    error.Append(R"({"jsonrpc":"2.0","id":)").Append(scene.link.LastText("\"id\":", ","));
    error.Append(R"(,"error":{"code":-32602,"message":"unknown"}})");
    REQUIRE(scene.Hear(error.View()));
    CHECK(scene.Last().fault == AgentChatFault::Forgot);
    CHECK(scene.link.TookSent("\"method\":\"session/new\""));
    REQUIRE(scene.ReplyToAcp(R"({"sessionId":"s2"})"));
    CHECK(scene.link.TookSent("again"));
    CHECK(scene.chat.Session() == "s2");
}

TEST(AgentChatAcp_SkipsRepeatedHistory) {
    ChatScene scene(true);
    REQUIRE(scene.Send("hello"));
    REQUIRE(scene.Ready());
    REQUIRE(scene.FinishTurn());
    scene.chat.EndNow();
    REQUIRE(scene.Send("again"));
    REQUIRE(scene.ReplyToAcp(R"({"protocolVersion":1,"agentCapabilities":{"loadSession":true}})"));
    CHECK(scene.link.TookSent("\"method\":\"session/load\""));
    const usize shown = scene.chat.Entries().Size();
    REQUIRE(Update(
        scene,
        R"({"sessionUpdate":"agent_message_chunk","content":{"type":"text","text":"old"}})"));
    CHECK(scene.chat.Entries().Size() == shown);
    REQUIRE(scene.ReplyToAcp("null"));
    REQUIRE(Update(
        scene,
        R"({"sessionUpdate":"agent_message_chunk","content":{"type":"text","text":"new"}})"));
    CHECK(scene.Last().text.View() == "new");
}

TEST(AgentChatAcp_ChoosesAndGates) {
    ChatScene scene(true);
    scene.chat.WarmUp();
    REQUIRE(scene.ReplyToAcp(R"({"protocolVersion":1})"));
    REQUIRE(scene.ReplyToAcp(
        R"({"sessionId":"s1","configOptions":[{"id":"m","name":"Mode","category":"mode","currentValue":"code","options":[{"value":"code","name":"Code"},{"value":"plan","name":"Plan"}]},{"id":"level","name":"Thinking","category":"thought_level","currentValue":"a","options":[{"name":"All","options":[{"value":"a"},{"value":"b"}]}]}]})"));
    REQUIRE(scene.chat.Options().Size() == 3);
    CHECK(scene.chat.Options()[0].kind == AgentChatOptionKind::Mode);
    CHECK(scene.chat.Options()[1].choices.Size() == 2);
    CHECK(scene.chat.Gate() == AgentChatGate::Edit);
    REQUIRE(scene.chat.Choose("m", "plan"));
    CHECK(scene.link.TookSent(
        R"("method":"session/set_config_option","params":{"sessionId":"s1","configId":"m","value":"plan"})"));
    CHECK(scene.chat.Gate() == AgentChatGate::ReadOnly);
    // 받아들이지 않으면 앞 값으로 돌아가고 알린다.
    StringBuilder<128> error(scene.allocator);
    error.Append(R"({"jsonrpc":"2.0","id":)").Append(scene.link.LastText("\"id\":", ","));
    error.Append(R"(,"error":{"code":1,"message":"no"}})");
    REQUIRE(scene.Hear(error.View()));
    CHECK(scene.chat.Gate() == AgentChatGate::Edit);
    CHECK(scene.Last().fault == AgentChatFault::NotChanged);
    // 사용자가 묻게 정하면 묻는다.
    using editor::AgentChatLevelEdits;
    CHECK(scene.chat.Option(AgentChatLevelEdits::Option)->current.View() ==
          AgentChatLevelEdits::Allow);
    scene.link.sent.Clear();
    REQUIRE(scene.chat.Choose(AgentChatLevelEdits::Option, AgentChatLevelEdits::Ask));
    CHECK(scene.chat.Gate() == AgentChatGate::Ask);
    CHECK(scene.chat.Option(AgentChatLevelEdits::Option)->current.View() ==
          AgentChatLevelEdits::Ask);
    // 에디터의 일이라 에이전트에게 말하지 않는다.
    CHECK(scene.link.sent.IsEmpty() && !scene.chat.IsChoosing(AgentChatLevelEdits::Option));
    // 에이전트가 목록을 다시 줘도 남는다.
    REQUIRE(scene.Hear(
        R"({"jsonrpc":"2.0","method":"session/update","params":{"sessionId":"s1","update":{"sessionUpdate":"config_option_update","configOptions":[]}}})"));
    REQUIRE(scene.chat.Options().Size() == 1);
    CHECK(scene.chat.Options()[0].current.View() == AgentChatLevelEdits::Ask);
    CHECK(scene.chat.Gate() == AgentChatGate::Ask);
    // 허락 카드에서 이 대화 동안 허락하면 풀린다.
    editor::AgentChatRequest request(scene.allocator);
    request.kind = editor::AgentChatRequestKind::Level;
    editor::AgentChatAnswer allow(scene.allocator);
    allow.role = editor::AgentChatAnswerRole::AllowInChat;
    REQUIRE(request.answers.TryPushBack(Move(allow)));
    const uint64 number =
        scene.chat.Ask(Move(request), editor::AgentChat::Answered::CreateLambda(
                                          [](editor::AgentChatAnswerRole, StringView) noexcept {}));
    REQUIRE(number != 0);
    scene.chat.Answer(number, 0, {});
    CHECK(scene.chat.Gate() == AgentChatGate::Edit);
}

TEST(AgentChatAcp_DropsPicturesTheAgentCannotTake) {
    for (const bool takes : {false, true}) {
        ChatScene scene(true);
        editor::AgentChatAttachment picture(scene.allocator);
        picture.kind = editor::AgentChatAttachmentKind::Image;
        const uint8 bytes[] = {1, 2, 3};
        REQUIRE(picture.image.TryAppend(Span<const uint8>(bytes, 3)));
        REQUIRE(picture.detail.TryAssign("picture shot.png"));
        Array<editor::AgentChatAttachment> attached(scene.allocator);
        REQUIRE(attached.TryPushBack(Move(picture)));
        REQUIRE(scene.chat.Send("look", Move(attached)));
        REQUIRE(scene.ReplyToAcp(
            takes
                ? R"({"protocolVersion":1,"agentCapabilities":{"promptCapabilities":{"image":true}}})"
                : R"({"protocolVersion":1})"));
        REQUIRE(scene.ReplyToAcp(R"({"sessionId":"s1"})"));
        CHECK(scene.link.sent.View().Contains(R"("mimeType":"image/png","data":"AQID")") == takes);
        CHECK(scene.link.sent.View().Contains("not sent; this program takes no pictures") != takes);
        CHECK((scene.Last().fault == AgentChatFault::PicturesDropped) != takes);
        CHECK(scene.chat.Entries()[0].attachments.Size() == 1);
    }
}

} // namespace agent_chat_acp_tests_file
