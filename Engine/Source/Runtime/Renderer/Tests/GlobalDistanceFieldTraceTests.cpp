#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Renderer/GlobalDistanceFieldTrace.h>
#include <TestSupport/Test.h>

#include "GlobalDistanceFieldTestData.h"

// 전역 거리장 추적의 CPU 짝 시험이다(Docs/Design/Renderer 37.5d절 4): 구를 가까운 곳·먼 곳에서 쏜
// 거리, clipmap을 잇는 광선, 거리 범위, 넓힘, 치우침, 얇은 판, 흐린 투명.
using namespace rocks;
using namespace rocks::render;

namespace global_distance_field_trace_tests_file {

using namespace global_distance_field_test;

GlobalDistanceFieldRay RayFrom(const Vec3d& start, const Vec3d& direction,
                               double maxDistance) noexcept {
    GlobalDistanceFieldRay ray;
    ray.start = start;
    ray.direction = direction;
    ray.maxDistance = maxDistance;
    return ray;
}

TEST(GlobalDistanceFieldTrace_SphereNearAndFar) {
    SystemAllocator allocator;
    SurfaceField sphere(allocator);
    REQUIRE(sphere.Build(Vec3d(), 3));
    const GlobalDistanceFieldData field = sphere.Data();
    const GlobalDistanceFieldSettings settings;
    const Vec3d directions[] = {
        Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, 0.0, -1.0), Vec3d(0.6, 0.0, -0.8),
        Vec3d(0.57735026918962576, 0.57735026918962576, 0.57735026918962576)};
    // 첫 clipmap 안, 둘째 clipmap 안, 모든 clipmap 밖이다. 뒤의 둘도 첫 clipmap에 들어와 맞는다면
    // 거기서 본다.
    const struct {
        double start;
        uint32 clipmap;
    } cases[] = {{700.0, 0}, {1500.0, 1}, {3500.0, 0}};
    for (const Vec3d& direction : directions) {
        for (const auto& at : cases) {
            const GlobalDistanceFieldHit hit = TraceGlobalDistanceField(
                field, settings, RayFrom(direction * -at.start, direction, 10000.0));
            CHECK(hit.found && hit.clipmap == at.clipmap && hit.steps > 0);
            // 시작에서 voxel 하나 넘게 떨어졌으므로 voxel 반 개를 다 넓힌다.
            CHECK(math::Abs(hit.expanded - 0.5 * sphere.layout.VoxelSize(at.clipmap)) < 1.0e-9);
            CHECK(math::Abs(hit.distance - (at.start - SphereRadius - hit.expanded)) <=
                  Tolerance(sphere.layout, at.clipmap));
        }
    }

    // 구를 비껴가면 최대 거리다.
    const GlobalDistanceFieldHit miss = TraceGlobalDistanceField(
        field, settings, RayFrom(Vec3d(-700.0, 450.0, 0.0), Vec3d(1.0, 0.0, 0.0), 5000.0));
    CHECK(!miss.found && miss.distance == 5000.0 && miss.steps > 0);
}

// 가까운 clipmap의 끝에서 다음 clipmap이 이어받는다.
TEST(GlobalDistanceFieldTrace_ContinuesInTheNextClipmap) {
    SystemAllocator allocator;
    SurfaceField sphere(allocator);
    // 첫 clipmap은 X −2000…−400을 덮고 구에 닿지 않는다.
    REQUIRE(sphere.Build(Vec3d(-1200.0, 0.0, 0.0), 0));
    const GlobalDistanceFieldData field = sphere.Data();
    const GlobalDistanceFieldHit hit =
        TraceGlobalDistanceField(field, GlobalDistanceFieldSettings{},
                                 RayFrom(Vec3d(-1500.0, 0.0, 0.0), Vec3d(1.0, 0.0, 0.0), 10000.0));
    CHECK(hit.found && hit.clipmap == 1);
    CHECK(math::Abs(hit.distance - (1200.0 - hit.expanded)) <= Tolerance(sphere.layout, 1));
}

TEST(GlobalDistanceFieldTrace_DistanceLimitsAndBias) {
    SystemAllocator allocator;
    SurfaceField sphere(allocator);
    REQUIRE(sphere.Build(Vec3d(), 0));
    const GlobalDistanceFieldData field = sphere.Data();
    const GlobalDistanceFieldSettings settings;
    const Vec3d inward(-1.0, 0.0, 0.0);
    const Vec3d outward(1.0, 0.0, 0.0);

    // 표면은 400cm 앞이다.
    const Vec3d outside(700.0, 0.0, 0.0);
    CHECK(TraceGlobalDistanceField(field, settings, RayFrom(outside, inward, 430.0)).found);
    const GlobalDistanceFieldHit shortened =
        TraceGlobalDistanceField(field, settings, RayFrom(outside, inward, 350.0));
    CHECK(!shortened.found && shortened.distance == 350.0);
    GlobalDistanceFieldRay pulled = RayFrom(outside, inward, 430.0);
    pulled.endBias = 4.0;
    CHECK(!TraceGlobalDistanceField(field, settings, pulled).found);

    // 표면 바로 안에서 밖으로 나가는 광선은 자기를 맞는다. 최소 거리나 시작 치우침이 피한다.
    const Vec3d inside(290.0, 0.0, 0.0);
    const GlobalDistanceFieldHit self =
        TraceGlobalDistanceField(field, settings, RayFrom(inside, outward, 5000.0));
    CHECK(self.found && self.distance == 0.0);
    GlobalDistanceFieldRay skipped = RayFrom(inside, outward, 5000.0);
    skipped.minDistance = 40.0;
    CHECK(!TraceGlobalDistanceField(field, settings, skipped).found);
    GlobalDistanceFieldRay biased = RayFrom(inside, outward, 5000.0);
    biased.startBias = 3.0;
    CHECK(!TraceGlobalDistanceField(field, settings, biased).found);
}

