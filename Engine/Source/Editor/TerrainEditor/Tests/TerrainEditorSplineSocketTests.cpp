// 점의 메시가 바뀔 때 spline 연결을 맞추는 시험이다(Docs/Design/Terrain 8.13.3절, 8.13.9절 —
// 에디터 데이터 빌드): 같은 Transaction의 기록과 undo·redo, socket 이름 고치기, 취소, 메시 에셋의
// 변경, 읽지 못한 메시, 저장 전의 처리.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <Object/TypeLease.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/Spline/TerrainSplineEdit.h>
#include <TestSupport/Test.h>

#include "../../../Developer/TerrainTools/Tests/TerrainSplineUpdateTestSupport.h"
#include "../../../Runtime/Terrain/Tests/TerrainSplineSocketTestSupport.h"
#include "TerrainEditorTestSupport.h"

namespace rocks::test::terrain_editor::spline_socket_tests_file {

using namespace rocks::test::terrain_spline;
using editor::TransactionScope;

namespace {

constexpr double SocketEditReach = 6.0;
constexpr double SocketEditMoved = 9.0;

// 쓸 메시 id나 socket 이름이다.
struct SocketEditValue {
    World* world = nullptr;
    AssetId mesh;
    Name socket;
};

EditWrite SocketEditWriteMesh(void* user, ObjectHandle object, uint32) noexcept {
    const auto& value = *static_cast<SocketEditValue*>(user);
    EditWrite result;
    auto written = value.world->With<TerrainSplinePoint>(
        object, [&](TerrainSplinePoint& point) noexcept -> Result<void> {
            result.changed = !(point.mesh.asset == value.mesh);
            return point.mesh.TryAssign(value.mesh, StringView());
        });
    result.state = written ? EditWriteState::Written : result.state;
    result.error = written ? ErrorCode::None : written.Error();
    return result;
}

EditWrite SocketEditWriteName(void* user, ObjectHandle object, uint32) noexcept {
    const auto& value = *static_cast<SocketEditValue*>(user);
    EditWrite result;
    auto written = value.world->With<TerrainSplineSegment>(
        object, [&](TerrainSplineSegment& segment) noexcept {
            result.changed = !(segment.start.socketName == value.socket);
            segment.start.socketName = value.socket;
        });
    result.state = written ? EditWriteState::Written : result.state;
    result.error = written ? ErrorCode::None : written.Error();
    return result;
}

// 점 0 (20, 30)에서 점 1 (50, 30)로 가는 도로다. 두 점에 메시가 없다. 교차로 메시에는 동쪽과
// 북쪽 socket이 있고 다리 메시에는 서쪽만 있다.
struct SocketEditScene {
    SocketEditScene() noexcept
        : merge(editor.GetWorld(), editor.History(), paint, TerrainTestCollision(), modulation,
                meshes) {
        if (!editor.ready || !merge.Attach()) {
            return;
        }

        value.world = &editor.GetWorld();
        east = editor.scene.fixture.Intern("East");
        north = editor.scene.fixture.Intern("North");
        west = editor.scene.fixture.Intern("West");
        ready = SetCrossing(SocketEditReach) && SetBridge() && AddRoad();
    }

    bool SetCrossing(double reach) noexcept {
        TerrainSplineMeshInfo info;
        return info.sockets.TryPushBack(SplineTestSocket(north, Vec3d(0.0, reach, 0.0), 90.0)) &&
               info.sockets.TryPushBack(SplineTestSocket(east, Vec3d(reach, 0.0, 0.0))) &&
               meshes.Set(SplineCrossing, Move(info));
    }

    bool SetBridge() noexcept {
        TerrainSplineMeshInfo info;
        return info.sockets.TryPushBack(
                   SplineTestSocket(west, Vec3d(-SocketEditReach, 0.0, 0.0), 180.0)) &&
               meshes.Set(SplineBridge, Move(info));
    }

    bool AddRoad() noexcept {
        auto unrecorded = editor.History().BeginUnrecorded();
        auto opened = TerrainSplineEdit::Open(editor.GetWorld(), editor.scene.owner, &meshes);
        if (!unrecorded || !opened) {
            return false;
        }

        TerrainSplineEdit& edit = opened.Value();
        TerrainSplinePointValues values;
        values.width = UpdateHalfWidth;
        values.sideFalloff = UpdateFalloff;
        values.endFalloff = 0.0f;
        values.location = Vec3d(20.0, 30.0, 100.0);
        const bool hasStart = edit.AddPoint(values).IsOk();
        values.location.x = 50.0;
        TerrainDiscardChangeSink sink;
        if (!hasStart || !edit.AddPoint(values) || !edit.Join(0, 1) || !edit.Apply(sink)) {
            return false;
        }

        point = edit.PointAt(0);
        segment = edit.SegmentAt(0);
        return true;
    }

