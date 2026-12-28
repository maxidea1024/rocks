#include "../Private/LevelScript/LevelScriptClassTask.h"
#include "../Private/LevelScript/LevelScriptWait.h"
#include "LevelScriptTestSupport.h"

#include <Base/Compiler.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Input/InputEvent.h>
#include <Object/ClassRef.h>
#include <Object/NativeClass.h>
#include <TestSupport/Test.h>
#include <UiFramework/Controls/Button.h>
#include <World/LevelScript.generated.h>
#include <World/LevelScript.h>

// 새 레벨 스크립트 클래스를 기다리는 시험이다(Docs/Design/LevelScript 11.10절 "열기 명령" 3·4):
// 바로 지정, 알림과 까닭, 저장 컴파일의 상태, 컴파일된 뒤 지정, 지정하지 못함, Tryout과 열린
// Transaction 뒤로 미루기, Cancel, 레벨 닫기, 막힌 뒤 다시 열기, 그사이 생긴 다른 레벨 스크립트.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace level_script_wait_tests_file {

using namespace level_script_test;
using editor::LevelScriptClassTask;
using editor::LevelScriptWait;

namespace {

// C++ 클래스에는 도구 이름이 없어 TypeId 글자로 찾는다.
constexpr StringView AwaitedClass = "3f0a9c5e71b84d269d64e1f7280cb5a3";
constexpr StringView PlainClass = "6b2e8d0f43a7419cb15c7e9a02d4f863";
constexpr StringView AwaitedFile = "C:/Game/Scripts/Levels/Awaited.spark";
constexpr StringView WaitingNotice = "Waiting for the level script to compile";

class AwaitedLevelScript final : public LevelScript {
    ROCKS_NATIVE_TYPE(AwaitedLevelScript, LevelScript, 0x3f0a9c5e71b84d26ull, 0x9d64e1f7280cb5a3ull)

public:
    explicit AwaitedLevelScript(Allocator& allocator) noexcept : LevelScript(allocator) {
    }
};

// 레벨 스크립트가 아닌 클래스다.
class AwaitedPlainObject final : public Object {
    ROCKS_NATIVE_TYPE(AwaitedPlainObject, Object, 0x6b2e8d0f43a7419cull, 0xb15c7e9a02d4f863ull)
};

// 클래스를 지정하는 일로 기다리기 시작한다.
Result<void> StartClass(LevelScriptWait& wait, Allocator& allocator, TypeRegistry& types,
                        const LevelEditorMenuContext& context, StringView toolName) noexcept {
    auto task = UniquePtr<LevelScriptClassTask>::TryMake(allocator, allocator, types);
    CHECK(task && task.Value()->Initialize(toolName));
    return wait.Start(context, Move(task.Value()), AwaitedFile);
}

struct WaitBench {
    explicit WaitBench(AssetEnv& env) noexcept
        : allocator(env.allocator), bench(env), types(env.types), wait(env.allocator) {
    }

    ~WaitBench() noexcept {
        wait.End();
        if (compiled) {
            // 클래스를 쓰는 World가 먼저 끝나야 등록을 뗄 수 있다.
            CHECK(bench.scene.levels->Close(true));
            CHECK(types.Unregister(token));
        }
    }

    void Start() noexcept {
        REQUIRE(TryStart(bench.context));
    }

    Result<void> TryStart(const LevelEditorMenuContext& context) noexcept {
        return StartClass(wait, allocator, types, context, AwaitedClass);
    }

    // 클래스를 등록한다. 저장 컴파일이 끝난 것과 같다.
    void Compile() noexcept {
        auto registered = RegisterNativeClass<AwaitedLevelScript>(types);
        REQUIRE(registered);
        token = registered.Value();
        compiled = true;
    }

    bool Says(StringView reason) noexcept {
        return NoticeSubText(*bench.list, 0) == reason;
    }

    void Tell(SparksProgramChange change) noexcept {
        bench.sparks.changed.Broadcast(change);
    }

    bool HasScript() noexcept {
        const ObjectHandle script = bench.Script();
        return !script.IsNull() && bench.Edited().Objects().Resolve<AwaitedLevelScript>(
                                       bench.Edited().Access(), script);
    }

    Allocator& allocator;
    LevelScriptBench bench;
    TypeRegistry& types;
    LevelScriptWait wait;
    TypeRegistrationToken token{};
    bool compiled = false;
};

} // namespace

