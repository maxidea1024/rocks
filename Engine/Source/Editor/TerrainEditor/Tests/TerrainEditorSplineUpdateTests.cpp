// spline layer 갱신의 요청과 처리 시험이다(Docs/Design/Terrain 8.12.3절, 8.12.8절 — 에디터 데이터
// 빌드): 점, segment, component, layer 목록의 편집이 요청하는 것, undo와 redo, 끄는 동안의 설정,
// spline layer가 없는 지형, 실패한 갱신을 다시 하는 때와 로그.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <Object/TypeLease.h>
#include <Terrain/TerrainSettings.generated.h>
#include <Terrain/TerrainSettings.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TerrainEditor/TerrainEditorSplineUpdate.h>
#include <TerrainTools/World/TerrainCreateTargetLayer.h>
#include <TerrainTools/World/TerrainEditLayerOps.h>
#include <TerrainTools/World/TerrainTargetLayerOps.h>
#include <TestSupport/Test.h>

#include "../../../Developer/TerrainTools/Tests/TerrainSplineUpdateTestSupport.h"
#include "TerrainEditorTestSupport.h"

namespace rocks::test::terrain_editor::spline_update_tests_file {

using namespace rocks::test::terrain_spline;
using editor::TransactionHistory;
using editor::TransactionScope;

namespace {

constexpr int32 SplineEditRow = 30;
constexpr int32 SplineEditColumn = 30;
constexpr double SplineEditHeight = 100.0;
constexpr double SplineEditMoved = 40.0;
constexpr usize SplineEditCenter =
    static_cast<usize>(SplineEditRow) * OpsSide + static_cast<usize>(SplineEditColumn);
constexpr Guid SplineEditOtherGuid{0x73706c696e656f74ull, 2};
constexpr const char* SplineEditDragText =
    R"({ "Terrain": { "updateEditLayersDuringInteractiveChanges": true } })";

Vec3d SplineEditAt(double x) noexcept {
    return Vec3d(x, static_cast<double>(SplineEditRow), SplineEditHeight);
}

// 끄는 동안 병합을 켠 설정 문맥이다.
struct SplineEditSettings {
    SplineEditSettings() noexcept {
        config::ConfigContext& context = fixture.Context();
        ready = RegisterTerrainTypes(fixture.registration).IsOk() &&
                context.RegisterSettings<TerrainSettings>().IsOk() &&
                context
                    .AddLayerText(config::ConfigLayer::Engine, "Engine.json5", "Engine", "<engine>",
                                  StringView(SplineEditDragText))
                    .IsOk() &&
                context.Sync().IsOk();
    }

    rocks::test::config::ConfigFixture fixture;
    bool ready = false;
};

// 처리기를 달고 곧은 spline 하나를 놓아 지형에 반영한 장면이다.
struct SplineEditScene {
    explicit SplineEditScene(rocks::config::ConfigContext* settings = nullptr) noexcept
        : editor(OpsLayerCount, false, false, settings),
          merge(editor.GetWorld(), editor.History(), paint, TerrainTestCollision(), modulation) {
        if (!editor.ready || !merge.Attach()) {
            return;
        }

        {
            auto unrecorded = editor.History().BeginUnrecorded();
            if (!unrecorded) {
                return;
            }

            spline = AddUpdateSpline(editor.GetWorld(), editor.scene.owner, SplineEditAt(10.0),
                                     SplineEditAt(50.0));
        }

        merge.Tick();
        ready = spline.IsReady() && !IsRequested();
    }

    World& GetWorld() noexcept {
        return editor.GetWorld();
    }

    bool IsRequested() noexcept {
        return editor.scene.Subsystem().SplineRequest(OpsTerrainGuid()) != 0;
    }

    // 기록하지 않는 편집 change가 갱신을 요청하는지다. 요청은 Tick이 처리한다.
    template <class Change>
    bool Requests(Change&& change) noexcept {
        {
            auto unrecorded = editor.History().BeginUnrecorded();
            CHECK(unrecorded);
            change();
        }

        const bool isRequested = IsRequested();
        merge.Tick();
        CHECK(!IsRequested());
        return isRequested;
    }

