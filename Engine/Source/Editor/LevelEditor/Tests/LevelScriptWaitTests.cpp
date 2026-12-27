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
// 바로 지정, 알림과 까닭, 컴파일된 뒤 지정, Tryout과 열린 Transaction 뒤로 미루기, Cancel, 레벨
// 닫기, 그사이 생긴 다른 레벨 스크립트.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace level_script_wait_tests_file {

using namespace level_script_test;
using editor::LevelScriptWait;

namespace {

constexpr StringView AwaitedClass = "AwaitedLevelScript";
constexpr StringView AwaitedFile = "C:/Game/Scripts/Levels/Awaited.spark";
constexpr StringView WaitingNotice = "Waiting for the level script to compile";

class AwaitedLevelScript final : public LevelScript {
    ROCKS_NATIVE_TYPE(AwaitedLevelScript, LevelScript, 0x3f0a9c5e71b84d26ull, 0x9d64e1f7280cb5a3ull)

public:
    explicit AwaitedLevelScript(Allocator& allocator) noexcept : LevelScript(allocator) {
    }
};

struct WaitBench {
    explicit WaitBench(AssetEnv& env) noexcept : bench(env), types(env.types), wait(env.allocator) {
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
        REQUIRE(wait.Start(bench.context, AwaitedClass, AwaitedFile));
    }

    // 클래스를 등록한다. 저장 컴파일이 끝난 것과 같다.
    void Compile() noexcept {
        auto registered = RegisterNativeClass<AwaitedLevelScript>(types);
        REQUIRE(registered);
        token = registered.Value();
        compiled = true;
    }

    void Tell(SparksProgramChange change) noexcept {
        bench.sparks.changed.Broadcast(change);
    }

    bool HasScript() noexcept {
        const ObjectHandle script = bench.Script();
        return !script.IsNull() && bench.Edited().Objects().Resolve<AwaitedLevelScript>(
                                       bench.Edited().Access(), script);
    }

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
    waits.Compile();
    waits.Tell(SparksProgramChange::Applied);
    CHECK(!waits.wait.IsWaiting());
    CHECK(waits.bench.Script() == other.created);
}

TEST(LevelScriptWait_NeedsAnOpenLevel) {
    AssetEnv env;
    REQUIRE(env.Ready());
    WaitBench waits(env);
    CHECK(waits.wait.Start({}, AwaitedClass, AwaitedFile).Error() == ErrorCode::InvalidArgument);
    REQUIRE(waits.bench.scene.levels->Close(true));
    CHECK(waits.wait.Start(waits.bench.context, AwaitedClass, AwaitedFile).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(!waits.wait.IsWaiting());
    CHECK(waits.bench.list->Count() == 0);
}

} // namespace level_script_wait_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