TEST(LevelScriptWait_AssignsARegisteredClassAtOnce) {
    AssetEnv env;
    REQUIRE(env.Ready());
    WaitBench waits(env);
    waits.Compile();
    waits.Start();
    CHECK(!waits.wait.IsWaiting());
    CHECK(waits.HasScript());
    CHECK(waits.bench.list->Count() == 0);
    // 실행 취소 하나이고, 새 레벨 스크립트를 고른다.
    CHECK(waits.bench.Records() == 1);
    CHECK(waits.bench.scene.levels->Document()->Selection().Contains(waits.bench.Script()));
}

TEST(LevelScriptWait_WaitsAndTellsWhy) {
    AssetEnv env;
    REQUIRE(env.Ready());
    WaitBench waits(env);
    waits.Start();
    CHECK(waits.wait.IsWaitingFor(FixedId(MainLevelId)));
    CHECK(!waits.wait.IsWaitingFor(FixedId(OtherLevelId)));
    CHECK(waits.wait.File() == AwaitedFile);
    REQUIRE(waits.bench.list->Count() == 1);
    CHECK(NoticeText(*waits.bench.list, 0) == WaitingNotice);
    CHECK(NoticeSubText(*waits.bench.list, 0) == AwaitedFile);

    // 다른 원문만 컴파일됐다.
    waits.Tell(SparksProgramChange::Applied);
    CHECK(waits.wait.IsWaiting());
    waits.Tell(SparksProgramChange::CompileFailed);
    CHECK(NoticeSubText(*waits.bench.list, 0) ==
          "The Sparks scripts do not compile. Fix the errors and save.");
    waits.Tell(SparksProgramChange::Refused);
    CHECK(NoticeSubText(*waits.bench.list, 0) ==
          "The compiled scripts could not be applied. The Output Log has the reason.");
    waits.Tell(SparksProgramChange::Blocked);
    CHECK(NoticeSubText(*waits.bench.list, 0) == "Reopen the level to apply the compiled scripts.");
    waits.Tell(SparksProgramChange::Applied);
    CHECK(NoticeSubText(*waits.bench.list, 0) == AwaitedFile);
    CHECK(waits.bench.Script().IsNull());

    waits.Compile();
    waits.Tell(SparksProgramChange::Rebuilt);
    CHECK(!waits.wait.IsWaiting());
    CHECK(waits.HasScript());
    CHECK(NoticeText(*waits.bench.list, 0) == "The level script was added to the level");
    CHECK(waits.bench.list->Item(0)->GetCompletionState() ==
          ui::NotificationCompletionState::Success);

    // 끝난 뒤의 알림은 듣지 않는다.
    waits.Tell(SparksProgramChange::Applied);
    CHECK(waits.bench.Records() == 1);
}

TEST(LevelScriptWait_FollowsTheSaveCompile) {
    AssetEnv env;
    REQUIRE(env.Ready());
    WaitBench waits(env);
    // 이미 실패해 있으면 처음부터 까닭을 보인다.
    waits.bench.sparks.state = SparksCompileState::Failed;
    waits.Start();
    REQUIRE(waits.bench.list->Count() == 1);
    CHECK(waits.Says("The Sparks scripts do not compile. Fix the errors and save."));
    waits.bench.sparks.state = SparksCompileState::Ready;
    waits.wait.Update();
    CHECK(waits.Says(AwaitedFile));
    waits.bench.sparks.state = SparksCompileState::Cancelled;
    waits.wait.Update();
    CHECK(waits.Says("The Sparks compile was cancelled. Save a script to compile again."));
    waits.bench.sparks.enabled = false;
    waits.wait.Update();
    CHECK(waits.Says("Sparks compiles are off"));
    CHECK(waits.wait.IsWaiting());
    waits.bench.sparks.enabled = true;
    waits.bench.sparks.state = SparksCompileState::Ready;
    waits.wait.Update();
    CHECK(waits.Says(AwaitedFile));
}

TEST(LevelScriptWait_SaysWhyAClassCannotBeAssigned) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LevelScriptBench bench(env);
    auto registered = RegisterNativeClass<AwaitedPlainObject>(env.types);
    REQUIRE(registered);
    {
        // 이미 등록되어 있어 시작할 때 거부된다. 알림은 그 뒤에 뜨지만 까닭을 보인다.
        LevelScriptWait wait(env.allocator);
        REQUIRE(StartClass(wait, env.allocator, env.types, bench.context, PlainClass));
        CHECK(wait.IsWaiting());
        REQUIRE(bench.list->Count() == 1);
        CHECK(NoticeSubText(*bench.list, 0).Contains("does not derive from LevelScript"));
        // 저장 컴파일의 상태가 이 까닭을 덮지 않는다.
        bench.sparks.state = SparksCompileState::Failed;
        wait.Update();
        CHECK(NoticeSubText(*bench.list, 0).Contains("does not derive from LevelScript"));
    }

    CHECK(env.types.Unregister(registered.Value()));
}

