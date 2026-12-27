#include "RaySceneTestBench.h"
#include "SplineMeshBench.h"

#include <Shared/RaySceneLayout.h>
#include <TestSupport/Test.h>

// 광선 추적 장면의 스플라인 메시 시험이다(Docs/Design/RayScene 4.10절): 표면의 갈래, 곡선이 바뀔
// 때만의 갱신, 히트의 묶음.
using namespace rocks;
using namespace rocks::render;

namespace ray_scene_spline_tests_file {

using namespace ray_scene_test;
using renderer_test::BentSpline;
using renderer_test::SplineAddOf;
using renderer_test::SplineUpdateOf;

RenderInstanceAdd WavingSplineOf(uint32 index) noexcept {
    static constexpr RenderMaterialId Waving = MaterialId(WavingMaterial);
    RenderInstanceAdd add = SplineAddOf(index, TranslationOf(0.0), BentSpline(400.0f));
    add.desc.sectionMaterials = Span<const RenderMaterialId>(&Waving, 1);
    return add;
}

void BuildAll(RayGeometryCache& cache) noexcept {
    // 목록은 다음 요청까지 그대로다.
    for (const uint32 slot : cache.Pending()) {
        cache.MarkBuilt(slot);
    }

    for (const uint32 slot : cache.Updates()) {
        cache.MarkUpdated(slot);
    }
}

// 스플라인 메시는 늘 자기 BLAS를 갖고, WPO는 정적 메시와 같은 설정을 따른다.
TEST(RaySceneInstances_SplineSurfaceFollowsTheSettings) {
    Bench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(SplineAddOf(0, TranslationOf(0.0), BentSpline(400.0f))));
    REQUIRE(bench.Add(WavingSplineOf(1)));
    const RaySceneViewDesc view = ViewAt(bench.origin);
    const auto kindOf = [&](uint32 row) noexcept {
        return RaySurfaceOf(bench.scene, row, Span<const RaySceneViewDesc>(&view, 1),
                            bench.settings);
    };
    CHECK(kindOf(0) == RaySurfaceKind::Deformed && kindOf(1) == RaySurfaceKind::Deformed);
    REQUIRE(bench.instances.Candidates().Size() == 2);
    const RayGeometry& still = bench.geometries.Slot(bench.instances.Candidates()[0].geometry);
    const RayGeometry& waving = bench.geometries.Slot(bench.instances.Candidates()[1].geometry);
    CHECK(still.deformed && still.row == 0 && !still.worldOffset && still.shape != 0);
    CHECK(waving.deformed && waving.row == 1 && waving.worldOffset && waving.shape == 0);

    bench.settings.worldOffset = RayWorldOffsetMode::Exclude;
    CHECK(kindOf(0) == RaySurfaceKind::Deformed && kindOf(1) == RaySurfaceKind::None);
    bench.settings.worldOffset = RayWorldOffsetMode::Undeformed;
    CHECK(kindOf(1) == RaySurfaceKind::Deformed);
    bench.settings.splineMeshes = false;
    CHECK(kindOf(0) == RaySurfaceKind::None && kindOf(1) == RaySurfaceKind::None);
    REQUIRE(bench.Apply());
    CHECK(bench.instances.Candidates().IsEmpty());
}

// 곡선이 그대로면 다시 쓰지 않고, 바뀌면 한 번 쓴다. 옮기기는 모양을 바꾸지 않는다.
TEST(RaySceneInstances_SplineUpdatesWhenTheCurveChanges) {
    Bench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(SplineAddOf(0, TranslationOf(0.0), BentSpline(400.0f))));
    RayGeometryCache& cache = bench.geometries;
    REQUIRE(cache.Pending().Size() == 1);
    const uint32 slot = bench.instances.Candidates()[0].geometry;
    BuildAll(cache);
    REQUIRE(bench.Apply());
    CHECK(cache.Updates().IsEmpty() && cache.IsCurrent(slot));

    const RenderInstanceTransform moved{InstanceId(0), TranslationOf(50.0), Vec3d(50.0, 0.0, 0.0)};
    SceneChangeList changes;
    changes.transforms = Span<const RenderInstanceTransform>(&moved, 1);
    REQUIRE(bench.Apply(changes));
    CHECK(cache.Updates().IsEmpty() && cache.IsCurrent(slot));

    const RenderSplineMeshUpdate bend = SplineUpdateOf(0, BentSpline(450.0f));
    changes = SceneChangeList{};
    changes.splineMeshUpdates = Span<const RenderSplineMeshUpdate>(&bend, 1);
    REQUIRE(bench.Apply(changes));
    REQUIRE(cache.Updates().Size() == 1 && cache.Updates()[0] == slot);
    CHECK(!cache.IsCurrent(slot) && bench.instances.Candidates()[0].geometry == slot);
    BuildAll(cache);
    REQUIRE(bench.Apply());
    CHECK(cache.Updates().IsEmpty() && cache.IsCurrent(slot));

    // 잃어버린 것은 곡선이 그대로여도 다시 빌드한다.
    cache.MarkLost(slot);
    REQUIRE(bench.Apply());
    REQUIRE(cache.Pending().Size() == 1 && cache.Pending()[0] == slot);
    CHECK(cache.Updates().IsEmpty() && !cache.IsCurrent(slot));
    BuildAll(cache);
    REQUIRE(bench.Apply());
    CHECK(cache.Pending().IsEmpty() && cache.IsCurrent(slot));
}

