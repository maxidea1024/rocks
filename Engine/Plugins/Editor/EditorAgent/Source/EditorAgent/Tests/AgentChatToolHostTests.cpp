#include <Base/Compiler.h>

// 도구 앞의 문의 시험이다(Docs/Design/EditorAgent/02-AssistantChat.ko.md 2.4절·2.7절): 모드마다의
// 거절과 물음, 미룬 부름의 실행과 취소, 대화의 편집과 undo, 레벨의 되돌리기.
#if ROCKS_WITH_EDITOR_DATA

#include <Base/InitializerList.h>
#include <EditorBackend/Tests/EditorLevelSessionTestSupport.h>

#include "../Private/AgentChatMode.h"
#include "../Private/AgentChatToolHost.h"
#include "AgentChatScene.h"
#include "AgentFakePainter.h"

#include <EditorBackend/Documents/EditDocument.h>
#include <EditorFramework/Shell/ShellTryoutState.h>

using namespace rocks;

namespace agent_chat_tool_host_tests_file {

using agent_chat_test::ChatScene;
using asset_test::AssetEnv;
using asset_test::FixedId;
using editor::AgentCallStatus;
using editor::AgentChangeState;
using editor::AgentChangeSummary;
using editor::AgentChat;
using editor::AgentChatEntryKind;
using editor::AgentChatMode;
using editor::AgentReversalBlock;
using editor_level_session_test::LevelScene;
using editor_level_session_test::MainLevelId;
using editor_level_session_test::OtherLevelId;

namespace {

constexpr uint64 ChatConnection = 1;
constexpr uint64 Outside = 9;
constexpr StringView Spawn =
    R"({"title":"Add lamp","ops":[{"op":"spawn","type":"Actor","label":"Lamp"}]})";

// 대화 하나와 그 연결을 아는 쪽이다.
struct OneChat final : editor::AgentChatConnections {
    bool Connect(uint64, StringView token) noexcept override {
        return token == "tok";
    }

    void Disconnect(uint64) noexcept override {
    }

    AgentChat* ChatOf(uint64 connection) noexcept override {
        return connection == ChatConnection ? chat : nullptr;
    }

    AgentChat* PlanningChat() noexcept override {
        return chat->IsWorking() && chat->Gate() == editor::AgentChatGate::ReadOnly ? chat
                                                                                    : nullptr;
    }

    AgentChat* chat = nullptr;
};

struct FakeTryout final : editor::ShellTryoutState {
    bool IsTryoutInProgress() const noexcept override {
        return running;
    }

    bool running = false;
};

struct Scene {
    explicit Scene(AssetEnv& env) noexcept
        : allocator(env.allocator), level(env), tools(env.allocator),
          host(env.allocator, tools, chats), out(env.allocator) {
        chats.chat = &talk.chat;
    }

    // 레벨을 열고 mode인 대화가 첫 차례에서 일하게 한다.
    bool Start(AssetEnv& env, StringView mode) noexcept {
        if (!level.Start(env) || !level.levels->Open(FixedId(MainLevelId))) {
            return false;
        }

        painter.user = editor::SceneViewCamera{.size = IntVec2(800, 400)};
        tools.SetEditor({.levels = level.levels.Get(),
                         .assets = &level.base.session,
                         .types = &env.types,
                         .tryout = &tryout,
                         .painter = &painter});
        Array<editor::AgentChatOption> options(allocator);
        if (!editor::AddAgentChatModes(mode, true, options)) {
            return false;
        }

        // 프로그램이 준비되기 전이라 보이는 모드가 바로 문이 된다.
        talk.chat.SetOptions(Move(options));
        return talk.Send("work") && Call("state", "{}") == AgentCallStatus::Done;
    }

    AgentCallStatus Call(StringView name, StringView arguments,
                         uint64 connection = ChatConnection) noexcept {
        out.Clear();
        JsonDocument json(allocator);
        CHECK(json.Parse(arguments).Succeeded());
        return host.Call({.connection = connection,
                          .ticket = ++ticket,
                          .name = name,
                          .arguments = json.Root(),
                          .toolUse = "t1"},
                         out);
    }

    usize ActorCount() noexcept {
        usize count = 0;
        level.levels->GetWorld()->ForEachActor([&](ObjectHandle) noexcept { ++count; });
        return count;
    }

    // 끝난 답 하나를 꺼낸다. 하나가 아니면 거짓이다.
    bool TakeOne(bool& failed, String& text) noexcept {
        const bool one = host.Finished().Size() == 1;
        if (one) {
            failed = host.Finished()[0].failed;
            CHECK(text.TryAssign(host.Finished()[0].text.View()));
        }

        host.ClearFinished();
        return one;
    }

    const editor::AgentChatRequest& Asked() noexcept {
        return talk.chat.Requests()[0];
    }

