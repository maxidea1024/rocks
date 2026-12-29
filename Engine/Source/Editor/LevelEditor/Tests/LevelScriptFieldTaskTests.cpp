#include "../Private/LevelScript/LevelScriptFieldTask.h"
#include "../Private/LevelScript/LevelScriptFields.h"
#include "../Private/LevelScript/LevelScriptNotice.h"
#include "../Private/LevelScript/LevelScriptWait.h"
#include "LevelScriptStageTestSupport.h"

#include <Base/Compiler.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 컴파일된 참조 필드에 Actor를 지정하는 일의 시험이다(Docs/Design/LevelScript 11.10절 "참조와
// 이벤트 추가"): 지정과 실행 취소, 미루기, 사라진 Actor, 다른 값과 다른 클래스는 그대로 두기, 필드
// 찾기, 할당 실패.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace level_script_field_task_tests_file {

using namespace level_script_test;
using editor::FindLevelScriptField;
using editor::FindLevelScriptFieldsOf;
using editor::HasNativeLevelScriptField;
using editor::LevelScriptField;
using editor::LevelScriptFieldTask;
using editor::LevelScriptWait;

namespace {

constexpr uint32 MaxTaskAttempts = 64;

struct FieldBench {
    explicit FieldBench(AssetEnv& env) noexcept : stage(env), wait(env.allocator) {
    }

    ~FieldBench() noexcept {
        wait.End();
    }

    LevelScriptFieldTask::Args Args(StringView field) noexcept {
        return {.world = stage.bench.Edited(),
                .level = stage.bench.scene.levels->Level(),
                .actor = stage.gate,
                .className = StageClassName,
                .field = field,
                .actorName = "Gate"};
    }

    void Start(StringView field = "Gate") noexcept {
        auto task = UniquePtr<LevelScriptFieldTask>::TryMake(stage.allocator, stage.allocator);
        REQUIRE(task);
        REQUIRE(task.Value()->Initialize(Args(field)));
        REQUIRE(wait.Start(stage.bench.context, Move(task.Value()), StageFile));
    }

    StageBench stage;
    LevelScriptWait wait;
};

} // namespace

TEST(LevelScriptFieldTask_SetsTheActor) {
    AssetEnv env;
    REQUIRE(env.Ready());
    FieldBench fields(env);
    const usize records = fields.stage.bench.Records();
    fields.Start();
    CHECK(!fields.wait.IsWaiting());
    CHECK(fields.stage.Pointed() == fields.stage.gate);
    CHECK(fields.stage.bench.list->Count() == 0);
    // 실행 취소 하나다.
    editor::TransactionHistory& history = fields.stage.bench.scene.levels->Document()->History();
    CHECK(history.UndoCount() == records + 1);
    REQUIRE(history.Undo());
    CHECK(fields.stage.Pointed().IsNull());

    // 이미 그 Actor면 기록 없이 끝난다.
    fields.stage.Point(fields.stage.gate);
    fields.Start();
    CHECK(!fields.wait.IsWaiting());
    CHECK(history.UndoCount() == records);
}

TEST(LevelScriptFieldTask_WaitsForTheField) {
    AssetEnv env;
    REQUIRE(env.Ready());
    FieldBench fields(env);
    fields.Start("Door");
    CHECK(fields.wait.IsWaiting());
    REQUIRE(fields.stage.bench.list->Count() == 1);
    CHECK(NoticeText(*fields.stage.bench.list, 0) ==
          "Waiting for the level script field Door to compile");
    fields.stage.bench.sparks.changed.Broadcast(SparksProgramChange::Applied);
    CHECK(fields.wait.IsWaiting());
    CHECK(fields.stage.Pointed().IsNull());
}

TEST(LevelScriptFieldTask_PutsOffWhileTheWorldIsBusy) {
    AssetEnv env;
    REQUIRE(env.Ready());
    FieldBench fields(env);
    editor::TransactionHistory& history = fields.stage.bench.scene.levels->Document()->History();
    fields.stage.bench.tryout.inProgress = true;
    fields.Start();
    CHECK(fields.wait.IsWaiting());
    fields.stage.bench.tryout.inProgress = false;
    auto drag = history.Begin("Drag");
    REQUIRE(drag);
    fields.wait.Update();
    CHECK(fields.stage.Pointed().IsNull());
    REQUIRE(history.End(drag.Value()));
    fields.wait.Update();
    CHECK(!fields.wait.IsWaiting());
    CHECK(fields.stage.Pointed() == fields.stage.gate);
    CHECK(NoticeText(*fields.stage.bench.list, 0) == "The level script field Gate is set to Gate");
}

