// 지형 spline의 길을 SplineComponent로 복사하는 시험이다(Docs/Design/Terrain 8.13.8절 — 에디터
// 데이터 빌드): 곡선을 BuildTerrainSplineCurve와 대조, 거꾸로 놓인 segment, 갈림길, 고리, 벌어진
// socket, 손상된 segment와 오류.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Math/InterpCurve.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Terrain/Splines/TerrainSplineGeometry.h>
#include <Terrain/Splines/TerrainSplineNetwork.h>
#include <Terrain/Splines/TerrainSplinePlace.h>
#include <TerrainTools/Spline/TerrainSplineComponentCopy.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Spline/SplineComponent.generated.h>
#include <World/Spline/SplineComponent.h>

#include "../../../Runtime/Terrain/Tests/TerrainSplineSocketTestSupport.h"
#include "../../../Runtime/Terrain/Tests/TerrainWorldTestSupport.h"

namespace rocks::test::terrain_spline_component_copy_tests_file {

using namespace rocks::test::terrain_spline;

namespace {

constexpr double CopyTolerance = 1.0e-3;
constexpr double CopyReach = 80.0;
constexpr int32 CopySamples = 8;

// 길에서 지나는 segment 하나다.
struct CopyStep {
    uint32 segment;
    bool isBackward = false;
};

// 회전하고 축마다 배율이 다른 지형과, 다른 자리에 돌려 놓은 spline이다.
struct CopyScene {
    CopyScene() noexcept
        : componentToWorld(Rotator<double>(5.0, 40.0, -10.0).ToQuaternion(),
                           Vec3d(300.0, -200.0, 50.0), Vec3d(1.5, 0.5, 2.0)) {
        if (!fixture.Ready()) {
            return;
        }

        World& world = *fixture.world;
        auto actor = world.SpawnActor<Actor>();
        auto added = actor ? world.AddComponent<SplineComponent>(actor.Value())
                           : Result<ObjectHandle>::Failure(actor.Error());
        if (!added) {
            return;
        }

        component = added.Value();
        ready =
            world
                .With<SplineComponent>(component,
                                       [](SplineComponent& spline) noexcept {
                                           return spline.SetRelativeTransform(Transform(
                                               Rotator<double>(-20.0, 110.0, 30.0).ToQuaternion(),
                                               Vec3d(-70.0, 20.0, 400.0), Vec3d(2.0, 2.0, 0.5)));
                                       })
                .IsOk();
    }

    uint32 AddPoint(double x, double y, double yaw) noexcept {
        TerrainSplinePointValues values;
        values.location = Vec3d(x, y, x * 0.1 + y * 0.05);
        values.rotation = Rotator<double>(8.0, yaw, 3.0);
        CHECK(network.points.TryPushBack(values));
        return static_cast<uint32>(network.points.Size() - 1);
    }

    TerrainSplineSegmentValues& Join(uint32 start, uint32 end) noexcept {
        TerrainSplineSegmentValues values;
        values.startPoint = start;
        values.endPoint = end;
        values.startTangentLength = 250.0f + 30.0f * static_cast<float>(network.segments.Size());
        values.endTangentLength = -180.0f;
        CHECK(network.segments.TryPushBack(values));
        return network.segments[network.segments.Size() - 1];
    }

    Result<void> Copy(uint32 segment) noexcept {
        return fixture.world->With<SplineComponent>(
            component, [&](SplineComponent& spline) noexcept {
                return CopyTerrainSpline(network, componentToWorld.ToMatrix(), segment, spline);
            });
    }

