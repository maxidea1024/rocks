#include "SkippedLevelTestSupport.h"

#include <Base/Compiler.h>
#include <TestSupport/Test.h>

// 뺀 객체를 버리고 저장하는 레벨 세션 시험이다(Docs/Design/BuildTargets 3.15절 BD65): 버리기로 하면
// 읽기 전용이 풀리고 dirty가 되며, 저장한 뒤에는 빠진 것이 없다. 저장하지 않고 닫으면 파일은
// 그대로다. 앞서 한 편집을 되돌려도 dirty로 남는다. 쓰기 보호된 레벨은 버릴 수 없다.
#if ROCKS_WITH_EDITOR_DATA

namespace editor_level_skipped_objects_tests_file {

using namespace rocks;
using namespace rocks::editor_level_session_test;
using editor::EditorLevelSessionListener;

namespace {

// 알림 수를 센다. 읽기 전용이 풀린 알림 때 세션이 이미 고칠 수 있는지도 적는다.
class ReadOnlyListener final : public EditorLevelSessionListener {
public:
    void OnLevelChanged(EditorLevelSession&) noexcept override {
        ++changes;
    }

    void OnLevelReadOnlyChanged(EditorLevelSession& session) noexcept override {
        ++cleared;
        wasEditable = !session.IsReadOnly();
    }

    uint32 changes = 0;
    uint32 cleared = 0;
    bool wasEditable = false;
};

// fixture 타입 없이 그 타입이 든 레벨을 가진 장면이다.
struct SkippedScene {
    SkippedScene() noexcept : level(env.allocator), scene(env) {
        if (env.Ready() && MakeLevelWithFixtures(level)) {
            scene.hasFixtures = false;
            scene.foreignLevel = level.View();
            ready = scene.Start(env);
        }
    }

    AssetEnv env;
    Array<uint8> level;
    LevelScene scene;
    bool ready = false;
};

} // namespace

TEST(EditorLevelSession_RemovesSkippedObjects) {
    SkippedScene bench;
    REQUIRE(bench.ready);
    LevelScene& scene = bench.scene;
    EditorLevelSession& levels = *scene.levels;
    CHECK(!levels.CanRemoveSkippedObjects());
    CHECK(levels.RemoveSkippedObjects().Error() == ErrorCode::NotReady);

    ReadOnlyListener listener;
    REQUIRE(levels.AddListener(listener));
    REQUIRE(levels.Open(FixedId(ForeignLevelId)));
    CHECK(levels.OpenResult().skippedObjects == MissingObjects &&
          levels.OpenResult().skippedRecords == 0 && levels.OpenResult().actors == KeptActors);
    CHECK(levels.IsReadOnly() && !levels.IsDirty() && levels.CanRemoveSkippedObjects());
    CHECK(levels.SkippedTypes().Size() == 2);

    // 버리기로 하고 저장하지 않으면 파일은 그대로다.
    const uint64 generation = levels.Generation();
    REQUIRE(levels.RemoveSkippedObjects());
    CHECK(!levels.IsReadOnly() && levels.IsDirty() && !levels.CanRemoveSkippedObjects());
    CHECK(listener.cleared == 1 && listener.wasEditable && listener.changes == 1);
    CHECK(levels.Generation() == generation && levels.Document()->History().UndoCount() == 0);
    CHECK(levels.RemoveSkippedObjects().Error() == ErrorCode::InvalidArgument);
    CHECK(levels.Close().Error() == ErrorCode::Busy);
    REQUIRE(levels.Close(true));
    REQUIRE(levels.Open(FixedId(ForeignLevelId)));
    CHECK(levels.IsReadOnly() && levels.OpenResult().skippedObjects == MissingObjects);

    // 저장하면 빠진 것이 없는 레벨이다.
    REQUIRE(levels.RemoveSkippedObjects());
    REQUIRE(scene.SaveSettled());
    CHECK(!levels.IsDirty());
    REQUIRE(levels.Close());
    REQUIRE(levels.Open(FixedId(ForeignLevelId)));
    CHECK(!levels.IsReadOnly() && levels.OpenResult().skippedObjects == 0 &&
          levels.OpenResult().droppedEntries == 0 && levels.OpenResult().actors == KeptActors);
    CHECK(levels.SkippedTypes().IsEmpty() && !levels.CanRemoveSkippedObjects());
    REQUIRE(levels.Close());
    levels.RemoveListener(listener);
}

// 읽기 전용일 때 한 편집을 되돌려도 버리기로 한 것은 남는다. 편집이 열려 있으면 받지 않는다.
TEST(EditorLevelSession_RemovedObjectsStayAfterUndo) {
    SkippedScene bench;
    REQUIRE(bench.ready);
    EditorLevelSession& levels = *bench.scene.levels;
    REQUIRE(levels.Open(FixedId(ForeignLevelId)));
    SpawnParams params;
    params.level = levels.Level();
    REQUIRE(levels.StructureCommands()
                .SpawnActor(bench.scene.Header(), ObjectTypeIdOf<Actor>(), params)
                .IsSuccess());
    auto& history = levels.Document()->History();
    REQUIRE(history.UndoCount() == 1);
    auto open = history.Begin("Open edit");
    REQUIRE(open);
    CHECK(levels.RemoveSkippedObjects().Error() == ErrorCode::Busy);
    CHECK(levels.IsReadOnly());
    REQUIRE(history.Cancel(open.Value()));

    REQUIRE(levels.RemoveSkippedObjects());
    REQUIRE(levels.Commands().Undo(bench.scene.Header()).IsSuccess());
    CHECK(levels.IsDirty() && !levels.IsReadOnly());
    REQUIRE(bench.scene.SaveSettled());
    REQUIRE(levels.Close());
}

// 쓰기 보호된 레벨은 열기 전에 보호하든 뒤에 보호하든 버릴 수 없다.
TEST(EditorLevelSession_ProtectedLevelKeepsSkippedObjects) {
    SkippedScene bench;
    REQUIRE(bench.ready);
    EditorLevelSession& levels = *bench.scene.levels;
    EditorPackageSet& set = bench.scene.base.session.Packages();
    REQUIRE(set.Open(FixedId(ForeignLevelId)));
    REQUIRE(set.MarkWriteProtected(FixedId(ForeignLevelId)));
    REQUIRE(levels.Open(FixedId(ForeignLevelId)));
    CHECK(levels.OpenResult().skippedObjects == MissingObjects);
    CHECK(!levels.OpenResult().canRemoveSkipped && !levels.CanRemoveSkippedObjects());
    REQUIRE(levels.Close());

    REQUIRE(levels.Open(FixedId(ForeignLevelId)));
    REQUIRE(levels.CanRemoveSkippedObjects());
    REQUIRE(set.MarkWriteProtected(FixedId(ForeignLevelId)));
    CHECK(!levels.CanRemoveSkippedObjects());
    CHECK(levels.RemoveSkippedObjects().Error() == ErrorCode::InvalidArgument);
    CHECK(levels.IsReadOnly() && !levels.IsDirty());
    REQUIRE(levels.Close());
}

} // namespace editor_level_skipped_objects_tests_file

#endif