    Allocator& allocator;
    LevelScene level;
    ChatScene talk{false};
    OneChat chats;
    FakeTryout tryout;
    agent_view_test::FakePainter painter;
    editor::AgentTools tools;
    editor::AgentChatToolHost host;
    StringBuilder<4096> out;
    uint64 ticket = 0;
};

} // namespace

TEST(AgentChatToolHost_PlanOnlyReads) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env, AgentChatMode::Plan));
    const usize before = scene.ActorCount();
    CHECK(scene.Call("edit", Spawn) == AgentCallStatus::Failed);
    CHECK(scene.out.View().Contains("Plan mode is on"));
    CHECK(scene.Call("undo", "{}") == AgentCallStatus::Failed);
    CHECK(scene.Call("state", "{}") == AgentCallStatus::Done);
    CHECK(scene.Call("select", R"({"ids":[]})") == AgentCallStatus::Done);
    CHECK(scene.Call("nothing", "{}") == AgentCallStatus::UnknownTool);
    CHECK(scene.ActorCount() == before);

    // 그 대화의 에이전트가 따로 붙어도 사용자에게 묻는다. 대화의 모드를 바꿀 답은 없다.
    CHECK(scene.Call("edit", Spawn, Outside) == AgentCallStatus::Deferred);
    REQUIRE(scene.talk.chat.Requests().Size() == 1);
    CHECK(scene.Asked().answers.Size() == 2);
    CHECK(scene.ActorCount() == before);
}

TEST(AgentChatToolHost_AsksThenEdits) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env, AgentChatMode::Manual));
    const usize before = scene.ActorCount();
    REQUIRE(scene.Call("edit", Spawn) == AgentCallStatus::Deferred);
    REQUIRE(scene.talk.chat.Requests().Size() == 1);
    CHECK(scene.Asked().title.View().Contains("Add lamp"));
    CHECK(!scene.Asked().detail.IsEmpty() && scene.Asked().answers.Size() == 3);
    CHECK(!scene.host.NeedsUpdate());
    scene.host.Update(1);
    CHECK(scene.ActorCount() == before);

    scene.talk.chat.Answer(scene.Asked().number, 0, {});
    CHECK(scene.host.NeedsUpdate());
    scene.host.Update(2);
    bool failed = true;
    String text(env.allocator);
    REQUIRE(scene.TakeOne(failed, text));
    CHECK(!failed && text.View().Contains("created #"));
    CHECK(scene.ActorCount() == before + 1);

    // 거절하면 까닭이 간다.
    REQUIRE(scene.Call("edit", Spawn) == AgentCallStatus::Deferred);
    scene.talk.chat.Answer(scene.Asked().number, 2, "not there");
    REQUIRE(scene.TakeOne(failed, text));
    CHECK(failed && text.View().EndsWith("They said: not there"));

    // 에이전트가 거두면 카드도 사라지고 늦은 허락으로 실행하지 않는다.
    REQUIRE(scene.Call("edit", Spawn) == AgentCallStatus::Deferred);
    const uint64 number = scene.Asked().number;
    scene.host.Cancel(scene.ticket);
    CHECK(scene.talk.chat.Requests().IsEmpty());
    scene.talk.chat.Answer(number, 0, {});
    scene.host.Update(3);
    CHECK(scene.host.Finished().IsEmpty() && scene.ActorCount() == before + 1);

    // 기다리는 사이에 다른 레벨이 열리면 하지 않는다.
    REQUIRE(scene.Call("edit", Spawn) == AgentCallStatus::Deferred);
    scene.talk.chat.Answer(scene.Asked().number, 0, {});
    REQUIRE(scene.level.levels->Close(true) && scene.level.levels->Open(FixedId(OtherLevelId)));
    scene.host.Update(4);
    REQUIRE(scene.TakeOne(failed, text));
    CHECK(failed && text.View().Contains("Another level opened"));
}

TEST(AgentChatToolHost_StopClosesTheGate) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env, AgentChatMode::Manual));
    REQUIRE(scene.Call("edit", Spawn) == AgentCallStatus::Deferred);
    scene.talk.chat.Stop();
    bool failed = false;
    String text(env.allocator);
    REQUIRE(scene.TakeOne(failed, text));
    CHECK(failed);
    for (const StringView tool : {StringView("state"), StringView("edit"), StringView("view")}) {
        CHECK(scene.Call(tool, "{}") == AgentCallStatus::Failed);
        CHECK(scene.out.View().Contains("The user stopped this turn"));
    }
}

TEST(AgentChatToolHost_WaitsForTheUsersHand) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env, AgentChatMode::Level));
    const usize before = scene.ActorCount();
    editor::TransactionHistory& history = scene.level.levels->Document()->History();
    // 사용자가 끄는 중이다.
    const auto dragged = history.Begin("Move");
    REQUIRE(dragged);
    REQUIRE(scene.Call("edit", Spawn) == AgentCallStatus::Deferred);
    CHECK(scene.talk.chat.Requests().IsEmpty() && !scene.host.NeedsUpdate());
    scene.host.Update(1);
    CHECK(scene.ActorCount() == before);
    REQUIRE(history.Cancel(dragged.Value()));
    CHECK(scene.host.NeedsUpdate());
    scene.host.Update(2);
    CHECK(scene.host.Finished().Size() == 1 && scene.ActorCount() == before + 1);
}

