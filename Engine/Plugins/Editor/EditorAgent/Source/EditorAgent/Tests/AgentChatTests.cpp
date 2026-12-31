#include "../Private/AgentChatFilePolicy.h"
#include "../Private/AgentChatMarkdown.h"
#include "../Private/AgentChatMode.h"
#include "AgentChatScene.h"

#include <Base/InitializerList.h>

using namespace rocks;

// 규격과 상관없는 대화의 규칙을 시험한다: 기다리는 말, 문맥, 바뀐 것, 에디터의 물음, 되살리기.
namespace agent_chat_tests_file {

using agent_chat_test::ChatScene;
using agent_chat_test::FakeTime;
using editor::AgentChatAnswerRole;
using editor::AgentChatAttachment;
using editor::AgentChatEntry;
using editor::AgentChatEntryKind;
using editor::AgentChatFault;
using editor::AgentChatGate;
using editor::AgentChatMode;
using editor::AgentChatProblem;
using editor::AgentChatRequest;
using editor::AgentChatToolState;
using editor::AgentChatTurn;
using editor::AgentChatTurnState;

namespace {

// 기록하라고 온 항목의 번호를 모은다.
struct Journal final : editor::AgentChatJournal {
    void OnEntry(const editor::AgentChat&, const AgentChatEntry& entry) noexcept override {
        ++entries;
        last = entry.number;
    }

    void OnTurn(const editor::AgentChat&, const AgentChatTurn&) noexcept override {
        ++turns;
    }

    void OnWaiting(const editor::AgentChat&) noexcept override {
    }

    void OnInfo(const editor::AgentChat&) noexcept override {
        ++infos;
    }

    usize entries = 0;
    usize turns = 0;
    usize infos = 0;
    uint64 last = 0;
};

struct Reply {
    void Take(AgentChatAnswerRole given, StringView) noexcept {
        ++count;
        role = given;
    }

    usize count = 0;
    AgentChatAnswerRole role = AgentChatAnswerRole::Other;
};

AgentChatRequest LevelRequest(Allocator& allocator, StringView tool) noexcept {
    AgentChatRequest request(allocator);
    request.kind = editor::AgentChatRequestKind::Level;
    CHECK(request.tool.TryAssign(tool));
    for (const AgentChatAnswerRole role :
         {AgentChatAnswerRole::AllowOnce, AgentChatAnswerRole::AllowInChat,
          AgentChatAnswerRole::Reject}) {
        editor::AgentChatAnswer answer(allocator);
        answer.role = role;
        CHECK(request.answers.TryPushBack(Move(answer)));
    }

    return request;
}

// 레벨 도구 하나를 부른 것처럼 한다.
bool CallLevelTool(ChatScene& scene, StringView id, StringView name) noexcept {
    StringBuilder<256> line(scene.allocator);
    line.Append(R"({"type":"assistant","message":{"content":[{"type":"tool_use","id":")")
        .Append(id)
        .Append(R"(","name":"mcp__rocks__)")
        .Append(name)
        .Append(R"(","input":{}}]}})");
    return line.Status() && scene.Hear(line.View());
}

} // namespace

TEST(AgentChat_KeepsWaitingMessages) {
    ChatScene scene(false);
    REQUIRE(scene.Send("one"));
    REQUIRE(scene.Ready());
    REQUIRE(scene.Send("two"));
    REQUIRE(scene.Send("three"));
    REQUIRE(scene.chat.Waiting().Size() == 2);
    CHECK(!scene.link.sent.View().Contains("two"));
    CHECK(!scene.chat.SendWaiting());

    // 고쳐 쓰려고 뺀 것은 가지 않는다.
    editor::AgentChatWaiting taken(scene.allocator);
    REQUIRE(scene.chat.TakeWaiting(scene.chat.Waiting()[0].number, taken));
    CHECK(taken.text.View() == "two");
    CHECK(!scene.chat.TakeWaiting(taken.number, taken));
    REQUIRE(scene.FinishTurn());
    CHECK(scene.chat.Waiting().Size() == 1);
    scene.link.sent.Clear();
    REQUIRE(scene.chat.SendWaiting());
    CHECK(scene.link.TookSent("\"text\":\"three\""));
    CHECK(scene.chat.Waiting().IsEmpty() && scene.chat.Turns().Size() == 2);
}