// 표면을 스치는 광선은 광선 거리로 넓히면 맞고, 표면 거리로 넓히면 지나간다.
TEST(GlobalDistanceFieldTrace_ExpansionModes) {
    SystemAllocator allocator;
    SurfaceField sphere(allocator);
    REQUIRE(sphere.Build(Vec3d(), 0));
    const GlobalDistanceFieldData field = sphere.Data();
    const GlobalDistanceFieldSettings settings;
    GlobalDistanceFieldRay ray =
        RayFrom(Vec3d(0.0, 0.0, SphereRadius + 10.0), Vec3d(1.0, 0.0, 0.0), 5000.0);
    const GlobalDistanceFieldHit byRay = TraceGlobalDistanceField(field, settings, ray);
    CHECK(byRay.found && byRay.expanded > 0.0);
    ray.expandsByRayDistance = false;
    CHECK(!TraceGlobalDistanceField(field, settings, ray).found);
    // 처음의 가장 먼 거리를 주면 앞의 것과 같이 넓힌다.
    ray.initialSurfaceDistance = 1000.0;
    CHECK(TraceGlobalDistanceField(field, settings, ray).found);

    GlobalDistanceFieldSettings bare;
    bare.coveredExpandScale = 0.0f;
    ray.expandsByRayDistance = true;
    CHECK(!TraceGlobalDistanceField(field, bare, ray).found);
}

// 양면의 얇은 판은 덜 넓히고, 최소 걸음이 크면 지나칠 수 있다.
TEST(GlobalDistanceFieldTrace_ThinSurfaces) {
    SystemAllocator allocator;
    SurfaceField plate(allocator);
    plate.surface = TestSurface::Plate;
    REQUIRE(plate.Build(Vec3d(), 0));
    plate.MarkCoverage();
    const GlobalDistanceFieldData field = plate.Data();
    const GlobalDistanceFieldRay ray =
        RayFrom(Vec3d(500.0, 0.0, 0.0), Vec3d(-1.0, 0.0, 0.0), 1000.0);
    GlobalDistanceFieldSettings settings;
    settings.notCoveredMinStepScale = 1.0f;
    const GlobalDistanceFieldHit hit = TraceGlobalDistanceField(field, settings, ray);
    REQUIRE(hit.found);
    const double halfVoxel = 0.5 * plate.layout.VoxelSize(0);
    CHECK(math::Abs(hit.expanded - halfVoxel * settings.notCoveredExpandScale) < 1.0e-5);
    CHECK(math::Abs(hit.distance - (500.0 - hit.expanded)) <= Tolerance(plate.layout, 0));

    // 멀리서 온 광선은 판까지의 거리만큼 걸어 판 위에 선다. 최소 걸음이 그 거리보다 커지는
    // 가까운 자리에서 떠나야 지나친다.
    const GlobalDistanceFieldRay nearby =
        RayFrom(Vec3d(3.0 * halfVoxel, 0.0, 0.0), Vec3d(-1.0, 0.0, 0.0), 1000.0);
    CHECK(TraceGlobalDistanceField(field, settings, nearby).found);
    settings.notCoveredMinStepScale = 4.0f;
    CHECK(!TraceGlobalDistanceField(field, settings, nearby).found);
}

// 얇은 판은 문턱이 정한 비율만큼 통과하고, 두꺼운 것은 통과하지 않는다.
TEST(GlobalDistanceFieldTrace_DitheredTransparency) {
    SystemAllocator allocator;
    SurfaceField plate(allocator);
    plate.surface = TestSurface::Plate;
    REQUIRE(plate.Build(Vec3d(), 0));
    GlobalDistanceFieldSettings settings;
    settings.notCoveredMinStepScale = 1.0f;
    const auto hits = [&](float stepThreshold, float traceThreshold) noexcept {
        settings.ditheredStepThreshold = stepThreshold;
        settings.ditheredTraceThreshold = traceThreshold;
        const GlobalDistanceFieldData field = plate.Data();
        uint32 count = 0;
        for (uint32 pixel = 0; pixel < 1024; ++pixel) {
            GlobalDistanceFieldRay ray =
                RayFrom(Vec3d(500.0, 0.0, 0.0), Vec3d(-1.0, 0.0, 0.0), 1000.0);
            ray.ditheredTransparency = true;
            ray.noiseX = static_cast<float>(pixel % 32) + 0.5f;
            ray.noiseY = static_cast<float>(pixel / 32) + 0.5f;
            ray.noiseFrame = 3;
            count += TraceGlobalDistanceField(field, settings, ray).found ? 1u : 0u;
        }

        return count;
    };
    // coverage bit가 없으면 두꺼운 것으로 읽는다.
    CHECK(hits(0.5f, 0.9f) == 1024);
    plate.MarkCoverage();
    CHECK(hits(1.0f, 1.0f) == 1024);
    // 광선마다의 문턱은 그 비율만 남긴다.
    const uint32 perTrace = hits(1.0f, 0.9f);
    CHECK(perTrace > 870 && perTrace < 975);
    // 걸음마다의 문턱까지 있으면 더 통과한다.
    const uint32 both = hits(0.5f, 0.9f);
    CHECK(both > 300 && both < 720);
}

} // namespace global_distance_field_trace_tests_file
