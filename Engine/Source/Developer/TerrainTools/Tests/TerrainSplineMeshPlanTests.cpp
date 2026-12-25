// spline에 놓을 메시의 계산 시험이다(Docs/Design/Terrain 8.13.4절, 8.13.9절): 채우는 자리를 UE 식을
// 옮긴 참조와 대조, 휜 메시의 꼭짓점이 길의 단면 위에 있음(축 여섯 쌍, 음수 배율, 기운 길),
// 이웃한 메시가 이어짐, 메시의 문제.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/InitializerList.h>
#include <Core/Math/InterpCurve.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Move.h>
#include <RenderBase/LcgFractionStream.h>
#include <Terrain/Splines/TerrainSplineGeometry.h>
#include <Terrain/Splines/TerrainSplineNetwork.h>
#include <TerrainTools/Spline/TerrainSplineMeshBoxes.h>
#include <TerrainTools/Spline/TerrainSplineMeshPlan.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Components/SplineMeshCurve.h>

#include "../../../Runtime/Terrain/Tests/TerrainSplineSocketTestSupport.h"

namespace rocks::test::terrain_spline_mesh_plan_tests_file {

using namespace rocks::test::terrain_spline;

namespace {

constexpr double PlanTolerance = 0.05;
constexpr AssetId PlanRoad{Guid{0x726f616400000000ull, 1}};
constexpr AssetId PlanCurb{Guid{0x6375726200000000ull, 2}};
constexpr AssetId PlanWall{Guid{0x77616c6c00000000ull, 3}};

// 정해 준 상자나 오류로 답한다. 모르는 메시는 NotFound다.
class PlanBoxes final : public TerrainSplineMeshBoxes {
public:
    void Set(const AssetId& mesh, const Vec3d& origin, const Vec3d& extent,
             ErrorCode error = ErrorCode::None) noexcept {
        for (Entry& entry : entries_) {
            if (entry.mesh.IsNull() || entry.mesh == mesh) {
                entry = Entry{mesh, ComponentBounds{origin, extent, extent.Length()}, error};
                return;
            }
        }

        CHECK(false);
    }

    Result<ComponentBounds> Find(const SoftObjectRef<StaticMesh>& mesh) noexcept override {
        for (const Entry& entry : entries_) {
            if (entry.mesh == mesh.asset) {
                return entry.error == ErrorCode::None
                           ? Result<ComponentBounds>::Success(entry.box)
                           : Result<ComponentBounds>::Failure(entry.error);
            }
        }

        return Result<ComponentBounds>::Failure(ErrorCode::NotFound);
    }

private:
    struct Entry {
        AssetId mesh;
        ComponentBounds box;
        ErrorCode error = ErrorCode::None;
    };

    Entry entries_[4];
};

TerrainSplineSegmentMesh PlanMesh(const AssetId& mesh) noexcept {
    TerrainSplineSegmentMesh entry(TerrainAllocator());
    CHECK(entry.mesh.TryAssign(mesh, StringView()));
    return entry;
}

// 점 둘과 segment 하나다.
struct PlanScene {
    PlanScene(const Vec3d& end, double startYaw, double endYaw, float tangent) noexcept {
        TerrainSplinePointValues point;
        point.width = 200.0f;
        point.rotation.yaw = startYaw;
        CHECK(network.points.TryPushBack(point));
        point.location = end;
        point.rotation.yaw = endYaw;
        CHECK(network.points.TryPushBack(point));
        TerrainSplineSegmentValues segment;
        segment.startPoint = 0;
        segment.endPoint = 1;
        segment.startTangentLength = tangent;
        // 끝의 접선은 점의 뒤로 나간다.
        segment.endTangentLength = -tangent;
        CHECK(network.segments.TryPushBack(segment));
    }

    void SetMeshes(TerrainSplineSegmentMeshes&& meshes) noexcept {
        auto shared = TerrainSplineShared<TerrainSplineSegmentMeshes>::Make(Move(meshes));
        CHECK(shared);
        if (shared) {
            network.segments[0].meshes = shared.Value();
        }
    }

