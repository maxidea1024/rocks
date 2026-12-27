// SplineComponent를 지형에 적용하는 시험이다(Docs/Design/Terrain 8.12.7절 — 에디터 데이터 빌드):
// 높이와 비탈, 되돌리기, 올림과 내림, component의 자리, roll, 점 셋, 닫힌 spline, 칠, 거부.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <Platform/PlatformMath.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <TerrainTools/World/TerrainSplineApply.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Spline/SplineComponent.generated.h>
#include <World/Spline/SplineComponent.h>
#include <World/Spline/SplineTypes.h>

#include "TerrainSculptWorldTestSupport.h"

namespace rocks::test::terrain_sculpt_world::spline_apply_tests_file {

namespace {

constexpr int32 ApplyFlat = 32768;
constexpr int32 ApplyRoad = 40000;
// ApplyFlat과 ApplyRoad의 가운데다.
constexpr int32 ApplySlope = 36384;

// 시험 지형의 정점 (0, 0)의 World 자리다. 지형은 가운데가 원점에 오게 놓인다(z는 ApplyZ가 더한다).
constexpr Vec3d ApplyOrigin(-1050.0, -700.0, 0.0);

// 정점 간격 100, 원점 z 50인 시험 지형에서 저장 높이 height의 World z다.
double ApplyZ(int32 height) noexcept {
    return SculptScene::OriginZ + static_cast<double>(height - ApplyFlat) / 128.0 * 100.0;
}

// 곡선 계산의 반올림으로 1까지 다를 수 있다.
bool IsNear(int32 value, int32 expected) noexcept {
    return math::Abs(value - expected) <= 1;
}

// 3 × 2 component(정점 0–21 × 0–14)의 평평한 지형과 spline 하나다. 새 지형의 layer는 "Layer"다.
struct ApplyScene {
    explicit ApplyScene(bool hasLayers = false) noexcept : terrain(3, 2, false, hasLayers) {
        args.editLayer = terrain.fixture.Intern("Layer");
        args.startWidth = args.endWidth = 100.0f;
        if (!terrain.ready) {
            return;
        }

        auto actor = GetWorld().SpawnActor<Actor>();
        if (!actor) {
            return;
        }

        auto added = GetWorld().AddComponent<SplineComponent>(actor.Value());
        if (!added) {
            return;
        }

        spline = added.Value();
        ready = PlaceComponent(Transform(Quatd::Identity(), ApplyOrigin, Vec3d::One())) &&
                PartsRead(GetWorld(), terrain.guid, before);
    }

    World& GetWorld() noexcept {
        return terrain.GetWorld();
    }

    bool PlaceComponent(const Transform& placed) noexcept {
        return GetWorld()
            .With<SplineComponent>(spline,
                                   [&](SplineComponent& component) noexcept {
                                       return component.SetRelativeTransform(placed);
                                   })
            .IsOk();
    }

    // 점들을 직선으로 잇는다. 점의 x와 y는 지형의 정점 (0, 0)에서 잰 거리다.
    template <usize Count>
    void Place(const Vec3d (&points)[Count], bool isClosed = false) noexcept {
        CHECK(GetWorld().With<SplineComponent>(spline, [&](SplineComponent& component) noexcept {
            CHECK(
                component.SetSplinePoints(Span<const Vec3d>(points), SplineCoordinateSpace::Local));
            component.SetClosedLoop(isClosed);
            for (int32 index = 0; index < static_cast<int32>(Count); ++index) {
                CHECK(component.SetSplinePointType(index, SplinePointType::Linear));
            }
        }));
    }

    // y = 5를 따라 x 2.5에서 12.5로 가는 길이다.
    void PlaceRoad() noexcept {
        const Vec3d road[] = {Vec3d(250.0, 500.0, ApplyZ(ApplyRoad)),
                              Vec3d(1250.0, 500.0, ApplyZ(ApplyRoad))};
        Place(road);
    }

    Result<IntRect> Apply() noexcept {
        return ApplySplineToTerrain(GetWorld(), terrain.guid, spline, args, sink);
    }

