// LOD 그룹 이웃 감시 시험이다(Docs/Design/Terrain 9.3.1절 — 에디터 데이터 빌드): 그룹 넣기와
// 나가기, 이웃의 높이 편집, 옮기기, 지우기와 그 undo·redo, 레벨 내리기, 낡은 줄로 연 장면, 끄는
// 동안 미루기, 맞댈 수 없는 짝의 Warning이 한 번인지.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TestSupport/Test.h>

#include "../../../Developer/TerrainTools/Tests/TerrainGroupTestSupport.h"
#include "TerrainEditorTestSupport.h"

namespace rocks::test::terrain_editor::group_watch_tests_file {

using namespace terrain_group;
using editor::TransactionScope;

namespace {

constexpr double WatchTickSeconds = 1.0 / 60.0;
constexpr uint16 WatchRaised = 45000;
// component 길이의 배수가 아닌 이동(cm)이다.
constexpr double WatchCrookedMove = 50.0;
constexpr usize WatchLeft = 0;
constexpr usize WatchRight = 1;

EditWrite WatchWriteLocation(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    (void)objectIndex;
    World& world = *static_cast<World*>(user);
    auto written = world.With<SceneComponent>(object, [](SceneComponent& scene) noexcept {
        Transform moved = scene.RelativeTransform();
        moved.translation.y += GroupComponentLength;
        return scene.SetRelativeTransform(moved);
    });
    if (!written) {
        return EditWrite{EditWriteState::NotWritten, false, ErrorCode::InvalidArgument};
    }

    return EditWrite{EditWriteState::Written, true, ErrorCode::None};
}

// 높이 무늬 하나를 좌우 두 지형으로 나누고 처리기를 단 장면이다. whole은 나누지 않은 지형의 값이다.
// 두 지형은 아직 그룹에 없다. separateLevel이면 오른쪽 지형을 다른 Level에 둔다. groupedBefore면
// 병합 없이 그룹 키만 넣고 처리기를 단다(이웃 없이 저장한 레벨과 같다).
struct WatchScene {
    explicit WatchScene(bool separateLevel = false, bool groupedBefore = false) noexcept
        : merge(editor.GetWorld(), editor.History(), paint, TerrainTestCollision(),
                TerrainTestSplineModulation()) {
        if (!editor.ready) {
            return;
        }

        World& world = editor.GetWorld();
        {
            auto unrecorded = editor.History().BeginUnrecorded();
            if (!unrecorded) {
                return;
            }

            if (separateLevel) {
                auto made = world.CreateLevel("TerrainGroupNeighbor");
                if (!made) {
                    return;
                }

                level = made.Value();
            }

            all = GroupCreatePiece(world, GroupPiece{IntVec2{0, 0}, 2, 1});
            guids[WatchLeft] = GroupCreatePiece(world, GroupPiece{IntVec2{0, 0}, 1, 1});
            guids[WatchRight] = GroupCreatePiece(world, GroupPiece{IntVec2{1, 0}, 1, 1}, level);
            if (all == Guid{} || guids[WatchLeft] == Guid{} || guids[WatchRight] == Guid{} ||
                (groupedBefore && !SetKeys(GroupKey))) {
                return;
            }
        }

        ready = merge.Attach().IsOk() && PartsRead(world, all, whole);
    }

    ~WatchScene() {
        merge.Detach();
    }

    bool SetKeys(uint32 key) noexcept {
        return GroupSetKey(editor.GetWorld(), guids[WatchLeft], key) &&
               GroupSetKey(editor.GetWorld(), guids[WatchRight], key);
    }

    // 한 Transaction으로 두 지형을 그룹에 넣는다.
    bool Join() noexcept {
        TransactionScope scope(editor.History(), "Group Terrains");
        return SetKeys(GroupKey);
    }

    bool Matches(usize terrain) noexcept {
        return GroupMatches(whole, editor.GetWorld(), guids[terrain],
                            IntVec2{static_cast<int32>(terrain), 0});
    }