    // spline이 steps를 차례로 지나고, 벌어진 곳은 곧은지다. World에서 견준다.
    void Matches(Span<const CopyStep> steps, bool isClosed) noexcept {
        CHECK(
            fixture.world->With<SplineComponent>(component, [&](SplineComponent& spline) noexcept {
                CHECK(spline.IsClosedLoop() == isClosed);
                float key = 0.0f;
                Vec3d previous;
                for (usize index = 0; index < steps.Size(); ++index) {
                    const TerrainSplineSegmentValues& values =
                        network.segments[steps[index].segment];
                    InterpCurve<Vec3d> curve(TerrainAllocator());
                    CHECK(BuildTerrainSplineCurve(
                        TerrainSplineConnectionPlace(network.points[values.startPoint],
                                                     values.startSocket),
                        TerrainSplineConnectionPlace(network.points[values.endPoint],
                                                     values.endSocket),
                        values.startTangentLength, values.endTangentLength, curve));
                    const auto at = [&](float fraction) noexcept {
                        return componentToWorld.TransformPoint(
                            curve.Eval(steps[index].isBackward ? 1.0f - fraction : fraction));
                    };
                    if (index > 0 && !IsNear(previous, at(0.0f))) {
                        CHECK(IsNear(spline.LocationAtSplineInputKey(key + 0.5f,
                                                                     SplineCoordinateSpace::World),
                                     (previous + at(0.0f)) * 0.5));
                        key += 1.0f;
                    }

                    for (int32 sample = 0; sample <= CopySamples; ++sample) {
                        const float fraction =
                            static_cast<float>(sample) / static_cast<float>(CopySamples);
                        CHECK(IsNear(spline.LocationAtSplineInputKey(key + fraction,
                                                                     SplineCoordinateSpace::World),
                                     at(fraction)));
                    }

                    previous = at(1.0f);
                    key += 1.0f;
                }
            }));
    }

    int32 PointCount() noexcept {
        int32 count = 0;
        CHECK(
            fixture.world->With<SplineComponent>(component, [&](SplineComponent& spline) noexcept {
                count = spline.SplinePointCount();
            }));
        return count;
    }

    static bool IsNear(const Vec3d& value, const Vec3d& expected) noexcept {
        return (value - expected).Length() <= CopyTolerance;
    }