    int32 Height(int32 x, int32 y) noexcept {
        return terrain.LayerHeight(terrain.base, x, y);
    }

    int32 Weight(const AssetId& layerInfo, int32 x, int32 y) noexcept {
        return terrain.LayerWeight(terrain.base, layerInfo, x, y);
    }

    bool HasMerge() noexcept {
        return terrain.Subsystem().HasMergeRequests(terrain.guid);
    }

    // 기록을 되돌린 지형이 처음과 같은지다.
    bool UndoRestores() noexcept {
        sink.Undo(GetWorld());
        Array<PartsValues> after(TerrainAllocator());
        return terrain.Subsystem().RequestFullMerge(terrain.guid, PartsAllKinds) &&
               terrain.MergeWeights() && PartsRead(GetWorld(), terrain.guid, after) &&
               PartsSame(before, after, true);
    }

    // expected로 거부하고 아무것도 바꾸지 않는지다.
    bool Refuses(ErrorCode expected) noexcept {
        auto applied = Apply();
        return !applied && applied.Error() == expected && IsUntouched();
    }

    // 성공이지만 아무것도 바꾸지 않는지다.
    bool DoesNothing() noexcept {
        auto applied = Apply();
        return applied && applied.Value().IsEmpty() && IsUntouched();
    }

    bool IsUntouched() noexcept {
        return sink.records.IsEmpty() && !HasMerge();
    }