    usize Rows(usize terrain) noexcept {
        return GroupRowCount(editor.GetWorld(), guids[terrain], IntVec2{0, 0});
    }

    // 두 지형이 한 지형처럼 이어졌고 남은 예약이 없는지다.
    bool IsJoined() noexcept {
        return Matches(WatchLeft) && Matches(WatchRight) && Rows(WatchLeft) == 1 &&
               Rows(WatchRight) == 1 && !AnyPending();
    }

    // 두 지형이 서로를 모르는지다.
    bool IsApart() noexcept {
        return !Matches(WatchLeft) && !Matches(WatchRight) && Rows(WatchLeft) == 0 &&
               Rows(WatchRight) == 0 && !AnyPending();
    }

    bool AnyPending() noexcept {
        const TerrainWorldSubsystem& subsystem = editor.scene.Subsystem();
        return subsystem.HasMergeRequests(guids[WatchLeft]) ||
               subsystem.HasMergeRequests(guids[WatchRight]);
    }

    void CheckQuiet() noexcept {
        CHECK(editor.BackendWarnings() == 0);
        CHECK(editor.EditorWarnings() == 0);
        CHECK(editor.EditorErrors() == 0);
        CHECK(editor.scene.logs.ToolWarnings() == 0);
        CHECK(editor.scene.logs.ToolErrors() == 0);
        CHECK(editor.scene.logs.Warnings() == 0);
        CHECK(editor.scene.logs.Errors() == 0);
    }

    EditorScene editor;
    OpsNoPaintLayers paint;
    TerrainEditorMerge merge;
    TerrainEditorChangeSink sink{editor.History(), editor.GetWorld()};
    ObjectHandle level{};
    Guid all;
    Guid guids[2];
    Array<PartsValues> whole{TerrainAllocator()};
    bool ready = false;
};

} // namespace

TEST(TerrainEditorGroup_JoinAndLeave) {
    WatchScene scene;
    REQUIRE(scene.ready);
    CHECK(scene.IsApart());
    REQUIRE(scene.Join());
    CHECK(scene.IsJoined());
    REQUIRE(scene.editor.History().Undo());
    CHECK(scene.IsApart());
    REQUIRE(scene.editor.History().Redo());
    CHECK(scene.IsJoined());

    // 한쪽만 다른 그룹으로 가도 양쪽이 떨어진다.
    {
        TransactionScope scope(scene.editor.History(), "Change Terrain Group");
        REQUIRE(GroupSetKey(scene.editor.GetWorld(), scene.guids[WatchRight], GroupKey + 1));
    }

    CHECK(scene.IsApart());
    REQUIRE(scene.editor.History().Undo());
    CHECK(scene.IsJoined());
    scene.CheckQuiet();
}

// 이웃 옆 줄을 고치면 같은 처리에서 이웃의 법선까지 맞고, undo와 redo도 그렇다.
TEST(TerrainEditorGroup_EditFollows) {
    WatchScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Join());
    World& world = scene.editor.GetWorld();
    Array<PartsValues> before(TerrainAllocator());
    Array<PartsValues> after(TerrainAllocator());
    REQUIRE(PartsRead(world, scene.all, before));
    {
        TransactionScope scope(scene.editor.History(), "Sculpt");
        REQUIRE(scene.sink.BeginOperation());
        const TerrainVertexRect beside{IntVec2{1, 2}, IntVec2{2, 5}};
        const TerrainVertexRect besideWhole{IntVec2{PartsQuads + 1, 2}, IntVec2{PartsQuads + 2, 5}};
        CHECK(GroupWriteHeights(world, scene.guids[WatchRight], beside, WatchRaised, scene.sink));
        CHECK(GroupWriteHeights(world, scene.all, besideWhole, WatchRaised, scene.sink));
        scene.sink.EndOperation();
    }

    REQUIRE(PartsRead(world, scene.all, after));
    CHECK(!PartsSame(before, after, false));
    CHECK(!scene.IsJoined());
    REQUIRE(PartsRead(world, scene.all, scene.whole));
    CHECK(scene.IsJoined());