    // object의 필드 path를 value로 바꾼다.
    template <class T>
    bool Set(ObjectHandle object, StringView path, const FieldValue& value) noexcept {
        World& world = GetWorld();
        PropertyPathBuffer parsed;
        {
            auto lease = world.Objects().Types().Acquire(ObjectTypeIdOf<T>());
            if (!lease || !ParsePropertyPath(lease.Value(), path, parsed)) {
                return false;
            }
        }

        const ObjectHandle objects[] = {object};
        auto edited = EditField(world.Objects(), world.Access(), objects, parsed.View(), value,
                                EditChangeKind::Committed, EditOrigin::Tool);
        return edited && edited.Value().written == 1;
    }

    bool SetPointHeight(ObjectHandle point, double height) noexcept {
        FieldValue value(editor.allocator);
        value.kind = ValueKind::Float64;
        value.float64 = height;
        return Set<TerrainSplinePoint>(point, "location.z", value);
    }

    // 두 점을 height로 옮긴다.
    bool MoveSpline(double height) noexcept {
        return SetPointHeight(spline.start, height) && SetPointHeight(spline.end, height);
    }

    template <class T>
    bool SetBool(ObjectHandle object, StringView path, bool isOn) noexcept {
        FieldValue value(editor.allocator);
        value.kind = ValueKind::Bool;
        value.boolean = isOn;
        return Set<T>(object, path, value);
    }

    // spline layer가 가운데 정점을 height로 만들었는지다.
    bool HasHeight(double height) noexcept {
        const TerrainEditLayerData layer = editor.scene.Entry(editor.scene.component, OpsSplines);
        return layer.heightAlpha.Size() == OpsVertices &&
               layer.heightAlpha[SplineEditCenter] != 0 &&
               IsSplineHeight(layer.heights[SplineEditCenter], height);
    }

    bool IsFlat() noexcept {
        return editor.scene.Entry(editor.scene.component, OpsSplines).heightAlpha.IsEmpty();
    }

    // 지형에 칠 layer Grass를 더한다.
    bool AddGrass() noexcept {
        const TerrainCreateTargetLayer layers[] = {
            {.name = editor.scene.fixture.Intern("Grass"), .layerInfo = OpsGrass}};
        return AddTerrainTargetLayers(GetWorld(), editor.scene.owner, layers).IsOk();
    }

    // segment가 Grass를 칠하게 한다. 기록하지 않는다.
    bool NameGrass() noexcept {
        auto unrecorded = editor.History().BeginUnrecorded();
        const Name grass = editor.scene.fixture.Intern("Grass");
        return unrecorded &&
               GetWorld()
                   .With<TerrainSplineSegment>(
                       spline.segment,
                       [&](TerrainSplineSegment& value) noexcept { value.layerName = grass; })
                   .IsOk() &&
               editor.scene.Subsystem().RequestSplineUpdate(OpsTerrainGuid()).IsOk();
    }

    // 지형에 칠 layer를 더하고 segment가 칠하게 한다.
    bool PaintGrass() noexcept {
        {
            auto unrecorded = editor.History().BeginUnrecorded();
            if (!unrecorded || !AddGrass()) {
                return false;
            }
        }

        return NameGrass();
    }

    bool HasGrass() noexcept {
        return OpsHasWeights(editor.scene.Entry(editor.scene.component, OpsSplines), OpsGrass);
    }

    usize IssueCount() noexcept {
        return merge.Splines().Issues(OpsTerrainGuid()).Size();
    }