TEST(AgentChat_SendsContextApart) {
    ChatScene scene(false);
    scene.chat.Note("The user undid the last change");
    Array<AgentChatAttachment> attached(scene.allocator);
    AgentChatAttachment actor(scene.allocator);
    REQUIRE(actor.detail.TryAssign("selected #12 Lamp:PointLightActor"));
    REQUIRE(attached.TryPushBack(Move(actor)));
    AgentChatAttachment file(scene.allocator);
    file.kind = editor::AgentChatAttachmentKind::File;
    REQUIRE(file.name.TryAssign("notes.txt"));
    REQUIRE(file.content.TryAssign("wide door"));
    REQUIRE(attached.TryPushBack(Move(file)));
    REQUIRE(scene.chat.Send("brighter", Move(attached)));
    REQUIRE(scene.Ready());
    CHECK(scene.link.sent.View().Contains(
        R"(<context>\nThe user undid the last change\nselected #12 Lamp:PointLightActor\n</context>)"));
    CHECK(scene.link.sent.View().Contains("wide door"));
    CHECK(scene.link.TookSent(R"({"type":"text","text":"brighter"}])"));
    CHECK(scene.chat.Entries()[0].text.View() == "brighter");
    // 한 번 보낸 문맥은 다시 보내지 않는다.
    REQUIRE(scene.FinishTurn());
    scene.link.sent.Clear();
    REQUIRE(scene.Send("more"));
    CHECK(!scene.link.sent.View().Contains("<context>"));
}

TEST(AgentChat_TellsWhyItCannotStart) {
    ChatScene scene(true);
    REQUIRE(scene.Send("hello"));
    REQUIRE(scene.link.End("command not found: gemini"));
    scene.chat.Update();
    CHECK(scene.Last().fault == AgentChatFault::NotStarted);
    CHECK(!scene.chat.IsWorking());

    scene.problem = AgentChatProblem::NotAllowed;
    const usize shown = scene.chat.Entries().Size();
    CHECK(!scene.Send("hello"));
    CHECK(scene.chat.Problem() == AgentChatProblem::NotAllowed);
    CHECK(scene.chat.ProgramShown() == "/bin/agent");
    CHECK(scene.chat.Entries().Size() == shown);
    scene.chat.ClearProblem();
    CHECK(scene.chat.Problem() == AgentChatProblem::None);
}

TEST(AgentChat_CollectsLevelEdits) {
    ChatScene scene(false);
    editor::AgentLevelEditRecord stray(scene.allocator);
    stray.transaction = 3;
    // 차례 밖의 편집은 이 대화의 것이 아니다.
    scene.chat.AddLevelEdit(Move(stray));
    REQUIRE(scene.Send("move it"));
    REQUIRE(scene.Ready());
    for (const uint64 transaction : {uint64{5}, uint64{0}, uint64{8}}) {
        editor::AgentLevelEditRecord edit(scene.allocator);
        edit.transaction = transaction;
        edit.world = 2;
        scene.chat.AddLevelEdit(Move(edit));
    }

    Array<uint64> done(scene.allocator);
    REQUIRE(scene.chat.CopyLevelTransactions(2, done));
    REQUIRE(done.Size() == 2);
    CHECK(done[0] == 5 && done[1] == 8);
    REQUIRE(scene.FinishTurn());
    REQUIRE(scene.Last().kind == AgentChatEntryKind::Changes);
    CHECK(scene.Last().edits.Size() == 2);
    done.Clear();
    REQUIRE(scene.chat.CopyLevelTransactions(1, done));
    CHECK(done.IsEmpty());

    const uint32 before = scene.Last().revision;
    scene.chat.SetReverted(scene.Last().number, true);
    CHECK(scene.Last().reverted && scene.Last().revision > before);
}

TEST(AgentChat_AsksForTheEditor) {
    ChatScene scene(false);
    REQUIRE(scene.Send("move it"));
    REQUIRE(scene.Ready());
    REQUIRE(CallLevelTool(scene, "t1", "edit"));
    Reply reply;
    const auto ask = [&]() noexcept {
        return scene.chat.Ask(LevelRequest(scene.allocator, "t1"),
                              editor::AgentChat::Answered::CreateRaw(&reply, &Reply::Take));
    };
    const uint64 first = ask();
    REQUIRE(first != 0);
    CHECK(scene.Last().tool->state == AgentChatToolState::Waiting);
    scene.link.sent.Clear();
    scene.chat.Answer(first, 0, {});
    CHECK(reply.count == 1 && reply.role == AgentChatAnswerRole::AllowOnce);
    // 에디터가 물은 것이라 프로그램에는 답하지 않는다.
    CHECK(scene.link.sent.IsEmpty());
    scene.chat.Answer(first, 0, {});
    CHECK(reply.count == 1);

    // 거두면 답이 오지 않고, 멈추면 거절로 온다.
    const uint64 second = ask();
    scene.chat.Withdraw(second);
    CHECK(scene.chat.Requests().IsEmpty() && reply.count == 1);
    REQUIRE(ask() != 0);
    scene.chat.Stop();
    CHECK(reply.count == 2 && reply.role == AgentChatAnswerRole::Reject);
}