    REQUIRE(scene.editor.History().Undo());
    REQUIRE(PartsRead(world, scene.all, scene.whole));
    CHECK(PartsSame(before, scene.whole, false));
    CHECK(scene.IsJoined());
    REQUIRE(scene.editor.History().Redo());
    REQUIRE(PartsRead(world, scene.all, scene.whole));
    CHECK(PartsSame(after, scene.whole, false));
    CHECK(scene.IsJoined());
    scene.CheckQuiet();
}

TEST(TerrainEditorGroup_MoveAwayAndBack) {
    WatchScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Join());
    {
        TransactionScope scope(scene.editor.History(), "Move");
        REQUIRE(GroupSetRoot(scene.editor.GetWorld(), scene.guids[WatchRight],
                             "relativeTransform.translation.y", GroupComponentLength * 4.0));
    }

    CHECK(scene.IsApart());
    REQUIRE(scene.editor.History().Undo());
    CHECK(scene.IsJoined());
    REQUIRE(scene.editor.History().Redo());
    CHECK(scene.IsApart());
    scene.CheckQuiet();
}

// 맞댈 수 없게 되면 한 번 알린다. 고쳤다가 다시 어긋나면 다시 알린다.
TEST(TerrainEditorGroup_WarnsOncePerMismatch) {
    WatchScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Join());
    CHECK(scene.editor.EditorWarnings() == 0);
    World& world = scene.editor.GetWorld();
    {
        TransactionScope scope(scene.editor.History(), "Move");
        REQUIRE(GroupSetRoot(world, scene.guids[WatchRight], "relativeTransform.translation.y",
                             WatchCrookedMove));
    }

    CHECK(scene.IsApart());
    CHECK(scene.editor.EditorWarnings() == 1);
    // 다른 까닭으로 다시 견줘도 같은 어긋남은 알리지 않는다.
    {
        TransactionScope scope(scene.editor.History(), "Move");
        REQUIRE(GroupSetRoot(world, scene.guids[WatchRight], "relativeTransform.translation.y",
                             WatchCrookedMove * 2.0));
    }

    scene.merge.Tick();
    CHECK(scene.editor.EditorWarnings() == 1);
    REQUIRE(scene.editor.History().Undo());
    REQUIRE(scene.editor.History().Undo());
    CHECK(scene.IsJoined());
    CHECK(scene.editor.EditorWarnings() == 1);
    REQUIRE(scene.editor.History().Redo());
    CHECK(scene.editor.EditorWarnings() == 2);

    // 같은 칸을 둘 다 가진다.
    REQUIRE(scene.editor.History().Undo());
    {
        TransactionScope scope(scene.editor.History(), "Move");
        REQUIRE(
            GroupSetRoot(world, scene.guids[WatchRight], "relativeTransform.translation.x", 0.0));
    }

    CHECK(scene.editor.EditorWarnings() == 3);
    CHECK(!scene.AnyPending());
}

TEST(TerrainEditorGroup_DeleteAndUndo) {
    WatchScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Join());
    World& world = scene.editor.GetWorld();
    {
        TransactionScope scope(scene.editor.History(), "Delete Terrain");
        REQUIRE(scene.sink.BeginOperation());
        REQUIRE(scene.sink.DestroyActor(world, GroupOwner(world, scene.guids[WatchRight])));
        scene.sink.EndOperation();
    }

    REQUIRE(PartsInfo(world, scene.guids[WatchRight]) == nullptr);
    CHECK(scene.Rows(WatchLeft) == 0);
    CHECK(!scene.Matches(WatchLeft));
    REQUIRE(scene.editor.History().Undo());
    CHECK(scene.IsJoined());
    scene.CheckQuiet();
}

