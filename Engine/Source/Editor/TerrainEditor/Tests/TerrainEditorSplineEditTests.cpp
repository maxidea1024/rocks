// spline 조작의 undo 시험이다(Docs/Design/Terrain 8.12.4절, 8.12.8절 — 에디터 데이터 빌드): 만들기,
// 나누기, 지우기의 undo와 redo, 지형이 따라오는지, 접선 길이의 끌기.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <Object/TypeLease.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TerrainTools/Spline/TerrainSplineEdit.h>
#include <TestSupport/Test.h>

#include "../../../Developer/TerrainTools/Tests/TerrainSplineUpdateTestSupport.h"
#include "TerrainEditorTestSupport.h"

namespace rocks::test::terrain_editor::spline_edit_tests_file {

using namespace rocks::test::terrain_spline;
using editor::TransactionScope;

namespace {

constexpr double SplineUndoRow = 30.0;
constexpr double SplineUndoHeight = 100.0;
constexpr usize SplineUndoCenter = usize{30} * OpsSide + 30;
constexpr float SplineUndoLength = 12.0f;

// spline이 없는 지형에 처리기를 단 장면이다.
struct SplineUndoScene {
    SplineUndoScene() noexcept
        : merge(editor.GetWorld(), editor.History(), paint, TerrainTestCollision(), modulation) {
        ready = editor.ready && merge.Attach().IsOk();
    }

    World& GetWorld() noexcept {
        return editor.GetWorld();
    }

    // change로 고친 묶음을 Transaction 하나로 쓴다.
    template <class Change>
    bool Edit(StringView title, const Change& change) noexcept {
        TransactionScope scope(editor.History(), title);
        auto opened = TerrainSplineEdit::Open(GetWorld(), editor.scene.owner);
        if (!opened || !change(opened.Value())) {
            return false;
        }

        TerrainEditorChangeSink sink(editor.History(), GetWorld());
        if (!sink.BeginOperation()) {
            return false;
        }

        auto applied = opened.Value().Apply(sink);
        sink.EndOperation();
        return applied && applied.Value();
    }

    // x가 10에서 50으로 가는 도로를 놓는다.
    bool AddRoad() noexcept {
        return Edit("Add Points", [](TerrainSplineEdit& edit) noexcept {
            TerrainSplinePointValues values;
            values.width = UpdateHalfWidth;
            values.sideFalloff = UpdateFalloff;
            values.endFalloff = 0.0f;
            values.location = Vec3d(10.0, SplineUndoRow, SplineUndoHeight);
            auto start = edit.AddPoint(values);
            values.location.x = 50.0;
            auto end = edit.AddPoint(values);
            return start && end && edit.Join(start.Value(), end.Value()).IsOk();
        });
    }

    // 지금 spline의 값 사본이다.
    TerrainSplineNetwork Network() noexcept {
        TerrainSplineNetwork network;
        auto opened = TerrainSplineEdit::Open(GetWorld(), editor.scene.owner);
        CHECK(opened && network.TryCopyFrom(opened.Value().Network()));
        return network;
    }

    ObjectHandle SegmentAt(uint32 segment) noexcept {
        auto opened = TerrainSplineEdit::Open(GetWorld(), editor.scene.owner);
        CHECK(opened);
        return opened ? opened.Value().SegmentAt(segment) : ObjectHandle{};
    }

    // 가운데 정점이 도로의 높이인지다.
    bool IsRaised() noexcept {
        const TerrainEditLayerData layer = editor.scene.Entry(editor.scene.component, OpsSplines);
        return layer.heightAlpha.Size() == OpsVertices &&
               IsSplineHeight(layer.heights[SplineUndoCenter], SplineUndoHeight);
    }

    bool IsQuiet() noexcept {
        return editor.scene.logs.ToolErrors() == 0 && editor.EditorErrors() == 0 &&
               editor.BackendWarnings() == 0;
    }

    EditorScene editor;
    OpsNoPaintLayers paint;
    UpdateModulation modulation;
    TerrainEditorMerge merge;
    bool ready = false;
};

struct SplineUndoTangent {
    World* world = nullptr;
    float length = 0.0f;
};

EditWrite SplineUndoWrite(void* user, ObjectHandle object, uint32) noexcept {
    const auto& tangent = *static_cast<SplineUndoTangent*>(user);
    EditWrite result;
    auto written = tangent.world->With<TerrainSplineSegment>(
        object, [&](TerrainSplineSegment& segment) noexcept {
            result.changed = segment.start.tangentLength != tangent.length;
            segment.start.tangentLength = tangent.length;
            result.state = EditWriteState::Written;
        });
    if (!written) {
        result.error = written.Error();
    }

    return result;
}

} // namespace

// 첫 점은 component까지 만든다. 조작 하나가 undo 하나고, undo와 redo 뒤에 지형이 따라온다.
TEST(TerrainEditor_SplineEditUndoesCreation) {
    SplineUndoScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.AddRoad());
    scene.merge.Tick();
    CHECK(scene.IsRaised());
    CHECK(scene.editor.History().UndoCount() == 1);
    const TerrainSplineNetwork made = scene.Network();
    CHECK(made.points.Size() == 2 && made.segments.Size() == 1);