    EditorScene editor;
    OpsPaintTable paint;
    UpdateModulation modulation;
    TerrainEditorMerge merge;
    UpdateSpline spline;
    bool ready = false;
};

struct SplineEditDrag {
    World* world = nullptr;
    double height = 0.0;
};

EditWrite SplineEditWrite(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    (void)objectIndex;
    const auto& drag = *static_cast<SplineEditDrag*>(user);
    EditWrite result;
    auto written =
        drag.world->With<TerrainSplinePoint>(object, [&](TerrainSplinePoint& point) noexcept {
            result.changed = point.location.z != drag.height;
            point.location.z = drag.height;
            result.state = EditWriteState::Written;
        });
    if (!written) {
        result.error = written.Error();
    }

    return result;
}

Result<InteractiveEdit> SplineEditBegin(SplineEditScene& scene, PropertyPathBuffer& path) noexcept {
    World& world = scene.GetWorld();
    {
        auto lease = world.Objects().Types().Acquire(ObjectTypeIdOf<TerrainSplinePoint>());
        if (!lease || !ParsePropertyPath(lease.Value(), "location.z", path)) {
            return Result<InteractiveEdit>::Failure(ErrorCode::InvalidArgument);
        }
    }

    const ObjectHandle objects[] = {scene.spline.start, scene.spline.end};
    const EditItem items[] = {{path.View(), EditChangeKind::Interactive}};
    return InteractiveEdit::Begin(world.Objects(), world.Access(),
                                  {objects, items, EditOrigin::Tool});
}

} // namespace

// 점을 옮기는 Transaction이 끝나면 지형이 따라와 있고, undo와 redo도 다시 계산한다. spline
// layer의 데이터는 기록하지 않으므로 undo는 점의 편집 하나다.
TEST(TerrainEditor_SplineEditUpdatesTerrain) {
    SplineEditScene scene;
    REQUIRE(scene.ready);
    CHECK(scene.HasHeight(SplineEditHeight));
    CHECK(!scene.editor.scene.HasMerge());
    {
        TransactionScope scope(scene.editor.History(), "Move Points");
        REQUIRE(scene.MoveSpline(SplineEditMoved));
        CHECK(scene.IsRequested());
    }

    CHECK(!scene.IsRequested() && !scene.editor.scene.HasMerge());
    CHECK(scene.HasHeight(SplineEditMoved));
    CHECK(scene.editor.History().UndoCount() == 1);
    REQUIRE(scene.editor.History().Undo());
    CHECK(!scene.IsRequested() && !scene.editor.scene.HasMerge());
    CHECK(scene.HasHeight(SplineEditHeight));
    REQUIRE(scene.editor.History().Redo());
    CHECK(scene.HasHeight(SplineEditMoved));

    // 취소한 Transaction도 처음으로 돌아간다.
    {
        TransactionScope scope(scene.editor.History(), "Cancelled Move");
        REQUIRE(scene.MoveSpline(SplineEditHeight));
        REQUIRE(scope.Cancel());
    }

    scene.merge.Tick();
    CHECK(scene.HasHeight(SplineEditMoved));
    CHECK(scene.editor.BackendWarnings() == 0);
    CHECK(scene.editor.EditorWarnings() == 0);
    CHECK(scene.editor.EditorErrors() == 0);
}

// 무엇이 갱신을 요청하는지다.
TEST(TerrainEditor_SplineRequestSources) {
    SplineEditScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    OpsScene& ops = scene.editor.scene;
    CHECK(scene.Requests(
        [&]() noexcept { CHECK(scene.SetPointHeight(scene.spline.start, SplineEditMoved)); }));
    CHECK(scene.Requests([&]() noexcept {
        CHECK(scene.SetBool<TerrainSplineSegment>(scene.spline.segment, "raisesTerrain", false));
    }));
    CHECK(scene.Requests([&]() noexcept {
        CHECK(
            scene.SetBool<TerrainSplinesComponent>(scene.spline.component, "absoluteScale", true));
    }));

    // 주인의 칠 layer와 edit layer 목록이다. 다른 값과 다른 layer의 값은 요청하지 않는다.
    CHECK(scene.Requests([&]() noexcept {
        const TerrainCreateTargetLayer layers[] = {
            {.name = ops.fixture.Intern("Grass"), .layerInfo = OpsGrass}};
        CHECK(AddTerrainTargetLayers(world, ops.owner, layers));
    }));
    CHECK(scene.Requests([&]() noexcept {
        CHECK(ReorderTerrainEditLayer(world, ops.owner, OpsLayerGuid(OpsUpper), 0));
    }));
    CHECK(!scene.Requests(
        [&]() noexcept { CHECK(scene.SetBool<Terrain>(ops.owner, "castShadow", false)); }));
    CHECK(!scene.Requests([&]() noexcept {
        CHECK(SetTerrainEditLayerLocked(world, ops.owner, OpsLayerGuid(OpsBase), true));
    }));

    // 칠 layer info가 바뀌면 그것을 쓰는 지형만이다.
    CHECK(!scene.Requests([&]() noexcept {
        const AssetId rock[] = {OpsRock};
        scene.merge.ReservePaintLayersChanged(rock);
    }));
    CHECK(scene.Requests([&]() noexcept {
        const AssetId grass[] = {OpsGrass};
        scene.merge.ReservePaintLayersChanged(grass);
    }));

    // component가 없어지면 지형이 평평해진다.
    REQUIRE(scene.SetBool<TerrainSplineSegment>(scene.spline.segment, "raisesTerrain", true));
    scene.merge.Tick();
    CHECK(!scene.IsFlat());
    CHECK(scene.Requests([&]() noexcept {
        CHECK(world.DestroyComponent(scene.spline.component));
        CHECK(world.Tick(1.0 / 60.0));
    }));
    CHECK(scene.IsFlat());
    CHECK(scene.editor.EditorErrors() == 0);
}

// 끄는 동안 갱신은 설정을 따른다. 꺼져 있으면 놓을 때 한 번, 켜져 있으면 끄는 동안에도 한다.
// 취소하면 처음으로 돌아간다.
TEST(TerrainEditor_SplineDragFollowsSetting) {
    SplineEditSettings settings;
    REQUIRE(settings.ready);
    for (const bool isEnabled : {false, true}) {
        SplineEditScene scene(isEnabled ? &settings.fixture.Context() : nullptr);
        REQUIRE(scene.ready);
        SplineEditDrag write{&scene.GetWorld(), SplineEditMoved};
        PropertyPathBuffer path;
        {
            TransactionScope scope(scene.editor.History(), "Drag Points");
            auto drag = SplineEditBegin(scene, path);
            REQUIRE(drag);
            REQUIRE(drag.Value().Update(&SplineEditWrite, &write));
            CHECK(scene.IsRequested() == isEnabled);
            scene.merge.Tick();
            CHECK(!scene.IsRequested());
            CHECK(scene.HasHeight(isEnabled ? SplineEditMoved : SplineEditHeight));
            REQUIRE(drag.Value().Cancel());
        }

        scene.merge.Tick();
        CHECK(!scene.IsRequested() && scene.HasHeight(SplineEditHeight));

        {
            TransactionScope scope(scene.editor.History(), "Drag Points");
            auto drag = SplineEditBegin(scene, path);
            REQUIRE(drag);
            REQUIRE(drag.Value().Update(&SplineEditWrite, &write));
            REQUIRE(drag.Value().Commit(&SplineEditWrite, &write));
        }

        scene.merge.Tick();
        CHECK(!scene.IsRequested() && scene.HasHeight(SplineEditMoved));
        REQUIRE(scene.editor.History().Undo());
        CHECK(scene.HasHeight(SplineEditHeight));
        CHECK(scene.editor.EditorErrors() == 0);
    }
}

// spline layer가 없는 지형의 요청은 버린다. layer가 생기면 다시 요청되어 그때 반영한다.
TEST(TerrainEditor_SplineRequestWithoutLayer) {
    EditorScene editor(1);
    REQUIRE(editor.ready);
    OpsNoPaintLayers paint;
    UpdateModulation modulation;
    TerrainEditorMerge merge(editor.GetWorld(), editor.History(), paint, TerrainTestCollision(),
                             modulation);
    REQUIRE(merge.Attach());
    TerrainWorldSubsystem& subsystem = editor.scene.Subsystem();
    {
        auto unrecorded = editor.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        REQUIRE(AddUpdateSpline(editor.GetWorld(), editor.scene.owner, SplineEditAt(10.0),
                                SplineEditAt(50.0))
                    .IsReady());
    }

    CHECK(subsystem.SplineRequest(OpsTerrainGuid()) != 0);
    merge.Tick();
    CHECK(subsystem.SplineRequest(OpsTerrainGuid()) == 0);
    CHECK(merge.Splines().Issues(OpsTerrainGuid()).IsEmpty());

    Guid layer;
    {
        TransactionScope scope(editor.History(), "Create Splines Layer");
        TerrainEditorChangeSink sink(editor.History(), editor.GetWorld());
        TerrainSettings settings(TerrainAllocator());
        REQUIRE(sink.BeginOperation());
        auto created =
            CreateTerrainEditLayer(editor.GetWorld(), editor.scene.owner,
                                   ObjectTypeIdOf<TerrainSplineLayer>(), Name{}, settings, sink);
        sink.EndOperation();
        REQUIRE(created);
        layer = created.Value();
    }

    CHECK(subsystem.SplineRequest(OpsTerrainGuid()) == 0);
    CHECK(editor.GetWorld().With<TerrainComponent>(
        editor.scene.component, [&](TerrainComponent& value) noexcept {
            REQUIRE(value.EditData() != nullptr);
            const TerrainEditLayerData* data = value.EditData()->FindLayer(layer);
            REQUIRE(data != nullptr && data->heights.Size() == OpsVertices);
            CHECK(IsSplineHeight(data->heights[SplineEditCenter], SplineEditHeight));
        }));
    CHECK(editor.EditorErrors() == 0);
}

// 변조를 읽지 못한 갱신은 요청이 남고, 저장이나 Collapse, 새 요청이 다시 한다. 프레임마다 다시
// 하지 않고, 같은 문제는 로그에 한 번만 남긴다.
TEST(TerrainEditor_SplineFailureWaits) {
    SplineEditScene scene;
    REQUIRE(scene.ready);
    scene.modulation.error = ErrorCode::NotFound;
    REQUIRE(scene.PaintGrass());
    scene.merge.Tick();
    CHECK(scene.IsRequested());
    CHECK(scene.modulation.calls == 1 && scene.IssueCount() == 1);
    CHECK(scene.editor.EditorErrors() == 1);
    scene.merge.Tick();
    CHECK(scene.modulation.calls == 1);

    auto refused = scene.merge.FinishSplineUpdate(OpsTerrainGuid());
    CHECK(!refused && refused.Error() == ErrorCode::DependencyFailed);
    CHECK(scene.modulation.calls == 2 && scene.IsRequested());
    scene.merge.ProcessBeforeSave();
    CHECK(scene.modulation.calls == 3 && scene.IsRequested());
    CHECK(scene.editor.EditorErrors() == 1);

    // 새 요청은 바로 한다.
    REQUIRE(scene.editor.scene.Subsystem().RequestSplineUpdate(OpsTerrainGuid()));
    scene.merge.Tick();
    CHECK(scene.modulation.calls == 4);

    scene.modulation.error = ErrorCode::None;
    REQUIRE(scene.merge.FinishSplineUpdate(OpsTerrainGuid()));
    CHECK(!scene.IsRequested() && scene.IssueCount() == 0);
    CHECK(scene.HasGrass());

    // 고쳐진 문제가 다시 생기면 다시 남긴다.
    scene.modulation.error = ErrorCode::NotFound;
    REQUIRE(scene.editor.scene.Subsystem().RequestSplineUpdate(OpsTerrainGuid()));
    scene.merge.Tick();
    CHECK(scene.editor.EditorErrors() == 2);
    // 읽지 못해도 칠은 그대로다.
    CHECK(scene.HasGrass());
}

// 갱신 자체가 실패하면 요청이 남고 프레임마다 다시 하지 않는다. 다른 지형의 실패는 이 지형의
// Collapse를 막지 않는다.
TEST(TerrainEditor_SplineBrokenTerrainWaits) {
    SplineEditScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    TerrainWorldSubsystem& subsystem = scene.editor.scene.Subsystem();
    OpsSpawned other;
    TerrainEditLayerData kept;
    {
        auto unrecorded = scene.editor.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        REQUIRE(OpsSpawnTerrain(world, scene.editor.scene.fixture.names, OpsLayerCount, false, {},
                                other, SplineEditOtherGuid));
        REQUIRE(
            AddUpdateSpline(world, other.owner, SplineEditAt(10.0), SplineEditAt(50.0)).IsReady());
        // component가 layer 하나의 데이터를 잃어 지형의 편집을 열 수 없다.
        REQUIRE(
            world.With<TerrainComponent>(other.component, [&](TerrainComponent& value) noexcept {
                REQUIRE(value.EditData() != nullptr);
                auto removed = value.EditData()->TryRemoveLayer(OpsLayerGuid(OpsSplines));
                REQUIRE(removed);
                kept = Move(removed.Value());
            }));
    }

    CHECK(subsystem.SplineRequest(SplineEditOtherGuid) != 0);
    scene.merge.Tick();
    CHECK(subsystem.SplineRequest(SplineEditOtherGuid) != 0);
    const uint32 errors = scene.editor.EditorErrors();
    CHECK(errors > 0);
    CHECK(scene.merge.Splines().HasFailed(SplineEditOtherGuid));
    CHECK(!scene.merge.Splines().HasFailed(OpsTerrainGuid()));
    scene.merge.Tick();
    CHECK(scene.editor.EditorErrors() == errors);

    REQUIRE(scene.MoveSpline(SplineEditMoved));
    REQUIRE(subsystem.RequestSplineUpdate(OpsTerrainGuid()));
    CHECK(!scene.merge.FinishSplineUpdate(SplineEditOtherGuid));
    CHECK(scene.HasHeight(SplineEditMoved));
    REQUIRE(subsystem.RequestSplineUpdate(OpsTerrainGuid()));
    REQUIRE(scene.merge.FinishSplineUpdate(OpsTerrainGuid()));
    CHECK(!scene.IsRequested());
    CHECK(subsystem.SplineRequest(SplineEditOtherGuid) != 0);

    // 고친 뒤의 새 요청은 한다.
    REQUIRE(world.With<TerrainComponent>(other.component, [&](TerrainComponent& value) noexcept {
        CHECK(value.EditData()->TryInsertLayer(OpsSplines, Move(kept)));
    }));
    REQUIRE(subsystem.RequestSplineUpdate(SplineEditOtherGuid));
    scene.merge.Tick();
    CHECK(subsystem.SplineRequest(SplineEditOtherGuid) == 0);
    CHECK(!scene.merge.Splines().HasFailed(SplineEditOtherGuid));
}

// 칠 layer 목록과 edit layer 목록의 편집은 undo와 redo도 spline을 다시 반영한다.
TEST(TerrainEditor_SplineFollowsLayerListUndo) {
    SplineEditScene scene;
    REQUIRE(scene.ready);
    TransactionHistory& history = scene.editor.History();
    REQUIRE(scene.NameGrass());
    scene.merge.Tick();
    // 지형에 없는 칠 layer다.
    CHECK(!scene.IsRequested() && scene.IssueCount() == 1 && !scene.HasGrass());
    {
        TransactionScope scope(history, "Add Paint Layer");
        REQUIRE(scene.AddGrass());
    }

    CHECK(!scene.IsRequested() && scene.IssueCount() == 0 && scene.HasGrass());
    REQUIRE(history.Undo());
    CHECK(!scene.IsRequested() && scene.IssueCount() == 1 && !scene.HasGrass());
    REQUIRE(history.Redo());
    CHECK(!scene.IsRequested() && scene.IssueCount() == 0 && scene.HasGrass());

    // spline layer를 지운 동안 옮긴 spline은 되살아난 layer에 반영된다.
    {
        TransactionScope scope(history, "Delete Edit Layer");
        TerrainEditorChangeSink sink(history, scene.GetWorld());
        REQUIRE(sink.BeginOperation());
        const auto deleted = DeleteTerrainEditLayer(scene.GetWorld(), scene.editor.scene.owner,
                                                    OpsLayerGuid(OpsSplines), sink);
        sink.EndOperation();
        REQUIRE(deleted);
    }

    {
        auto unrecorded = history.BeginUnrecorded();
        REQUIRE(unrecorded);
        REQUIRE(scene.MoveSpline(SplineEditMoved));
    }

    scene.merge.Tick();
    CHECK(!scene.IsRequested());
    REQUIRE(history.Undo());
    CHECK(!scene.IsRequested() && scene.HasHeight(SplineEditMoved) && scene.HasGrass());
    CHECK(scene.editor.EditorErrors() == 0);
}

} // namespace rocks::test::terrain_editor::spline_update_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