TEST(AgentChat_ShowsToolPictures) {
    ChatScene scene(false);
    REQUIRE(scene.Send("look"));
    REQUIRE(scene.Ready());
    REQUIRE(CallLevelTool(scene, "a", "view"));
    REQUIRE(CallLevelTool(scene, "b", "state"));
    REQUIRE(CallLevelTool(scene, "c", "view"));
    const uint8 bytes[] = {1, 2};
    const Span<const uint8> png(bytes, 2);
    // ID를 알면 그 줄, 모르면 아직 그림이 없는 첫 view다.
    scene.chat.AddToolPicture("c", png);
    scene.chat.AddToolPicture({}, png);
    scene.chat.AddToolPicture({}, png);
    scene.chat.AddToolPicture("none", png);
    CHECK(scene.chat.Entries()[1].attachments.Size() == 1);
    CHECK(scene.chat.Entries()[2].attachments.IsEmpty());
    CHECK(scene.chat.Entries()[3].attachments.Size() == 1);
}

TEST(AgentChat_RecordsFinishedEntriesOnce) {
    ChatScene scene(false);
    Journal journal;
    scene.chat.SetJournal(&journal);
    REQUIRE(scene.Send("hi"));
    CHECK(journal.entries == 1 && journal.turns == 1);
    REQUIRE(scene.Ready());
    REQUIRE(CallLevelTool(scene, "t", "state"));
    // 도는 도구는 끝난 뒤에 적는다.
    CHECK(journal.entries == 1);
    REQUIRE(
        scene.Hear(R"({"type":"assistant","message":{"content":[{"type":"text","text":"ok"}]}})"));
    CHECK(journal.entries == 2);
    REQUIRE(scene.FinishTurn());
    CHECK(journal.entries == 3 && journal.turns == 2);
    CHECK(scene.chat.Entries()[1].tool->state == AgentChatToolState::Unknown);
    scene.chat.Rename("Mine");
    CHECK(journal.infos >= 2);
    // 사용자가 지은 이름은 남는다.
    REQUIRE(scene.ReplyToClaude(R"({"title":"Theirs"})"));
    CHECK(scene.chat.Title() == "Mine");
    scene.chat.Rename({});
    CHECK(scene.chat.Title() == "hi" && !scene.chat.IsTitleByUser());
}

// 긴 첫 줄은 잘렸다는 것이 보이게 말줄임표로 끝난다.
TEST(AgentChat_ShortensALongTitle) {
    ChatScene scene(false);
    REQUIRE(scene.Send("  Put a warm lamp above every wooden crate in the hall\nand save"));
    CHECK(scene.chat.Title() == "Put a warm lamp above every wooden crate…");
    ChatScene exact(false);
    REQUIRE(exact.Send("Put a warm lamp above every wooden crate"));
    CHECK(exact.chat.Title() == "Put a warm lamp above every wooden crate");
}

TEST(AgentChat_RestoresWhereItStopped) {
    ChatScene scene(false);
    Array<AgentChatTurn> turns(scene.allocator);
    AgentChatTurn turn;
    turn.number = 4;
    REQUIRE(turns.TryPushBack(turn));
    Array<AgentChatEntry> entries(scene.allocator);
    AgentChatEntry said(scene.allocator);
    said.number = 9;
    said.turn = 4;
    REQUIRE(entries.TryPushBack(Move(said)));
    scene.chat.Restore(Move(turns), Move(entries), "c7", "Old", true);
    CHECK(scene.chat.Turns()[0].state == AgentChatTurnState::Interrupted);
    CHECK(!scene.chat.IsWorking());
    REQUIRE(scene.Send("go on"));
    CHECK(scene.resumed.View() == "c7");
    // 번호는 이어진다.
    CHECK(scene.Last().number > 9);

    // 이을 대화가 없어 바로 끝나면 새 대화로 같은 말을 다시 한다.
    REQUIRE(scene.link.End("No conversation found"));
    scene.chat.Update();
    CHECK(scene.Last().fault == AgentChatFault::Forgot);
    CHECK(scene.link.starts == 2 && scene.resumed.IsEmpty());
    REQUIRE(scene.Ready());
    CHECK(scene.link.TookSent("go on"));

    // 에이전트를 바꾸면 보이던 글만 남는다.
    const usize shown = scene.chat.Entries().Size();
    scene.chat.ForgetSession();
    CHECK(scene.chat.Session().IsEmpty() && scene.chat.Options().IsEmpty());
    CHECK(scene.chat.Entries().Size() == shown && !scene.link.running);
}