TEST(AgentChatToolHost_ShowsViewsInTheChat) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env, AgentChatMode::Level));
    REQUIRE(scene.talk.Ready());
    REQUIRE(scene.talk.Hear(
        R"({"type":"assistant","message":{"content":[{"type":"tool_use","id":"t1","name":"mcp__rocks__view","input":{}}]}})"));
    REQUIRE(scene.Call("view", "{}") == AgentCallStatus::Deferred);
    scene.host.Update(1);
    scene.painter.progress = editor::AgentViewProgress::Ready;
    scene.host.Update(2);
    REQUIRE(scene.host.Finished().Size() == 1);
    CHECK(!scene.host.Finished()[0].image.IsEmpty());
    CHECK(scene.talk.Last().attachments.Size() == 1);
}

TEST(AgentChatToolHost_LimitsOutsideAgents) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    for (uint64 index = 0; index < editor::AgentChatToolHost::MaxOutsideConnections; ++index) {
        CHECK(scene.host.Admit(Outside + index));
        CHECK(scene.host.Admit(Outside + index));
    }

    CHECK(!scene.host.Admit(100) && scene.host.Admit(ChatConnection));
    scene.host.Forget(Outside);
    CHECK(scene.host.Admit(100));
    CHECK(scene.host.Identify(100, "tok") && !scene.host.Identify(100, "no"));
}

TEST(AgentChatToolHost_UndoesOnlyItsOwnEdits) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env, AgentChatMode::Level));
    const usize before = scene.ActorCount();
    REQUIRE(scene.Call("edit", Spawn) == AgentCallStatus::Done);
    REQUIRE(!scene.level.Spawn().IsNull());
    // 사용자의 Actor는 그대로 두고 자기 것을 되돌린다.
    REQUIRE(scene.Call("undo", "{}") == AgentCallStatus::Done);
    CHECK(scene.ActorCount() == before + 1);
    CHECK(scene.Call("undo", "{}") == AgentCallStatus::Failed);
    REQUIRE(scene.Call("undo", R"({"redo":true})") == AgentCallStatus::Done);
    CHECK(scene.ActorCount() == before + 2);
    // 밖의 에이전트는 이 대화의 것을 되돌리지 못한다.
    CHECK(scene.Call("undo", "{}", Outside) == AgentCallStatus::Failed);
}

TEST(AgentLevelReversal_UndoesATurn) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env, AgentChatMode::Level));
    const usize before = scene.ActorCount();
    REQUIRE(scene.Call("edit", Spawn) == AgentCallStatus::Done);
    REQUIRE(scene.Call("edit", Spawn) == AgentCallStatus::Done);
    REQUIRE(scene.talk.Ready() && scene.talk.FinishTurn());
    const editor::AgentChatEntry& changes = scene.talk.Last();
    REQUIRE(changes.kind == AgentChatEntryKind::Changes && changes.edits.Size() == 2);

    AgentChangeSummary summary(env.allocator);
    const auto judge = [&]() noexcept {
        CHECK(summary.Build(changes.edits.View()));
        return scene.tools.Reversal().Judge(changes.edits.View(), summary);
    };
    CHECK(judge() == AgentReversalBlock::None);
    CHECK(summary.LineCount() == 2 && summary.Count(AgentChangeState::Applied) == 2);
    scene.tryout.running = true;
    CHECK(judge() == AgentReversalBlock::GameRunning);
    scene.tryout.running = false;

    // 하나를 빼고 되돌린다.
    const editor::AgentChangeKey kept[] = {summary.Groups()[0].lines[0].Key()};
    auto undone = scene.tools.Reversal().Undo(changes.edits.View(),
                                              Span<const editor::AgentChangeKey>(kept, 1),
                                              editor::CommandOrigin::User);
    CHECK(undone.command.status == editor::CommandStatus::Success);
    CHECK(scene.ActorCount() == before + 1);
    CHECK(judge() == AgentReversalBlock::None);
    CHECK(summary.Count(AgentChangeState::Reversed) == 1);
    undone = scene.tools.Reversal().Redo(changes.edits.View(), editor::CommandOrigin::User);
    CHECK(undone.command.status == editor::CommandStatus::Success);
    CHECK(scene.ActorCount() == before + 2);

    // 다른 레벨을 열면 되돌릴 수 없다.
    REQUIRE(scene.level.levels->Close(true) && scene.level.levels->Open(FixedId(OtherLevelId)));
    CHECK(scene.Call("state", "{}", Outside) == AgentCallStatus::Done);
    CHECK(judge() == AgentReversalBlock::OtherLevel);
}

} // namespace agent_chat_tool_host_tests_file

#endif