TEST(LevelScriptFieldTask_TellsThatTheActorIsGone) {
    AssetEnv env;
    REQUIRE(env.Ready());
    FieldBench fields(env);
    fields.stage.bench.tryout.inProgress = true;
    fields.Start();
    fields.stage.Destroy(fields.stage.gate);
    fields.stage.bench.tryout.inProgress = false;
    fields.wait.Update();
    CHECK(fields.stage.Pointed().IsNull());
    REQUIRE(fields.stage.bench.list->Count() == 1);
    CHECK(NoticeText(*fields.stage.bench.list, 0) == "Could not set the level script field Gate");
    CHECK(NoticeSubText(*fields.stage.bench.list, 0)
              .Contains("The actor Gate is no longer in the level."));
    // 외부 편집기를 보던 사용자가 읽을 만큼 남는다.
    CHECK(fields.stage.bench.list->Item(0)->ExpireDuration() == editor::LevelScriptProblemSeconds);
}

TEST(LevelScriptFieldTask_StopsAtAFieldItCannotSet) {
    AssetEnv env;
    REQUIRE(env.Ready());
    FieldBench fields(env);
    fields.Start("tags");
    CHECK(!fields.wait.IsWaiting());
    REQUIRE(fields.stage.bench.list->Count() == 1);
    CHECK(NoticeText(*fields.stage.bench.list, 0) == "Could not set the level script field tags");
    CHECK(NoticeSubText(*fields.stage.bench.list, 0).Contains("is not an '@edit' reference"));
}

TEST(LevelScriptFieldTask_KeepsWhatTheUserChose) {
    AssetEnv env;
    REQUIRE(env.Ready());
    FieldBench fields(env);
    const ObjectHandle other = fields.stage.Spawn("Other");
    fields.stage.Point(other);
    const usize records = fields.stage.bench.Records();
    fields.Start();
    CHECK(!fields.wait.IsWaiting());
    CHECK(fields.stage.Pointed() == other);
    CHECK(fields.stage.bench.Records() == records);
    CHECK(fields.stage.bench.list->Count() == 0);

    // 고른 Actor를 지웠으면 빈 필드다.
    fields.stage.Destroy(other);
    fields.Start();
    CHECK(!fields.wait.IsWaiting());
    CHECK(fields.stage.Pointed() == fields.stage.gate);

    // 다른 레벨 스크립트를 골랐으면 끝난다.
    fields.Start("Door");
    CHECK(fields.wait.IsWaiting());
    fields.stage.SetScript(ClassRef<LevelScript>::Of<LevelScript>());
    fields.wait.Update();
    CHECK(!fields.wait.IsWaiting());
}

TEST(LevelScriptFieldTask_FindsTheFields) {
    AssetEnv env;
    REQUIRE(env.Ready());
    FieldBench fields(env);
    World& world = fields.stage.bench.Edited();
    const ObjectHandle script = fields.stage.bench.Script();
    {
        auto lease = env.types.Acquire(StageLevelScript::StaticTypeId);
        REQUIRE(lease);
        CHECK(FindLevelScriptField(lease.Value().Schema(), "Gate") != nullptr);
        CHECK(FindLevelScriptField(lease.Value().Schema(), "gate") == nullptr);
        bool exists = false;
        CHECK(FindLevelScriptField(lease.Value().Schema(), "Door", &exists) == nullptr);
        CHECK(!exists);
        // 있지만 편집기가 Actor를 넣을 수 없는 필드다.
        CHECK(FindLevelScriptField(lease.Value().Schema(), "tags", &exists) == nullptr);
        CHECK(exists);
    }

    Array<LevelScriptField> found(env.allocator);
    REQUIRE(FindLevelScriptFieldsOf(world, script, fields.stage.gate, found));
    CHECK(found.IsEmpty());
    fields.stage.Point(fields.stage.gate);
    REQUIRE(FindLevelScriptFieldsOf(world, script, fields.stage.gate, found));
    REQUIRE(found.Size() == 1);
    CHECK(found[0].name.View() == "Gate");
    CHECK(found[0].type.View() == "Actor");
    CHECK(!found[0].isNative);
    auto native = HasNativeLevelScriptField(world, script, "gate");
    CHECK(native && !native.Value());
    native = HasNativeLevelScriptField(world, script, "TAGS");
    CHECK(native && native.Value());
}

TEST(LevelScriptFieldTask_ReportsAllocationFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    FieldBench fields(env);
    // 긴 이름이라 글자마다 할당한다.
    constexpr StringView LongField = "GateOfTheNorthernCastleBehindTheOldForest";
    bool done = false;
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt <= MaxTaskAttempts && !done; ++attempt) {
        test::NFailAllocator failing(env.allocator);
        LevelScriptFieldTask task(failing);
        failing.FailOnAttempt(attempt);
        auto ready = task.Initialize(fields.Args(LongField));
        done = ready.IsOk();
        failures += done ? 0 : 1;
        CHECK(done || ready.Error() == ErrorCode::OutOfMemory);
        CHECK(task.IsFor(fields.stage.bench.Edited(), fields.stage.bench.scene.levels->Level(),
                         fields.stage.gate) == done);
    }

    CHECK(done && failures > 0);
}

} // namespace level_script_field_task_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