    void SetMesh(TerrainSplineSegmentMesh&& mesh) noexcept {
        TerrainSplineSegmentMeshes meshes;
        CHECK(meshes.meshes.TryPushBack(Move(mesh)));
        SetMeshes(Move(meshes));
    }

    bool Plan() noexcept {
        return PlanTerrainSplineMeshes(network, boxes, plan).IsOk();
    }

    // 계산과 같은 곡선이다. socket은 없다.
    InterpCurve<Vec3d> Curve() const noexcept {
        InterpCurve<Vec3d> curve(TerrainAllocator());
        const TerrainSplineSegmentValues& segment = network.segments[0];
        const TerrainSplinePointValues& start = network.points[0];
        const TerrainSplinePointValues& end = network.points[1];
        CHECK(BuildTerrainSplineCurve(TerrainSplinePlace{start.location, start.rotation},
                                      TerrainSplinePlace{end.location, end.rotation},
                                      segment.startTangentLength, segment.endTangentLength, curve));
        return curve;
    }

    TerrainSplineNetwork network;
    PlanBoxes boxes;
    TerrainSplineMeshPlan plan;
};

// 번호로 고른 축의 값이다.
double& PlanAxisValue(Vec3d& value, usize axis) noexcept {
    return axis == 0 ? value.x : axis == 1 ? value.y : value.z;
}

// 메시 local 점이 놓이는 spline 좌표다.
Vec3d PlanBent(const TerrainSplineMeshPlacement& placement, const ComponentBounds& box,
               const Vec3d& point) noexcept {
    const SplineMeshCurve curve(placement.curve, Vec3d::UnitZ(), placement.forwardAxis, false, 0.0,
                                0.0, box, box);
    return placement.transform.translation + curve.DeformPoint(point);
}

bool PlanIsNear(const Vec3d& left, const Vec3d& right, double tolerance = PlanTolerance) noexcept {
    return (left - right).Length() <= tolerance;
}

// 사용할 메시의 앞 축 길이(배율 뒤)와 난수로 채운 자리들이다(UE UpdateSplinePoints의 첫 반복문).
// 폭에 맞추지 않는 메시만 다룬다.
usize PlanReferenceKeys(const InterpCurve<Vec3d>& curve, Span<const float> lengths, int32 seed,
                        float (&keys)[MaxTerrainSplineSegmentMeshes + 1],
                        usize (&picks)[MaxTerrainSplineSegmentMeshes]) noexcept {
    render::LcgFractionStream random(static_cast<uint32>(seed));
    const float total = ApproximateTerrainSplineLength(curve);
    usize count = 0;
    float key = 0.0f;
    while (key < 1.0f && count < MaxTerrainSplineSegmentMeshes) {
        const usize pick = math::Min(
            static_cast<usize>(random.NextFraction() * static_cast<float>(lengths.Size())),
            lengths.Size() - 1);
        float width = lengths[pick] / total;
        if (key + width <= 1.0f) {
            width *= lengths[pick] / ApproximateTerrainSplineLength(curve, key, key + width);
            width *= lengths[pick] / ApproximateTerrainSplineLength(curve, key, key + width);
        }

        if (count != 0 && 1.0f - key < key + width - 1.0f) {
            break;
        }

        keys[count] = key;
        picks[count] = pick;
        ++count;
        key += width;
    }

    keys[count] = key;
    return count;
}

} // namespace

// 고른 메시와 자리가 UE의 순서와 같고, 이웃한 메시는 틈 없이 이어진다.
TEST(TerrainTools_SplineMeshPlanFillsLikeReference) {
    constexpr int32 Rounds = 64;
    const AssetId ids[] = {PlanRoad, PlanCurb, PlanWall};
    RandomStream random(8134);
    for (int32 round = 0; round < Rounds; ++round) {
        PlanScene scene(SplineRandomVector(random, 3000.0) + Vec3d(4000.0, 0.0, 0.0),
                        SplineRandomBetween(random, -60.0, 60.0),
                        SplineRandomBetween(random, -60.0, 60.0),
                        static_cast<float>(SplineRandomBetween(random, 1000.0, 6000.0)));
        TerrainSplineSegmentMeshes meshes;
        float lengths[3] = {};
        for (usize index = 0; index < 3; ++index) {
            const double half = SplineRandomBetween(random, 100.0, 900.0);
            const double scale = SplineRandomBetween(random, 0.5, 1.5);
            scene.boxes.Set(ids[index], Vec3d(half, 0.0, 0.0), Vec3d(half, 100.0, 10.0));
            TerrainSplineSegmentMesh mesh = PlanMesh(ids[index]);
            mesh.scalesToWidth = false;
            mesh.scale = Vec3d(scale, 1.0, 1.0);
            lengths[index] = static_cast<float>(half * 2.0 * scale);
            REQUIRE(meshes.meshes.TryPushBack(Move(mesh)));
        }

        scene.SetMeshes(Move(meshes));
        scene.network.segments[0].randomSeed = round * 7919 - 1000;
        const InterpCurve<Vec3d> curve = scene.Curve();
        float keys[MaxTerrainSplineSegmentMeshes + 1] = {};
        usize picks[MaxTerrainSplineSegmentMeshes] = {};
        const usize count =
            PlanReferenceKeys(curve, lengths, scene.network.segments[0].randomSeed, keys, picks);
        REQUIRE(scene.Plan());
        REQUIRE(count != 0 && scene.plan.placements.Size() == count);
        CHECK(scene.plan.issues.IsEmpty() && scene.plan.keptSegments.IsEmpty());
        CHECK(!scene.plan.isWaiting);
        const float rescale = 1.0f / keys[count];
        Vec3d last = scene.network.points[0].location;
        for (usize index = 0; index < count; ++index) {
            const TerrainSplineMeshPlacement& placement = scene.plan.placements[index];
            CHECK(!placement.isPoint && placement.source == 0);
            CHECK(placement.number == index && placement.entry == picks[index]);
            const Vec3d start = placement.transform.translation + placement.curve.startPos;
            const Vec3d end = placement.transform.translation + placement.curve.endPos;
            CHECK(PlanIsNear(start, last));
            CHECK(PlanIsNear(start, curve.Eval(keys[index] * rescale)));
            CHECK(PlanIsNear(placement.curve.startPos, -placement.curve.endPos));
            last = end;
        }

        CHECK(PlanIsNear(last, scene.network.points[1].location));
    }
}

// 폭에 맞춘 메시의 옆과 위의 꼭짓점이 길의 단면 위에 있다. 상자가 축에서 벗어나 있어도 가운데가
// 맞고, 축 여섯 쌍과 뒤집은 메시, 양 끝의 기울기가 모두 같은 규칙이다.
TEST(TerrainTools_SplineMeshPlanFollowsRoad) {
    constexpr SplineMeshAxis Axes[] = {SplineMeshAxis::X, SplineMeshAxis::Y, SplineMeshAxis::Z};
    const Vec3d origin(40.0, -15.0, 25.0);
    const Vec3d extent(90.0, 60.0, 30.0);
    const Vec2d adjust(7.0, 3.0);
    for (const SplineMeshAxis forward : Axes) {
        for (const SplineMeshAxis up : Axes) {
            for (const double turn : {1.0, -1.0}) {
                if (forward == up) {
                    continue;
                }

                PlanScene scene(Vec3d(2000.0, 700.0, 300.0), 10.0, 40.0, 2200.0f);
                TerrainSplinePointValues& start = scene.network.points[0];
                TerrainSplinePointValues& end = scene.network.points[1];
                start.rotation.roll = 12.0;
                end.rotation.roll = -20.0;
                end.width = 350.0f;
                start.meshOffset = 11.0f;
                end.meshOffset = -6.0f;
                scene.boxes.Set(PlanRoad, origin, extent);
                TerrainSplineSegmentMesh mesh = PlanMesh(PlanRoad);
                mesh.forwardAxis = forward;
                mesh.upAxis = up;
                mesh.centerAdjust = adjust;
                PlanAxisValue(mesh.scale, static_cast<usize>(forward)) = turn;
                scene.SetMesh(Move(mesh));
                REQUIRE(scene.Plan());
                REQUIRE(!scene.plan.placements.IsEmpty());

                const usize side = 3 - static_cast<usize>(forward) - static_cast<usize>(up);
                // 단면의 첫째 축이 위인 메시는 옆 축이 왼쪽을 본다.
                const double sideSign =
                    static_cast<usize>(up) == (static_cast<usize>(forward) + 1) % 3 ? -1.0 : 1.0;
                const ComponentBounds box{origin, extent, extent.Length()};
                // 옆으로 across(상자 반 길이의 배수), 위로 height(cm)인 끝면의 점이다.
                const auto bent = [&](const TerrainSplineMeshPlacement& placement, bool isEnd,
                                      double across, double height) noexcept {
                    Vec3d point;
                    const double along = isEnd == (turn > 0.0) ? 1.0 : -1.0;
                    const usize forwardIndex = static_cast<usize>(forward);
                    PlanAxisValue(point, forwardIndex) =
                        origin[forwardIndex] + along * extent[forwardIndex];
                    // 옮긴 양을 빼고 재어 길의 자리를 바로 얻는다.
                    PlanAxisValue(point, side) =
                        origin[side] + sideSign * (across * extent[side] - adjust.x);
                    PlanAxisValue(point, static_cast<usize>(up)) = height - adjust.y;
                    return PlanBent(placement, box, point);
                };
                // 길의 단면은 지형을 고치는 쪽의 것이다. 위쪽은 앞 × 오른쪽이다.
                const auto check = [&](const TerrainSplineMeshPlacement& placement, bool isEnd,
                                       const TerrainSplinePointValues& at) noexcept {
                    const TerrainSplineCurvePoint road = TerrainSplinePointShape(at);
                    const Vec3d right = (road.right - road.left) * (0.5 / at.width);
                    const Vec3d roadUp = Cross(at.rotation.Vector(), right);
                    const Vec3d lift = roadUp * static_cast<double>(at.meshOffset);
                    const double scale = static_cast<double>(at.width) / extent[side];
                    CHECK(PlanIsNear(bent(placement, isEnd, 0.0, 0.0), road.center + lift));
                    CHECK(PlanIsNear(bent(placement, isEnd, 1.0, 0.0), road.right + lift));
                    CHECK(PlanIsNear(bent(placement, isEnd, -1.0, 0.0), road.left + lift));
                    CHECK(PlanIsNear(bent(placement, isEnd, 0.0, 10.0),
                                     road.center + lift + roadUp * (10.0 * scale)));
                };
                check(scene.plan.placements[0], false, start);
                check(scene.plan.placements.Last(), true, end);
                // 이웃한 메시의 단면이 만난다.
                for (usize index = 1; index < scene.plan.placements.Size(); ++index) {
                    const TerrainSplineMeshPlacement& before = scene.plan.placements[index - 1];
                    const TerrainSplineMeshPlacement& after = scene.plan.placements[index];
                    CHECK(PlanIsNear(bent(before, true, 1.0, 5.0), bent(after, false, 1.0, 5.0)));
                    CHECK(PlanIsNear(bent(before, true, -1.0, 0.0), bent(after, false, -1.0, 0.0)));
                }
            }
        }
    }
}

// No Z Scaling은 메시의 Z를 두고 X와 Y만 맞춘다. 메시의 길이도 그 배율이다.
TEST(TerrainTools_SplineMeshPlanKeepsHeight) {
    PlanScene scene(Vec3d(4000.0, 0.0, 0.0), 0.0, 0.0, 4000.0f);
    scene.boxes.Set(PlanRoad, Vec3d(), Vec3d(100.0, 100.0, 10.0));
    for (const bool keepsHeight : {false, true}) {
        TerrainSplineSegmentMesh mesh = PlanMesh(PlanRoad);
        mesh.keepsHeight = keepsHeight;
        scene.SetMesh(Move(mesh));
        REQUIRE(scene.Plan());
        // 폭 200에 맞춰 두 배가 된 길이 400의 메시 열이다.
        REQUIRE(scene.plan.placements.Size() == 10);
        for (const TerrainSplineMeshPlacement& placement : scene.plan.placements) {
            const Vec2d expected(2.0, keepsHeight ? 1.0 : 2.0);
            CHECK(placement.curve.startScale == expected && placement.curve.endScale == expected);
        }

        CHECK(PlanIsNear(scene.plan.placements[3].transform.translation, Vec3d(1400.0, 0.0, 0.0),
                         1.0));
    }
}

// 아주 짧은 메시는 스무 개를 길이에 맞춰 늘린다. 아주 긴 메시 하나는 줄인다.
TEST(TerrainTools_SplineMeshPlanLimits) {
    PlanScene scene(Vec3d(4000.0, 0.0, 0.0), 0.0, 0.0, 4000.0f);
    scene.boxes.Set(PlanRoad, Vec3d(), Vec3d(1.0, 200.0, 10.0));
    scene.SetMesh(PlanMesh(PlanRoad));
    REQUIRE(scene.Plan());
    CHECK(scene.plan.placements.Size() == MaxTerrainSplineSegmentMeshes);
    const TerrainSplineMeshPlacement& last = scene.plan.placements.Last();
    CHECK(PlanIsNear(last.transform.translation + last.curve.endPos,
                     scene.network.points[1].location));

    scene.boxes.Set(PlanRoad, Vec3d(), Vec3d(50000.0, 200.0, 10.0));
    REQUIRE(scene.Plan());
    REQUIRE(scene.plan.placements.Size() == 1);
    const SplineMeshParams& curve = scene.plan.placements[0].curve;
    CHECK(PlanIsNear(curve.endPos - curve.startPos, Vec3d(4000.0, 0.0, 0.0)));
}

// 읽지 못한 메시의 segment는 전의 것을 둔다. 읽는 중이면 기다린다. 두께가 없는 메시만 빼고
// 고른다.
TEST(TerrainTools_SplineMeshPlanReportsMeshes) {
    PlanScene scene(Vec3d(4000.0, 0.0, 0.0), 0.0, 0.0, 4000.0f);
    const auto setPair = [&]() noexcept {
        TerrainSplineSegmentMeshes meshes;
        CHECK(meshes.meshes.TryPushBack(PlanMesh(PlanWall)));
        CHECK(meshes.meshes.TryPushBack(PlanMesh(PlanRoad)));
        scene.SetMeshes(Move(meshes));
    };
    setPair();
    scene.boxes.Set(PlanRoad, Vec3d(), Vec3d(100.0, 100.0, 10.0));
    REQUIRE(scene.Plan());
    CHECK(scene.plan.placements.IsEmpty() && !scene.plan.isWaiting);
    REQUIRE(scene.plan.keptSegments.Size() == 1 && scene.plan.issues.Size() == 1);
    CHECK(scene.plan.keptSegments[0] == 0);
    CHECK(scene.plan.issues[0] ==
          (TerrainSplineMeshIssue{TerrainSplineMeshIssueKind::UnreadableMesh, PlanWall,
                                  ErrorCode::NotFound}));

    scene.boxes.Set(PlanWall, Vec3d(), Vec3d(), ErrorCode::NotReady);
    REQUIRE(scene.Plan());
    CHECK(scene.plan.placements.IsEmpty() && scene.plan.isWaiting);
    CHECK(scene.plan.keptSegments.Size() == 1 && scene.plan.issues.IsEmpty());

    // 앞 축이나 옆 축의 두께가 없다.
    for (const Vec3d& extent : {Vec3d(0.0, 100.0, 10.0), Vec3d(100.0, 0.0, 10.0)}) {
        scene.boxes.Set(PlanWall, Vec3d(), extent);
        REQUIRE(scene.Plan());
        CHECK(scene.plan.placements.Size() == 10 && !scene.plan.isWaiting);
        CHECK(scene.plan.keptSegments.IsEmpty() && scene.plan.issues.Size() == 1);
        CHECK(scene.plan.issues[0].kind == TerrainSplineMeshIssueKind::FlatMesh);
        for (const TerrainSplineMeshPlacement& placement : scene.plan.placements) {
            CHECK(placement.entry == 1);
        }
    }
}

// 쓸 수 없는 항목과 점, 폭이 없는 길은 문제로 알리지 않고 비운다. 값이 유한하지 않게 되는 메시는
// 알린다.
TEST(TerrainTools_SplineMeshPlanSkipsUnusable) {
    PlanScene scene(Vec3d(4000.0, 0.0, 0.0), 0.0, 0.0, 4000.0f);
    scene.boxes.Set(PlanRoad, Vec3d(), Vec3d(100.0, 100.0, 10.0));
    const auto isEmpty = [&]() noexcept {
        return scene.Plan() && scene.plan.placements.IsEmpty() && scene.plan.issues.IsEmpty() &&
               scene.plan.keptSegments.IsEmpty() && !scene.plan.isWaiting;
    };
    CHECK(isEmpty());
    TerrainSplineSegmentMesh sameAxes = PlanMesh(PlanRoad);
    sameAxes.upAxis = sameAxes.forwardAxis;
    scene.SetMesh(Move(sameAxes));
    CHECK(isEmpty());
    TerrainSplineSegmentMesh thin = PlanMesh(PlanRoad);
    thin.scale.y = 1.0e-5;
    scene.SetMesh(Move(thin));
    CHECK(isEmpty());
    scene.SetMesh(PlanMesh(AssetId{}));
    CHECK(isEmpty());

    scene.SetMesh(PlanMesh(PlanRoad));
    REQUIRE(scene.Plan() && !scene.plan.placements.IsEmpty());
    TerrainSplineNetwork whole;
    REQUIRE(whole.TryCopyFrom(scene.network));
    scene.network.points[1].isMissing = true;
    CHECK(isEmpty());
    scene.network.points[1] = whole.points[1];
    scene.network.points[0].width = scene.network.points[1].width = 0.0f;
    CHECK(isEmpty());
    scene.network.points[0].width = whole.points[0].width;
    REQUIRE(scene.Plan());
    CHECK(!scene.plan.placements.IsEmpty());
    scene.network.points[1] = whole.points[0];
    scene.network.segments[0].startTangentLength = 0.0f;
    scene.network.segments[0].endTangentLength = 0.0f;
    CHECK(isEmpty());

    REQUIRE(scene.network.TryCopyFrom(whole));
    TerrainSplineSegmentMesh huge = PlanMesh(PlanRoad);
    huge.centerAdjust.x = 1.0e308;
    scene.SetMesh(Move(huge));
    REQUIRE(scene.Plan());
    CHECK(scene.plan.placements.IsEmpty() && scene.plan.keptSegments.Size() == 1);
    REQUIRE(scene.plan.issues.Size() == 1);
    CHECK(scene.plan.issues[0].kind == TerrainSplineMeshIssueKind::BadPlacement);
    CHECK(scene.plan.issues[0].mesh == PlanRoad);
}

// 점의 메시는 점의 자리, 회전과 메시 배율 그대로고 segment보다 앞이다. 상자를 묻지 않는다.
TEST(TerrainTools_SplineMeshPlanPlacesPoints) {
    PlanScene scene(Vec3d(4000.0, 0.0, 0.0), 0.0, 0.0, 4000.0f);
    scene.boxes.Set(PlanRoad, Vec3d(), Vec3d(100.0, 100.0, 10.0));
    scene.SetMesh(PlanMesh(PlanRoad));
    TerrainSplinePointValues& point = scene.network.points[1];
    REQUIRE(SetSplineTestMesh(point, SplineCrossing));
    point.rotation = Rotator<double>(10.0, 90.0, 5.0);
    point.meshScale = Vec3d(2.0, 1.0, 0.5);
    REQUIRE(scene.Plan());
    REQUIRE(scene.plan.placements.Size() > 1);
    const TerrainSplineMeshPlacement& placed = scene.plan.placements[0];
    CHECK(placed.isPoint && placed.source == 1 && placed.number == 0);
    CHECK(placed.transform.translation == point.location);
    CHECK(placed.transform.scale == point.meshScale);
    const SplineReferenceAxes axes(point.rotation);
    CHECK(PlanIsNear(placed.transform.rotation.RotateVector(Vec3d::UnitX()), axes.x, 1.0e-6));
    CHECK(PlanIsNear(placed.transform.rotation.RotateVector(Vec3d::UnitZ()), axes.z, 1.0e-6));
    CHECK(!scene.plan.placements[1].isPoint);
    // 쓸 수 없는 점의 메시는 놓지 않는다.
    point.isMissing = true;
    REQUIRE(scene.Plan());
    CHECK(scene.plan.placements.IsEmpty());
}

} // namespace rocks::test::terrain_spline_mesh_plan_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