    REQUIRE(scene.editor.History().Undo());
    scene.merge.Tick();
    CHECK(!scene.IsRaised() && scene.Network().points.IsEmpty());
    CHECK(TerrainSplinesComponent::Find(scene.GetWorld(), scene.editor.scene.owner).IsNull());
    REQUIRE(scene.editor.History().Redo());
    scene.merge.Tick();
    CHECK(scene.IsRaised() && scene.Network().IsSame(made));
    CHECK(scene.IsQuiet());
}

// 나누기와 잇는 지우기는 undo하면 값과 객체의 이음까지 처음과 같다.
TEST(TerrainEditor_SplineEditUndoesSplitAndDelete) {
    SplineUndoScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.AddRoad());
    const TerrainSplineNetwork whole = scene.Network();
    REQUIRE(scene.Edit("Split", [](TerrainSplineEdit& edit) noexcept {
        return edit.Split(0, Vec3d(30.0, SplineUndoRow, SplineUndoHeight)).IsOk();
    }));
    const TerrainSplineNetwork divided = scene.Network();
    REQUIRE(divided.points.Size() == 3 && divided.segments.Size() == 2);
    REQUIRE(scene.Edit("Delete", [](TerrainSplineEdit& edit) noexcept {
        return edit.DeletePoint(2, true, false).IsOk();
    }));
    const TerrainSplineNetwork joined = scene.Network();
    CHECK(joined.points.Size() == 2 && joined.segments.Size() == 1);
    CHECK(joined.segments[0].startPoint == 0 && joined.segments[0].endPoint == 1);

    editor::TransactionHistory& history = scene.editor.History();
    REQUIRE(history.Undo());
    CHECK(scene.Network().IsSame(divided));
    REQUIRE(history.Undo());
    CHECK(scene.Network().IsSame(whole));
    REQUIRE(history.Redo());
    CHECK(scene.Network().IsSame(divided));
    REQUIRE(history.Redo());
    CHECK(scene.Network().IsSame(joined));
    CHECK(scene.IsRaised() && scene.IsQuiet());
}

// 접선 길이는 점의 참조와 한 필드다. 끌기의 취소와 undo는 길이만 되돌리고 이음을 지킨다.
TEST(TerrainEditor_SplineTangentDrag) {
    SplineUndoScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.AddRoad());
    World& world = scene.GetWorld();
    const TerrainSplineNetwork before = scene.Network();
    const ObjectHandle segments[] = {scene.SegmentAt(0)};
    PropertyPathBuffer path;
    {
        auto lease = world.Objects().Types().Acquire(ObjectTypeIdOf<TerrainSplineSegment>());
        REQUIRE(lease);
        REQUIRE(ParsePropertyPath(lease.Value(), "start.tangentLength", path));
    }

    SplineUndoTangent tangent{&world, SplineUndoLength};
    const EditItem items[] = {{path.View(), EditChangeKind::Interactive}};
    for (const bool isCommitted : {false, true}) {
        TransactionScope scope(scene.editor.History(), "Drag Tangent");
        auto drag = InteractiveEdit::Begin(world.Objects(), world.Access(),
                                           {segments, items, EditOrigin::Tool});
        REQUIRE(drag);
        REQUIRE(drag.Value().Update(&SplineUndoWrite, &tangent));
        CHECK(scene.Network().segments[0].startTangentLength == SplineUndoLength);
        if (isCommitted) {
            REQUIRE(drag.Value().Commit(&SplineUndoWrite, &tangent));
        } else {
            REQUIRE(drag.Value().Cancel());
            CHECK(scene.Network().IsSame(before));
        }
    }

    const TerrainSplineNetwork after = scene.Network();
    CHECK(after.segments[0].startTangentLength == SplineUndoLength);
    CHECK(after.segments[0].startPoint == 0 && after.segments[0].endPoint == 1);
    REQUIRE(scene.editor.History().Undo());
    CHECK(scene.Network().IsSame(before));
    REQUIRE(scene.editor.History().Redo());
    CHECK(scene.Network().IsSame(after));
    CHECK(scene.IsQuiet());
}

} // namespace rocks::test::terrain_editor::spline_edit_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