TEST(LevelScriptWait_StaysWhileABlockedLevelIsReopened) {
    AssetEnv env;
    REQUIRE(env.Ready());
    WaitBench waits(env);
    waits.Start();
    waits.Tell(SparksProgramChange::Blocked);
    REQUIRE(waits.bench.scene.levels->Open(FixedId(OtherLevelId)));
    waits.wait.Update();
    waits.Compile();
    waits.Tell(SparksProgramChange::Rebuilt);
    CHECK(waits.wait.IsWaitingFor(FixedId(MainLevelId)));
    CHECK(waits.bench.Script().IsNull());

    REQUIRE(waits.bench.scene.levels->Open(FixedId(MainLevelId)));
    waits.wait.Update();
    CHECK(!waits.wait.IsWaiting());
    CHECK(waits.HasScript());
}

TEST(LevelScriptWait_WaitsForTryoutAndOpenTransactions) {
    AssetEnv env;
    REQUIRE(env.Ready());
    WaitBench waits(env);
    waits.Start();
    waits.Compile();
    waits.bench.tryout.inProgress = true;
    waits.Tell(SparksProgramChange::Applied);
    CHECK(waits.bench.Script().IsNull());
    // Tryout이 끝나기를 기다리며 프레임을 재촉하지 않는다.
    CHECK(!waits.wait.NeedsFrames());
    waits.wait.Update();
    CHECK(waits.bench.Script().IsNull());

    waits.bench.tryout.inProgress = false;
    CHECK(waits.wait.NeedsFrames());
    editor::TransactionHistory& history = waits.bench.scene.levels->Document()->History();
    auto drag = history.Begin("Drag");
    REQUIRE(drag);
    waits.wait.Update();
    CHECK(waits.bench.Script().IsNull());
    REQUIRE(history.End(drag.Value()));

    waits.wait.Update();
    CHECK(waits.HasScript());
    CHECK(!waits.wait.NeedsFrames());
}

TEST(LevelScriptWait_EndsWithoutAScript) {
    AssetEnv env;
    REQUIRE(env.Ready());
    WaitBench waits(env);
    // Cancel은 기다리기만 끝낸다.
    waits.Start();
    ui::NotificationItem* notice = waits.bench.list->Item(0);
    REQUIRE(notice != nullptr && notice->ButtonAt(0) != nullptr);
    REQUIRE(waits.bench.window.app.SetFocus(0, *notice->ButtonAt(0)));
    CHECK(waits.bench.window.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter)));
    CHECK(waits.bench.window.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::Enter)));
    CHECK(!waits.wait.IsWaiting());
    CHECK(waits.wait.File().IsEmpty());
    CHECK(notice->IsFadingOut());

    // 다른 레벨을 열면 끝난다. 그 레벨에 지정하지 않는다.
    waits.Start();
    REQUIRE(waits.bench.scene.levels->Open(FixedId(OtherLevelId)));
    waits.Compile();
    waits.Tell(SparksProgramChange::Applied);
    CHECK(!waits.wait.IsWaiting());
    CHECK(waits.bench.Script().IsNull());

    // 기다리는 동안 다른 것을 지정했으면 바꾸지 않는다.
    CHECK(waits.types.Unregister(waits.token));
    waits.compiled = false;
    waits.Start();
    const editor::CommandResult other =
        waits.bench.scene.levels->StructureCommands().SetLevelScript(
            waits.bench.scene.Header(), waits.bench.scene.levels->Level(),
            ClassRef<LevelScript>::Of<LevelScript>());
    REQUIRE(other.IsSuccess());
    // 클래스가 생기기 전에 끝난다. 나중에 그것을 지워도 지정하지 않는다.
    waits.wait.Update();
    CHECK(!waits.wait.IsWaiting());
    waits.Compile();
    waits.Tell(SparksProgramChange::Applied);
    CHECK(waits.bench.Script() == other.created);
}

TEST(LevelScriptWait_NeedsAnOpenLevel) {
    AssetEnv env;
    REQUIRE(env.Ready());
    WaitBench waits(env);
    CHECK(waits.TryStart({}).Error() == ErrorCode::InvalidArgument);
    REQUIRE(waits.bench.scene.levels->Close(true));
    CHECK(waits.TryStart(waits.bench.context).Error() == ErrorCode::InvalidArgument);
    CHECK(waits.wait.Start(waits.bench.context, {}, AwaitedFile).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(!waits.wait.IsWaiting());
    CHECK(waits.bench.list->Count() == 0);
}

} // namespace level_script_wait_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