    SculptScene terrain;
    TerrainSplineApplyArgs args;
    UndoSink sink;
    Array<PartsValues> before{TerrainAllocator()};
    ObjectHandle spline{};
    bool ready = false;
};

} // namespace

// 폭 안은 곡선의 높이, 비탈의 가운데는 반이다. 병합하면 지형이 되고 되돌리면 처음과 같다.
TEST(Terrain_ApplySplineShapesTerrain) {
    ApplyScene scene;
    REQUIRE(scene.ready);
    scene.PlaceRoad();
    auto applied = scene.Apply();
    REQUIRE(applied);
    CHECK((applied.Value() == IntRect(IntVec2(3, 3), IntVec2(13, 8))));
    for (int32 y = 0; y <= 14; ++y) {
        const int32 side = math::Abs(y - 5);
        const int32 wanted = side <= 1 ? ApplyRoad : (side == 2 ? ApplySlope : ApplyFlat);
        for (const int32 x : {3, 7, 12}) {
            CHECK(IsNear(scene.Height(x, y), wanted));
        }

        CHECK(scene.Height(2, y) == ApplyFlat);
        CHECK(scene.Height(13, y) == ApplyFlat);
    }

    // 정점 x 3–12, y 3–7을 가진 component는 넷이다.
    Array<ObjectHandle> requested(TerrainAllocator());
    REQUIRE(PartsTakeRequests(scene.GetWorld(), scene.terrain.guid, TerrainMergeKind::Heightmap,
                              requested));
    CHECK(requested.Size() == 4);
    REQUIRE(scene.terrain.Subsystem().RequestFullMerge(scene.terrain.guid,
                                                       TerrainMergeKind::Heightmap));
    REQUIRE(PartsMerge(scene.GetWorld(), scene.terrain.guid));
    CHECK(IsNear(scene.terrain.MergedHeight(7, 5), ApplyRoad));
    CHECK(IsNear(scene.terrain.MergedHeight(7, 7), ApplySlope));
    CHECK(scene.UndoRestores());
    CHECK(scene.terrain.logs.ToolErrors() == 0);
}

// 비탈이 없으면 두 번째 적용은 바꿀 것이 없다: 기록도 예약도 없다.
TEST(Terrain_ApplySplineTwice) {
    ApplyScene scene;
    REQUIRE(scene.ready);
    scene.PlaceRoad();
    scene.args.startWidth = scene.args.endWidth = 120.0f;
    scene.args.startSideFalloff = scene.args.endSideFalloff = 0.0f;
    auto applied = scene.Apply();
    REQUIRE(applied);
    CHECK((applied.Value() == IntRect(IntVec2(3, 4), IntVec2(13, 7))));
    CHECK(scene.Height(7, 7) == ApplyFlat);
    scene.sink.records.Clear();
    TerrainMergeBatch batch;
    CHECK(scene.terrain.Subsystem().TakeMergeRequests(scene.terrain.guid, batch));
    CHECK(scene.DoesNothing());
}

// 지형 높이를 가로지르는 비탈길이다. 올림은 높은 쪽만, 내림은 낮은 쪽만 바꾼다.
TEST(Terrain_ApplySplineRaisesAndLowers) {
    ApplyScene scene;
    REQUIRE(scene.ready);
    // x = 7.5에서 지형과 만나고 정점마다 256씩 오른다.
    const Vec3d slope[] = {Vec3d(250.0, 500.0, ApplyZ(ApplyFlat - 5 * 256)),
                           Vec3d(1250.0, 500.0, ApplyZ(ApplyFlat + 5 * 256))};
    scene.Place(slope);
    struct Case {
        bool raises;
        bool lowers;
    };

    for (const Case used : {Case{true, false}, Case{false, true}, Case{true, true}}) {
        scene.args.raisesTerrain = used.raises;
        scene.args.lowersTerrain = used.lowers;
        auto applied = scene.Apply();
        REQUIRE(applied);
        CHECK(applied.Value().min.x == (used.lowers ? 3 : 8));
        CHECK(applied.Value().max.x == (used.raises ? 13 : 8));
        for (int32 x = 3; x <= 12; ++x) {
            const bool isChanged = x >= 8 ? used.raises : used.lowers;
            const int32 curve = ApplyFlat + 256 * x - 1920;
            CHECK(IsNear(scene.Height(x, 5), isChanged ? curve : ApplyFlat));
        }

        CHECK(scene.UndoRestores());
    }

    // 둘 다 아니고 칠도 없으면 할 일이 없다.
    scene.args.raisesTerrain = scene.args.lowersTerrain = false;
    CHECK(scene.DoesNothing());
}

// component의 회전, scale, 자리를 따른다. 높이와 칠의 폭과 비탈에도 scale이 곱해진다.
TEST(Terrain_ApplySplineFollowsComponent) {
    ApplyScene scene(true);
    REQUIRE(scene.ready);
    const Vec3d line[] = {Vec3d(0.0, 0.0, 0.0), Vec3d(500.0, 0.0, 0.0)};
    scene.Place(line);
    // x = 8을 따라 y 2.5에서 12.5로 간다. 폭 1.2, 비탈 1.6 정점이다.
    const Transform placed(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion(),
                           ApplyOrigin + Vec3d(800.0, 250.0, ApplyZ(ApplyRoad)),
                           Vec3d(2.0, 2.0, 2.0));
    REQUIRE(scene.PlaceComponent(placed));
    scene.args.paintLayer = OpsRock;
    scene.args.startWidth = scene.args.endWidth = 60.0f;
    scene.args.startSideFalloff = scene.args.endSideFalloff = 80.0f;
    auto applied = scene.Apply();
    REQUIRE(applied);
    CHECK((applied.Value() == IntRect(IntVec2(6, 3), IntVec2(11, 13))));
    for (int32 x = 0; x <= 21; ++x) {
        const int32 side = math::Abs(x - 8);
        const int32 wanted = side <= 1 ? ApplyRoad : (side == 2 ? ApplySlope : ApplyFlat);
        CHECK(IsNear(scene.Height(x, 7), wanted));
        CHECK(IsNear(scene.Weight(OpsRock, x, 7), side <= 1 ? 255 : (side == 2 ? 127 : 0)));
    }

    CHECK(scene.Height(8, 2) == ApplyFlat);
    CHECK(scene.Height(8, 13) == ApplyFlat);
}

// roll은 길을 진행 방향의 축으로 기울인다.
TEST(Terrain_ApplySplineRolls) {
    ApplyScene scene;
    REQUIRE(scene.ready);
    scene.PlaceRoad();
    scene.args.startWidth = scene.args.endWidth = 200.0f;
    scene.args.startRoll = scene.args.endRoll = 30.0f;
    REQUIRE(scene.Apply());
    const int32 left = scene.Height(7, 4) - ApplyRoad;
    const int32 right = scene.Height(7, 6) - ApplyRoad;
    CHECK(IsNear(scene.Height(7, 5), ApplyRoad));
    // tan 30° × 정점 하나 = 0.577 × 128이다.
    CHECK(IsNear(math::Abs(left), 74));
    CHECK(IsNear(left, -right));
}

// 점이 셋이면 key 1에서 끝 폭이 되고 key 2에서 시작 폭으로 되돌아온다(UE).
TEST(Terrain_ApplySplineWidthReturns) {
    ApplyScene scene;
    REQUIRE(scene.ready);
    const Vec3d road[] = {Vec3d(50.0, 700.0, ApplyZ(ApplyRoad)),
                          Vec3d(1050.0, 700.0, ApplyZ(ApplyRoad)),
                          Vec3d(2050.0, 700.0, ApplyZ(ApplyRoad))};
    scene.Place(road);
    scene.args.startWidth = 60.0f;
    scene.args.endWidth = 260.0f;
    scene.args.startSideFalloff = scene.args.endSideFalloff = 0.0f;
    REQUIRE(scene.Apply());
    for (const int32 x : {1, 10, 20}) {
        const bool isWide = x == 10;
        CHECK(IsNear(scene.Height(x, 7), ApplyRoad));
        CHECK(IsNear(scene.Height(x, 5), isWide ? ApplyRoad : ApplyFlat));
        CHECK(IsNear(scene.Height(x, 9), isWide ? ApplyRoad : ApplyFlat));
    }
}

// 닫힌 spline의 마지막 점에서 첫 점으로 돌아가는 구간은 그리지 않는다(UE).
TEST(Terrain_ApplySplineLeavesLoopOpen) {
    ApplyScene scene;
    REQUIRE(scene.ready);
    const double z = ApplyZ(ApplyRoad);
    const Vec3d corner[] = {Vec3d(250.0, 250.0, z), Vec3d(1250.0, 250.0, z),
                            Vec3d(1250.0, 1250.0, z)};
    scene.Place(corner, true);
    scene.args.startWidth = scene.args.endWidth = 80.0f;
    scene.args.startSideFalloff = scene.args.endSideFalloff = 0.0f;
    REQUIRE(scene.Apply());
    CHECK(IsNear(scene.Height(7, 2), ApplyRoad));
    CHECK(IsNear(scene.Height(12, 7), ApplyRoad));
    // 돌아가는 구간은 이 정점들을 지난다.
    CHECK(scene.Height(6, 6) == ApplyFlat);
    CHECK(scene.Height(7, 7) == ApplyFlat);
}

// 지형 밖으로 나간 부분은 자르고, 전부 밖이면 아무것도 바꾸지 않는다.
TEST(Terrain_ApplySplineOutsideTerrain) {
    ApplyScene scene;
    REQUIRE(scene.ready);
    const double z = ApplyZ(ApplyRoad);
    const Vec3d crossing[] = {Vec3d(-750.0, 0.0, z), Vec3d(350.0, 0.0, z)};
    scene.Place(crossing);
    auto applied = scene.Apply();
    REQUIRE(applied);
    CHECK((applied.Value() == IntRect(IntVec2(0, 0), IntVec2(4, 3))));
    CHECK(IsNear(scene.Height(0, 0), ApplyRoad));
    CHECK(IsNear(scene.Height(0, 2), ApplySlope));
    CHECK(scene.UndoRestores());

    for (const double y : {-5000.0, 5000.0}) {
        const Vec3d away[] = {Vec3d(250.0, y, z), Vec3d(1250.0, y, z)};
        scene.Place(away);
        CHECK(scene.DoesNothing());
    }
}

// 칠은 높이와 같은 폭과 비탈로 255까지 올린다. 올림과 내림을 모두 끄면 칠만 한다.
TEST(Terrain_ApplySplinePaints) {
    ApplyScene scene(true);
    REQUIRE(scene.ready);
    scene.PlaceRoad();
    scene.args.raisesTerrain = scene.args.lowersTerrain = false;
    for (const AssetId& layerInfo : {OpsRock, EngineTerrainHoleLayerId}) {
        scene.args.paintLayer = layerInfo;
        auto applied = scene.Apply();
        REQUIRE(applied);
        CHECK((applied.Value() == IntRect(IntVec2(3, 3), IntVec2(13, 8))));
        CHECK(scene.Weight(layerInfo, 7, 5) == 255);
        CHECK(scene.Weight(layerInfo, 7, 4) == 255);
        CHECK(IsNear(scene.Weight(layerInfo, 7, 7), 127));
        CHECK(scene.Weight(layerInfo, 7, 9) == 0);
        CHECK(scene.Height(7, 5) == ApplyFlat);
        CHECK(scene.Weight(OpsGrass, 7, 5) == 0);
        Array<ObjectHandle> requested(TerrainAllocator());
        CHECK(PartsTakeRequests(scene.GetWorld(), scene.terrain.guid, TerrainMergeKind::Weightmap,
                                requested));
        CHECK(requested.Size() == 4);
        CHECK(scene.UndoRestores());
    }

    // 높이와 칠을 함께 바꾸면 결과는 둘을 합친 사각형이다.
    scene.args.paintLayer = OpsRock;
    scene.args.raisesTerrain = true;
    auto both = scene.Apply();
    REQUIRE(both);
    CHECK((both.Value() == IntRect(IntVec2(3, 3), IntVec2(13, 8))));
    CHECK(IsNear(scene.Height(7, 5), ApplyRoad));
    CHECK(scene.Weight(OpsRock, 7, 5) == 255);
    CHECK(scene.UndoRestores());

    // 지형의 목록에 없는 layer info는 거부한다.
    scene.args.paintLayer = OpsSand;
    CHECK(scene.Refuses(ErrorCode::InvalidArgument));
    CHECK(scene.terrain.logs.ToolErrors() == 0);
}

TEST(Terrain_ApplySplineRefusesArgs) {
    ApplyScene scene;
    REQUIRE(scene.ready);
    scene.PlaceRoad();
    const TerrainSplineApplyArgs good = scene.args;
    CHECK(good.IsValid());
    const float notNumber = platform::PlatformMath::QuietNaN<float>();
    for (float TerrainSplineApplyArgs::* const distance :
         {&TerrainSplineApplyArgs::startWidth, &TerrainSplineApplyArgs::endWidth,
          &TerrainSplineApplyArgs::startSideFalloff, &TerrainSplineApplyArgs::endSideFalloff}) {
        for (const float value : {-1.0f, notNumber}) {
            scene.args = good;
            scene.args.*distance = value;
            CHECK(scene.Refuses(ErrorCode::InvalidArgument));
        }
    }

    for (float TerrainSplineApplyArgs::* const roll :
         {&TerrainSplineApplyArgs::startRoll, &TerrainSplineApplyArgs::endRoll}) {
        scene.args = good;
        scene.args.*roll = notNumber;
        CHECK(scene.Refuses(ErrorCode::InvalidArgument));
    }

    // 뒤의 것은 점이 너무 많다.
    for (const int32 subdivisions : {0, 2000000}) {
        scene.args = good;
        scene.args.subdivisions = subdivisions;
        CHECK(scene.Refuses(ErrorCode::InvalidArgument));
    }

    CHECK(scene.terrain.logs.ToolErrors() == 0);
}

TEST(Terrain_ApplySplineRefusesTargets) {
    ApplyScene scene;
    REQUIRE(scene.ready);
    scene.PlaceRoad();
    World& world = scene.GetWorld();
    const ObjectHandle owner = scene.terrain.owner;
    const Guid base = scene.terrain.base;
    auto unknown = ApplySplineToTerrain(world, Guid{3, 4}, scene.spline, scene.args, scene.sink);
    CHECK(!unknown && unknown.Error() == ErrorCode::NotFound);
    REQUIRE(SetTerrainEditLayerLocked(world, owner, base, true));
    CHECK(scene.Refuses(ErrorCode::PermissionDenied));
    REQUIRE(SetTerrainEditLayerLocked(world, owner, base, false));
    for (const ObjectHandle other : {ObjectHandle{}, owner}) {
        auto applied =
            ApplySplineToTerrain(world, scene.terrain.guid, other, scene.args, scene.sink);
        CHECK(!applied);
        CHECK(scene.IsUntouched());
    }

    CHECK(scene.terrain.logs.ToolErrors() == 0);
    scene.args.editLayer = scene.terrain.fixture.Intern("Roads");
    CHECK(scene.Refuses(ErrorCode::NotFound));
    CHECK(scene.terrain.logs.ToolErrors() == 1);
}

// 이름이 같은 layer가 여럿이면 가장 아래에 쓴다(UE). spline layer와 숨긴 layer에는 쓰지 않는다.
// 다른 편집이 진행 중이면 Busy다.
TEST(Terrain_ApplySplineChoosesLayer) {
    OpsScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    auto spline = world.AddComponent<SplineComponent>(actor.Value());
    REQUIRE(spline);
    // 정점 간격 1, 높이 1이 128 단위인 지형이다.
    const Vec3d road[] = {Vec3d(9.5, 20.0, 20.0), Vec3d(30.5, 20.0, 20.0)};
    REQUIRE(world.With<SplineComponent>(spline.Value(), [&](SplineComponent& component) noexcept {
        return component.SetSplinePoints(Span<const Vec3d>(road), SplineCoordinateSpace::Local);
    }));
    UndoSink sink;
    TerrainSplineApplyArgs args;
    args.startWidth = args.endWidth = 2.5f;
    args.startSideFalloff = args.endSideFalloff = 0.0f;
    args.editLayer = scene.fixture.Intern("Splines");
    const auto denied = [&]() noexcept {
        auto applied = ApplySplineToTerrain(world, OpsTerrainGuid(), spline.Value(), args, sink);
        return !applied && applied.Error() == ErrorCode::PermissionDenied &&
               sink.records.IsEmpty() && !scene.HasMerge();
    };
    CHECK(denied());

    args.editLayer = scene.fixture.Intern("Upper");
    scene.ChangeLayer(OpsUpper, [](TerrainEditLayer& layer) noexcept { layer.visible = false; });
    CHECK(denied());

    args.editLayer = scene.fixture.Intern("Base");
    scene.ChangeLayer(OpsUpper, [&](TerrainEditLayer& layer) noexcept {
        layer.visible = true;
        layer.name = args.editLayer;
    });
    const Guid heightAlphaField = OpsLayerField("heightAlpha");
    const PathStep steps[] = {{heightAlphaField}};
    const ObjectHandle targets[] = {scene.layers[OpsUpper]};
    const EditItem items[] = {
        {PropertyPath{Span<const PathStep>(steps)}, EditChangeKind::Interactive}};
    auto edit =
        InteractiveEdit::Begin(world.Objects(), world.Access(), {targets, items, EditOrigin::Tool});
    REQUIRE(edit);
    auto busy = ApplySplineToTerrain(world, OpsTerrainGuid(), spline.Value(), args, sink);
    CHECK(!busy && busy.Error() == ErrorCode::Busy);
    REQUIRE(edit.Value().Cancel());
    CHECK(sink.records.IsEmpty() && !scene.HasMerge());
    auto applied = ApplySplineToTerrain(world, OpsTerrainGuid(), spline.Value(), args, sink);
    REQUIRE(applied);
    CHECK((applied.Value() == IntRect(IntVec2(10, 18), IntVec2(31, 23))));
    constexpr usize Middle = static_cast<usize>(20) * OpsSide + 20;
    CHECK(IsNear(scene.Entry(scene.component, OpsBase).heights[Middle], ApplyFlat + 20 * 128));
    CHECK(OpsAllHeights(scene.Entry(scene.component, OpsUpper), OpsUpperHeight));
}

} // namespace rocks::test::terrain_sculpt_world::spline_apply_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