// 이웃의 레벨이 내려가면 줄과 법선이 그대로이고, 다시 병합해도 같다.
TEST(TerrainEditorGroup_UnloadedLevelKeepsRows) {
    WatchScene scene(true);
    REQUIRE(scene.ready);
    REQUIRE(scene.Join());
    CHECK(scene.IsJoined());
    World& world = scene.editor.GetWorld();
    {
        auto unrecorded = scene.editor.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        REQUIRE(world.DestroyLevel(scene.level));
        REQUIRE(world.Tick(WatchTickSeconds));
    }

    REQUIRE(PartsInfo(world, scene.guids[WatchRight]) == nullptr);
    scene.merge.Tick();
    CHECK(scene.Rows(WatchLeft) == 1);
    CHECK(scene.Matches(WatchLeft));
    {
        TransactionScope scope(scene.editor.History(), "Merge Again");
        REQUIRE(scene.editor.scene.Subsystem().RequestFullMerge(scene.guids[WatchLeft],
                                                                TerrainMergeKind::Heightmap));
    }

    CHECK(!scene.AnyPending());
    CHECK(scene.Rows(WatchLeft) == 1);
    CHECK(scene.Matches(WatchLeft));

    // 이 지형을 옮기면 남은 줄은 앞 자리의 것이라 버린다.
    {
        TransactionScope scope(scene.editor.History(), "Move");
        REQUIRE(GroupSetRoot(world, scene.guids[WatchLeft], "relativeTransform.translation.y",
                             GroupComponentLength));
    }

    CHECK(scene.Rows(WatchLeft) == 0);
    CHECK(!scene.Matches(WatchLeft));
}

// 이웃 없이 저장한 레벨을 이웃과 함께 열면 첫 프레임이 맞추고 재저장 목록에 넣는다.
TEST(TerrainEditorGroup_StaleRowsOnOpen) {
    WatchScene scene(false, true);
    REQUIRE(scene.ready);
    CHECK(scene.IsApart());
    scene.merge.Tick();
    CHECK(scene.IsJoined());
    World& world = scene.editor.GetWorld();
    for (const Guid& guid : scene.guids) {
        const TerrainInfo* info = PartsInfo(world, guid);
        REQUIRE(info->ModifiedProxyCount() == 1);
        CHECK(info->ModifiedProxyAt(0) == info->Owner());
    }

    // 맞춘 뒤에는 다시 병합하지 않는다.
    const uint64 processed = scene.merge.RenderProcessCount();
    scene.merge.Tick();
    CHECK(scene.merge.RenderProcessCount() == processed);
    scene.CheckQuiet();
}

// 끄는 동안에는 관계를 보지 않고 놓을 때 한 번 본다.
TEST(TerrainEditorGroup_DragWaitsForRelease) {
    WatchScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Join());
    World& world = scene.editor.GetWorld();
    auto root = world.With<Actor>(GroupOwner(world, scene.guids[WatchRight]),
                                  [](Actor& actor) noexcept { return actor.RootComponent(); });
    auto lease = world.Objects().Types().Acquire(ObjectTypeIdOf<SceneComponent>());
    PropertyPathBuffer path;
    REQUIRE(root);
    REQUIRE(lease);
    REQUIRE(ParsePropertyPath(lease.Value(), StringView("relativeTransform"), path));
    const ObjectHandle targets[] = {root.Value()};
    const EditItem items[] = {{path.View(), EditChangeKind::Interactive}};
    {
        TransactionScope scope(scene.editor.History(), "Drag");
        auto drag = InteractiveEdit::Begin(world.Objects(), world.Access(),
                                           {targets, items, EditOrigin::User});
        REQUIRE(drag);
        REQUIRE(drag.Value().Update(&WatchWriteLocation, &world));
        scene.merge.Tick();
        CHECK(scene.Rows(WatchLeft) == 1);
        CHECK(scene.Matches(WatchLeft));
        REQUIRE(drag.Value().Commit(&WatchWriteLocation, &world));
    }

    CHECK(scene.IsApart());
    REQUIRE(scene.editor.History().Undo());
    CHECK(scene.IsJoined());
}

} // namespace rocks::test::terrain_editor::group_watch_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