// 거울상으로 시작하는 조각만 앞면이 시계 방향이다. 곡선이 바뀌어 거울상이 되면 따라간다.
TEST(RaySceneInstances_MirroredSplinesFlipTheirFront) {
    constexpr uint32 Front = static_cast<uint32>(graphics::RayInstanceFlags::FrontCounterClockwise);
    render::RenderSplineMeshDesc scaled = BentSpline(400.0f);
    scaled.startScale = Vec2(-1.0f, 1.0f);
    render::RenderSplineMeshDesc reversed = BentSpline(400.0f);
    reversed.meshLow = 11.0f;
    reversed.meshRange = -20.0f;
    render::RenderSplineMeshDesc both = reversed;
    both.startScale = Vec2(1.0f, -1.0f);

    Bench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(SplineAddOf(0, TranslationOf(0.0), BentSpline(400.0f))));
    REQUIRE(bench.Add(SplineAddOf(1, TranslationOf(0.0), scaled)));
    REQUIRE(bench.Add(SplineAddOf(2, TranslationOf(0.0), reversed)));
    REQUIRE(bench.Add(SplineAddOf(3, TranslationOf(0.0), both)));
    REQUIRE(bench.instances.Candidates().Size() == 4);
    const auto isMirrored = [&](usize candidate) noexcept {
        const RayGeometry& geometry =
            bench.geometries.Slot(bench.instances.Candidates()[candidate].geometry);
        const bool clockwise = (bench.FlagsOf(candidate) & Front) == 0;
        CHECK(geometry.mirrored == clockwise);
        return clockwise;
    };
    CHECK(!isMirrored(0) && isMirrored(1) && isMirrored(2) && !isMirrored(3));

    // 구획 기록은 그대로이고 곡선만 바뀐다.
    const RenderSplineMeshUpdate flips[] = {SplineUpdateOf(0, scaled),
                                            SplineUpdateOf(1, BentSpline(400.0f))};
    SceneChangeList changes;
    changes.splineMeshUpdates = Span<const RenderSplineMeshUpdate>(flips, 2);
    BuildAll(bench.geometries);
    REQUIRE(bench.Apply(changes));
    CHECK(isMirrored(0) && !isMirrored(1) && isMirrored(2) && !isMirrored(3));
    CHECK(bench.geometries.Updates().Size() == 2);
}

// WPO를 평가하면 프레임마다 쓴다. 평가를 멈추면 변위 없는 모양을 한 번 쓰고 그친다.
TEST(RaySceneInstances_SplineWorldOffsetUpdatesEveryFrame) {
    Bench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(WavingSplineOf(0)));
    RayGeometryCache& cache = bench.geometries;
    const uint32 slot = bench.instances.Candidates()[0].geometry;
    BuildAll(cache);
    for (uint32 frame = 0; frame < 2; ++frame) {
        REQUIRE(bench.Apply());
        REQUIRE(cache.Updates().Size() == 1 && cache.Slot(slot).worldOffset);
        BuildAll(cache);
    }

    bench.settings.worldOffset = RayWorldOffsetMode::Undeformed;
    REQUIRE(bench.Apply());
    REQUIRE(cache.Updates().Size() == 1 && !cache.Slot(slot).worldOffset);
    BuildAll(cache);
    REQUIRE(bench.Apply());
    CHECK(cache.Updates().IsEmpty() && cache.IsCurrent(slot));
    bench.settings.worldOffset = RayWorldOffsetMode::Evaluate;
    REQUIRE(bench.Apply());
    CHECK(cache.Updates().Size() == 1 && cache.Slot(slot).worldOffset);
}

// 스플라인 메시들은 히트의 묶음 하나를 나눠 쓰고, 같은 메시의 정적 메시와는 가른다.
TEST(RaySceneInstances_SplineHitsUseTheirOwnBin) {
    Bench bench;
    REQUIRE(bench.ready);
    bench.shadesHits = true;
    REQUIRE(bench.Add(InstanceAddOf(0, TranslationOf(0.0))));
    REQUIRE(bench.Add(SplineAddOf(1, TranslationOf(0.0), BentSpline(400.0f))));
    REQUIRE(bench.Add(SplineAddOf(2, TranslationOf(0.0), BentSpline(300.0f))));
    REQUIRE(bench.instances.Candidates().Size() == 3);
    const auto binOf = [&](usize candidate) noexcept {
        return bench.instances.Records()[bench.FirstRecordOf(candidate)].y >> RayGeometryBinShift;
    };
    CHECK(binOf(0) != 0 && binOf(1) != 0 && binOf(0) != binOf(1) && binOf(1) == binOf(2));
    CHECK(!bench.hits.Bin(binOf(0) - 1).key.splineMesh);
    CHECK(bench.hits.Bin(binOf(1) - 1).key.splineMesh);
}

} // namespace ray_scene_spline_tests_file