    // object의 path를 write로 Transaction 없이 쓴다. 부르는 쪽이 연다.
    template <class T>
    bool Write(ObjectHandle object, StringView path, EditWriteFunction write) noexcept {
        World& world = editor.GetWorld();
        PropertyPathBuffer parsed;
        {
            auto lease = world.Objects().Types().Acquire(ObjectTypeIdOf<T>());
            if (!lease || !ParsePropertyPath(lease.Value(), path, parsed)) {
                return false;
            }
        }

        const ObjectHandle objects[] = {object};
        const EditItem items[] = {{parsed.View(), EditChangeKind::Committed}};
        auto edited = EditObjects(world.Objects(), world.Access(),
                                  {objects, items, EditOrigin::User}, write, &value);
        return edited && edited.Value().failed == 0;
    }

    // Inspector처럼 점의 메시를 바꾼다.
    bool SetMesh(const AssetId& mesh) noexcept {
        value.mesh = mesh;
        TransactionScope scope(editor.History(), "Set Mesh");
        return Write<TerrainSplinePoint>(point, "mesh", &SocketEditWriteMesh);
    }

    TerrainSplineNetwork Network() noexcept {
        TerrainSplineNetwork network;
        auto opened = TerrainSplineEdit::Open(editor.GetWorld(), editor.scene.owner, nullptr);
        CHECK(opened && network.TryCopyFrom(opened.Value().Network()));
        return network;
    }

    TerrainSplineSocket Socket() noexcept {
        const TerrainSplineNetwork network = Network();
        return network.segments.IsEmpty() ? TerrainSplineSocket{} : network.segments[0].startSocket;
    }

    // 오류나 기록하지 않은 쓰기의 경고가 없는지다.
    bool IsQuiet() noexcept {
        return editor.scene.logs.ToolErrors() == 0 && editor.EditorErrors() == 0 &&
               editor.BackendWarnings() == 0;
    }

    EditorScene editor;
    OpsNoPaintLayers paint;
    UpdateModulation modulation;
    TerrainFakeSplineMeshes meshes;
    TerrainEditorMerge merge;
    SocketEditValue value;
    ObjectHandle point;
    ObjectHandle segment;
    Name east;
    Name north;
    Name west;
    bool ready = false;
};

} // namespace

// 메시를 바꾸면 Transaction이 닫힐 때 socket이 골라져 있다. undo와 redo가 둘을 함께 옮긴다.
TEST(TerrainEditor_SplineMeshChangePicksSocket) {
    SocketEditScene scene;
    REQUIRE(scene.ready);
    editor::TransactionHistory& history = scene.editor.History();
    const usize undoCount = history.UndoCount();
    const TerrainSplineNetwork bare = scene.Network();
    REQUIRE(scene.SetMesh(SplineCrossing));
    CHECK(history.UndoCount() == undoCount + 1);
    const TerrainSplineNetwork crossing = scene.Network();
    CHECK(crossing.points[0].mesh->mesh.asset == SplineCrossing);
    CHECK(crossing.segments[0].startSocket ==
          SplineTestSocket(scene.east, Vec3d(SocketEditReach, 0.0, 0.0)));
    CHECK(crossing.segments[0].startTangentLength > 0.0f);

    // 이름이 없는 메시로 바꾸면 그 메시의 것이다.
    REQUIRE(scene.SetMesh(SplineBridge));
    CHECK(scene.Socket().name == scene.west);
    const TerrainSplineNetwork bridge = scene.Network();

    REQUIRE(history.Undo());
    scene.merge.Tick();
    CHECK(scene.Network().IsSame(crossing));
    REQUIRE(history.Undo());
    scene.merge.Tick();
    CHECK(scene.Network().IsSame(bare));
    REQUIRE(history.Redo());
    REQUIRE(history.Redo());
    scene.merge.Tick();
    CHECK(scene.Network().IsSame(bridge));
    CHECK(history.UndoCount() == undoCount + 2);

    // 메시를 떼면 점에 바로 붙는다.
    REQUIRE(scene.SetMesh(AssetId{}));
    CHECK(scene.Socket() == TerrainSplineSocket{});
    CHECK(scene.Network().segments[0].startTangentLength > 0.0f);
    CHECK(scene.IsQuiet());
}

// socket 이름을 고치면 숨은 자리가 따라간다. 메시에 없는 이름은 가장 좋은 것으로 바뀐다.
TEST(TerrainEditor_SplineSocketNameEdit) {
    SocketEditScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.SetMesh(SplineCrossing));
    const TerrainSplineNetwork before = scene.Network();
    const auto rename = [&](Name name) noexcept {
        scene.value.socket = name;
        TransactionScope scope(scene.editor.History(), "Set Socket");
        return scene.Write<TerrainSplineSegment>(scene.segment, "start.socketName",
                                                 &SocketEditWriteName);
    };
    REQUIRE(rename(scene.north));
    CHECK(scene.Socket() == SplineTestSocket(scene.north, Vec3d(0.0, SocketEditReach, 0.0), 90.0));
    REQUIRE(scene.editor.History().Undo());
    scene.merge.Tick();
    CHECK(scene.Network().IsSame(before));
    REQUIRE(rename(scene.west));
    CHECK(scene.Socket() == before.segments[0].startSocket);
    CHECK(scene.IsQuiet());
}