    TerrainTestWorld fixture;
    Transform componentToWorld;
    TerrainSplineNetwork network;
    ObjectHandle component;
    bool ready = false;
};

} // namespace

// 어느 segment에서 시작해도 같은 길이다. 거꾸로 놓인 것은 뒤집어 지난다.
TEST(TerrainTools_SplineCopyFollowsPath) {
    CopyScene scene;
    REQUIRE(scene.ready);
    for (uint32 point = 0; point < 4; ++point) {
        (void)scene.AddPoint(400.0 * point, 150.0 * (point % 2), 20.0 * point);
    }

    (void)scene.Join(1, 0);
    (void)scene.Join(1, 2);
    (void)scene.Join(3, 2);
    // 번호가 가장 작은 0을 시작에서 끝으로 지난다: 3에서 0으로 간다.
    const CopyStep steps[] = {{2}, {1, true}, {0}};
    for (uint32 segment = 0; segment < 3; ++segment) {
        REQUIRE(scene.Copy(segment));
        CHECK(scene.PointCount() == 4);
        scene.Matches(steps, false);
    }
}

// 고리는 닫힌 spline이고 가장 작은 번호가 처음이다. 갈림길을 거쳐 돌아와도 그렇다. 갈림길에서 나간
// 가지는 따로다.
TEST(TerrainTools_SplineCopyClosesLoops) {
    CopyScene scene;
    REQUIRE(scene.ready);
    (void)scene.AddPoint(0.0, 0.0, 0.0);
    (void)scene.AddPoint(500.0, 0.0, 120.0);
    (void)scene.AddPoint(250.0, 400.0, 240.0);
    (void)scene.Join(2, 0);
    (void)scene.Join(0, 1);
    (void)scene.Join(2, 1);
    const CopyStep loop[] = {{0}, {1}, {2, true}};
    for (uint32 segment = 0; segment < 3; ++segment) {
        REQUIRE(scene.Copy(segment));
        CHECK(scene.PointCount() == 3);
        scene.Matches(loop, true);
    }

    // 점 0에 가지를 단다.
    (void)scene.Join(0, scene.AddPoint(-300.0, -100.0, 10.0));
    for (uint32 segment = 0; segment < 3; ++segment) {
        REQUIRE(scene.Copy(segment));
        CHECK(scene.PointCount() == 3);
        scene.Matches(loop, true);
    }

    REQUIRE(scene.Copy(3));
    CHECK(scene.PointCount() == 2);
    const CopyStep branch[] = {{3}};
    scene.Matches(branch, false);
}

// 들어온 socket과 나가는 socket이 다른 점에서는 둘 사이를 곧게 잇는다. 고리의 처음 점도 같다.
TEST(TerrainTools_SplineCopyCrossesMeshes) {
    CopyScene scene;
    REQUIRE(scene.ready);
    (void)scene.AddPoint(0.0, 0.0, 0.0);
    (void)scene.AddPoint(600.0, 0.0, 30.0);
    (void)scene.AddPoint(300.0, 500.0, 200.0);
    REQUIRE(SetSplineTestMesh(scene.network.points[1], SplineCrossing));
    const Name west = scene.fixture.Intern("West");
    const Name east = scene.fixture.Intern("East");
    const TerrainSplineSocket in = SplineTestSocket(west, Vec3d(-CopyReach, 0.0, 0.0), 180.0);
    const TerrainSplineSocket out = SplineTestSocket(east, Vec3d(CopyReach, 0.0, 0.0));
    scene.Join(0, 1).endSocket = in;
    scene.Join(1, 2).startSocket = out;
    const CopyStep road[] = {{0}, {1}};
    REQUIRE(scene.Copy(1));
    CHECK(scene.PointCount() == 4);
    scene.Matches(road, false);

    // 벌어진 점이 고리의 처음이다.
    (void)scene.Join(2, 0);
    REQUIRE(SetSplineTestMesh(scene.network.points[0], SplineCrossing));
    scene.network.segments[0].startSocket = out;
    scene.network.segments[2].endSocket = in;
    const CopyStep loop[] = {{0}, {1}, {2}};
    REQUIRE(scene.Copy(2));
    // 메시 없는 점 2는 하나다.
    CHECK(scene.PointCount() == 5);
    scene.Matches(loop, true);
    CHECK(scene.fixture.world->With<SplineComponent>(
        scene.component, [&](SplineComponent& spline) noexcept {
            const auto first = spline.LocationAtSplineInputKey(0.0f, SplineCoordinateSpace::World);
            const auto last = spline.LocationAtSplineInputKey(4.0f, SplineCoordinateSpace::World);
            CHECK(CopyScene::IsNear(
                spline.LocationAtSplineInputKey(4.5f, SplineCoordinateSpace::World),
                (first + last) * 0.5));
        }));
}

// 손상된 segment 앞에서 멈춘다. 복사할 수 없으면 spline은 그대로다.
TEST(TerrainTools_SplineCopyRefuses) {
    CopyScene scene;
    REQUIRE(scene.ready);
    (void)scene.AddPoint(0.0, 0.0, 0.0);
    (void)scene.AddPoint(500.0, 100.0, 0.0);
    (void)scene.AddPoint(900.0, 0.0, 0.0);
    (void)scene.Join(0, 1);
    (void)scene.Join(1, TerrainSplineSegmentValues::NoPoint);
    const CopyStep steps[] = {{0}};
    REQUIRE(scene.Copy(0));
    scene.Matches(steps, false);

    CHECK(scene.Copy(1).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.Copy(2).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.Copy(NumericLimits<uint32>::Max()).Error() == ErrorCode::InvalidArgument);
    scene.network.points[2].location.x = NumericLimits<double>::Max();
    scene.network.segments[1].endPoint = 2;
    CHECK(scene.Copy(0).Error() == ErrorCode::InvalidArgument);
    scene.network.points[2].location.x = 900.0;
    scene.network.segments[1].startPoint = 2;
    CHECK(scene.Copy(1).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.PointCount() == 2);
    scene.Matches(steps, false);
}

} // namespace rocks::test::terrain_spline_component_copy_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