TEST(AgentChat_ShowsWhatWasChosenBefore) {
    ChatScene scene(false);
    REQUIRE(scene.chat.Choose("model", "small"));
    Array<editor::AgentChatOption> known(scene.allocator);
    REQUIRE(editor::AddAgentChatModes(AgentChatMode::Level, true, known));
    REQUIRE(scene.chat.Choose(AgentChatMode::Option, AgentChatMode::Manual));
    scene.chat.SetOptions(Move(known));
    CHECK(scene.chat.Gate() == AgentChatGate::Ask);
    Array<editor::AgentChatPick> picks(scene.allocator);
    REQUIRE(scene.chat.CopyPicks(picks));
    CHECK(picks.Size() == 2);

    // 모델을 먼저 전하고 모두 받아들인 뒤에 말한다.
    REQUIRE(scene.Send("hi"));
    scene.link.sent.Clear();
    REQUIRE(scene.Ready());
    CHECK(scene.link.sent.View().Contains(R"("subtype":"set_model","model":"small")"));
    CHECK(!scene.link.sent.View().Contains("set_permission_mode"));
    REQUIRE(scene.ReplyToClaude("{}"));
    REQUIRE(scene.ReplyToClaude(R"({"applied":{"model":"small-1"}})"));
    CHECK(scene.link.sent.View().Contains("set_permission_mode"));
    CHECK(!scene.link.sent.View().Contains("\"text\":\"hi\""));
    REQUIRE(scene.ReplyToClaude("{}"));
    REQUIRE(scene.ReplyToClaude(R"({"applied":{"model":"small-1"}})"));
    CHECK(scene.link.TookSent("\"text\":\"hi\""));
    CHECK(scene.chat.Option("model")->current.View() == "small");
    // 이 모델은 노력을 고를 수 없고 Auto를 모른다.
    CHECK(scene.chat.Option("effort") == nullptr);
    CHECK(scene.chat.Option(AgentChatMode::Option)->choices.Size() == 5);
}

TEST(AgentChat_NoticesSilence) {
    ChatScene scene(false);
    CHECK(scene.chat.SilentFor() == 0);
    REQUIRE(scene.Send("hi"));
    FakeTime::Now() += 40'000;
    CHECK(scene.chat.SilentFor() == 40'000);
    // 더 기다리겠다고 하면 다시 센다. 에이전트에는 아무것도 보내지 않는다.
    scene.link.sent.Clear();
    scene.chat.KeepWaiting();
    CHECK(scene.chat.SilentFor() == 0 && scene.link.sent.IsEmpty() && scene.chat.IsWorking());
    FakeTime::Now() += 5'000;
    CHECK(scene.chat.SilentFor() == 5'000);
    REQUIRE(scene.Hear("{}"));
    CHECK(scene.chat.SilentFor() == 0);
}

TEST(AgentChat_WritesMarkdown) {
    ChatScene scene(false);
    REQUIRE(scene.Send("hi"));
    REQUIRE(scene.Ready());
    REQUIRE(
        scene.Hear(R"({"type":"assistant","message":{"content":[{"type":"text","text":"One"}]}})"));
    REQUIRE(CallLevelTool(scene, "t", "state"));
    REQUIRE(
        scene.Hear(R"({"type":"assistant","message":{"content":[{"type":"text","text":"Two"}]}})"));
    REQUIRE(scene.FinishTurn());
    StringBuilder<256> text(scene.allocator);
    editor::WriteAgentChatAnswer(scene.chat, scene.chat.Turns()[0].number, text);
    CHECK(text.View() == "One\n\nTwo");
    text.Clear();
    editor::WriteAgentChatMarkdown(scene.chat, "Claude Code", text);
    CHECK(text.View().Contains("Claude Code") && text.View().Contains("hi"));
    CHECK(text.View().Contains("Two"));
}

TEST(AgentChatFilePolicy_OnlyProjectText) {
    const auto may = [](StringView path) noexcept {
        return editor::AgentChatMayEditFile(path, "C:\\Game");
    };
    CHECK(may("C:\\Game\\Scripts\\Door.spark") && may("c:/game/notes.md"));
    CHECK(!may("C:\\Game2\\a.txt") && !may("a.txt") && !may("C:\\Game"));
    CHECK(!may("C:\\Game\\..\\a.txt") && !may("C:\\Game\\.git\\config.txt"));
    CHECK(!may("C:\\Game\\.mcp.json") && !may("C:\\Game\\Saved\\a.txt"));
    CHECK(!may("C:\\Game\\saved \\a.txt") && !may("C:\\Game\\SAVED\\a.txt"));
    CHECK(!may("C:\\Game\\Config\\a.json5") && !may("C:\\Game\\Main.rasset"));
    CHECK(!may("C:\\Game\\a.txt:hidden.txt") && !may("C:\\Game\\\\a.txt"));
}

} // namespace agent_chat_tests_file