// 취소한 Transaction은 메시와 socket을 모두 되돌리고 뒤에 남기는 일이 없다.
TEST(TerrainEditor_SplineMeshChangeCancels) {
    SocketEditScene scene;
    REQUIRE(scene.ready);
    editor::TransactionHistory& history = scene.editor.History();
    const usize undoCount = history.UndoCount();
    const TerrainSplineNetwork before = scene.Network();
    {
        TransactionScope scope(history, "Set Mesh");
        scene.value.mesh = SplineCrossing;
        REQUIRE(scene.Write<TerrainSplinePoint>(scene.point, "mesh", &SocketEditWriteMesh));
        REQUIRE(scope.Cancel());
    }

    const uint32 finds = scene.meshes.Finds();
    scene.merge.Tick();
    CHECK(scene.meshes.Finds() == finds);
    CHECK(scene.Network().IsSame(before) && history.UndoCount() == undoCount);
    CHECK(scene.IsQuiet());
}

// 메시 에셋의 socket이 옮겨진 뒤에 옛 편집을 undo하거나 redo해도 연결은 메시의 지금 자리다.
TEST(TerrainEditor_SplineUndoFollowsMeshAsset) {
    SocketEditScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.SetMesh(SplineCrossing));
    scene.value.socket = scene.north;
    {
        TransactionScope scope(scene.editor.History(), "Set Socket");
        REQUIRE(scene.Write<TerrainSplineSegment>(scene.segment, "start.socketName",
                                                  &SocketEditWriteName));
    }

    REQUIRE(scene.SetCrossing(SocketEditMoved));
    const AssetId changed[] = {SplineCrossing};
    scene.merge.ReserveSplineMeshesChanged(changed);
    scene.merge.Tick();
    const TerrainSplineSocket north =
        SplineTestSocket(scene.north, Vec3d(0.0, SocketEditMoved, 0.0), 90.0);
    CHECK(scene.Socket() == north);
    editor::TransactionHistory& history = scene.editor.History();
    const usize undoCount = history.UndoCount();
    REQUIRE(history.Undo());
    scene.merge.Tick();
    CHECK(scene.Socket() == SplineTestSocket(scene.east, Vec3d(SocketEditMoved, 0.0, 0.0)));
    REQUIRE(history.Redo());
    scene.merge.Tick();
    CHECK(scene.Socket() == north);
    CHECK(history.UndoCount() == undoCount);
    CHECK(scene.IsQuiet());
}

// 메시 에셋의 socket이 옮겨지면 undo 기록 없이 숨은 자리만 새로 적는다. 다른 에셋의 변경은 보지
// 않는다.
TEST(TerrainEditor_SplineMeshAssetChange) {
    SocketEditScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.SetMesh(SplineCrossing));
    editor::TransactionHistory& history = scene.editor.History();
    const usize undoCount = history.UndoCount();
    REQUIRE(scene.SetCrossing(SocketEditMoved));
    const uint32 finds = scene.meshes.Finds();
    const AssetId other[] = {SplineBridge};
    scene.merge.ReserveSplineMeshesChanged(other);
    scene.merge.Tick();
    CHECK(scene.meshes.Finds() == finds);
    CHECK(scene.Socket().location == Vec3d(SocketEditReach, 0.0, 0.0));

    const AssetId changed[] = {SplineBridge, SplineCrossing};
    scene.merge.ReserveSplineMeshesChanged(changed);
    scene.merge.Tick();
    CHECK(scene.Socket() == SplineTestSocket(scene.east, Vec3d(SocketEditMoved, 0.0, 0.0)));
    CHECK(history.UndoCount() == undoCount);

    // 레벨을 연 때처럼 모두 본다. 읽지 못한 메시의 연결은 그대로다.
    scene.meshes.Remove(SplineCrossing);
    scene.merge.ReserveSplineMeshesChanged({});
    scene.merge.Tick();
    CHECK(scene.Socket().location == Vec3d(SocketEditMoved, 0.0, 0.0));
    REQUIRE(scene.SetCrossing(SocketEditReach));
    scene.merge.ReserveSplineMeshesChanged({});
    scene.merge.ProcessBeforeSave();
    CHECK(scene.Socket().location == Vec3d(SocketEditReach, 0.0, 0.0));
    CHECK(scene.IsQuiet());
}

} // namespace rocks::test::terrain_editor::spline_socket_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
