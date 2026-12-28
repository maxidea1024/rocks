#include "InstanceGroupBench.h"
#include "RaySceneTestBench.h"

#include <Base/InitializerList.h>
#include <Core/Math/BoxSphereBounds.h>
#include <Graphics/AccelerationStructure.h>
#include <Renderer/InstanceWorldMatrix.h>
#include <Renderer/RaySceneCulling.h>
#include <Renderer/RenderInstanceGroup.h>
#include <TestSupport/Test.h>

// 광선 추적 장면의 인스턴스 묶음 시험이다(Docs/Design/RayScene 4.9·4.11절): 자리마다의 인스턴스,
// chunk로 먼저 가리기, 설정과 빼는 flag.
using namespace rocks;
using namespace rocks::render;

namespace ray_scene_group_tests_file {

using namespace ray_scene_test;
using renderer_test::GroupAddOf;
using renderer_test::GroupLocal;
using renderer_test::GroupLocalAt;
using renderer_test::GroupUpdate;
using renderer_test::GroupValues;

constexpr uint32 LineSlots = 200;

// 묶음 하나를 행 0에 넣는다.
bool AddGroup(Bench& bench, GroupUpdate& update, const Mat4d& localToWorld,
              uint32 flags = PlainInstanceFlags) noexcept {
    const RenderInstanceAdd add = GroupAddOf(0, localToWorld, flags);
    return bench.Apply(renderer_test::GroupChanges(update.View(), &add));
}

// 크기와 간격이 제각각인 줄이다. 마지막 chunk는 다 차지 않고, 일곱째 자리마다 비었다.
void FillLine(GroupUpdate& update) noexcept {
    for (uint32 slot = 0; slot < LineSlots; ++slot) {
        if (slot % 7 != 3) {
            const double scale = slot % 5 == 0 ? 2.0 : 0.05 * (1 + slot % 9);
            update.Spawn(slot, GroupLocal(Mat4d::Scale(Vec3d(scale, scale, scale * 0.5)) *
                                          Mat4d::Translation(Vec3d(160.0 * slot, 30.0 * (slot % 11),
                                                                   -20.0 * (slot % 4)))));
        }
    }
}

uint32 GpuRowOfCandidate(const Bench& bench, usize index) noexcept {
    return bench.instances.Candidates()[index].idAndMask & graphics::MaxRayInstanceValue;
}

// 인스턴스마다 자기 GPU Scene 행을 갖고, BLAS와 구획 기록은 한 벌이다. 빈 자리는 없다.
TEST(RaySceneInstances_GroupsPlaceEveryInstance) {
    // 묶음은 GPU Scene 행을 chunk(64행)로 잡는다. 메시의 행은 그 뒤다.
    Bench bench(128);
    REQUIRE(bench.ready);
    GroupUpdate update(bench.allocator, InstanceId(0), GroupValues(4));
    update.Spawn(0, GroupLocalAt(0.0, 0.0, 0.0));
    update.Spawn(1, GroupLocalAt(200.0, 0.0, 0.0));
    update.Spawn(3, GroupLocalAt(400.0, 0.0, 0.0));
    REQUIRE(AddGroup(bench, update, TranslationOf(0.0)));
    REQUIRE(bench.Add(InstanceAddOf(1, TranslationOf(0.0, 300.0))));

    const uint32 first = bench.gpu.GroupRowsOf(0).first;
    const Span<const RayInstanceCandidate> candidates = bench.instances.Candidates();
    REQUIRE(candidates.Size() == 4);
    CHECK(GpuRowOfCandidate(bench, 0) == first && GpuRowOfCandidate(bench, 1) == first + 1);
    CHECK(GpuRowOfCandidate(bench, 2) == first + 3);
    CHECK(GpuRowOfCandidate(bench, 3) == bench.gpu.GpuRowOf(1));
    for (usize index = 0; index < 4; ++index) {
        // 정적 메시도 같은 BLAS를 쓴다.
        CHECK(candidates[index].geometry == candidates[0].geometry);
        CHECK(bench.MaskOf(index) == bench.MaskOf(3) && bench.FlagsOf(index) == bench.FlagsOf(3));
        CHECK((bench.FirstRecordOf(index) == bench.FirstRecordOf(0)) == (index != 3));
    }

    CHECK(!bench.geometries.Slot(candidates[0].geometry).deformed);
    REQUIRE(bench.instances.Views().Size() == 1);
    CHECK(bench.instances.Views()[0].culled == 0);

    bench.settings.instancedMeshes = false;
    REQUIRE(bench.Apply());
    CHECK(bench.instances.Candidates().Size() == 1);
}

// 켜진 WPO가 있어도 묶음은 변위 없는 모양을 나눠 쓴다.
TEST(RaySceneInstances_GroupsIgnoreWorldOffset) {
    Bench bench;
    REQUIRE(bench.ready);
    const RenderMaterialId waving = MaterialId(WavingMaterial);
    RenderInstanceAdd add = GroupAddOf(0, TranslationOf(0.0));
    add.desc.sectionMaterials = Span<const RenderMaterialId>(&waving, 1);
    GroupUpdate update(bench.allocator, InstanceId(0), GroupValues(2));
    update.Spawn(0, GroupLocalAt(0.0, 0.0, 0.0));
    update.Spawn(1, GroupLocalAt(200.0, 0.0, 0.0));
    REQUIRE(bench.Apply(renderer_test::GroupChanges(update.View(), &add)));
    REQUIRE(bench.instances.Candidates().Size() == 2);
    CHECK(!bench.geometries.Slot(bench.instances.Candidates()[0].geometry).deformed);
}

// chunk로 먼저 가려도 고른 자리는 인스턴스마다 판정한 것과 같다.
TEST(RaySceneInstances_GroupCullingMatchesEveryInstance) {
    struct Case {
        double x;
        double radius;
        double angle;
        float minimum;
        float end;
        bool pathTraced;
    };

    const Case cases[] = {
        // 거리, 크기, 둘 다, 그리기 거리(최소 거리는 끝 거리가 있을 때만), 경로 추적이다.
        {-500.0, 9000.0, 0.0, 0.0f, 0.0f, false},
        {16000.0, 5000.0, 0.0, 0.0f, 0.0f, false},
        {-500.0, 1.0e6, 1.0, 0.0f, 0.0f, false},
        {16000.0, 12000.0, 0.7, 0.0f, 0.0f, false},
        {-500.0, 1.0e6, 0.0, 2500.0f, 14000.0f, false},
        {16000.0, 1.0e6, 1.0, 3000.0f, 9000.0f, false},
        {-500.0, 1.0e6, 0.0, 2500.0f, 0.0f, false},
        {-500.0, 100.0, 5.0, 2500.0f, 14000.0f, true}};
    for (const Case& expected : cases) {
        Bench bench(256);
        REQUIRE(bench.ready);
        bench.origin = Vec3d(expected.x, 40.0, 25.0);
        bench.settings.cullingRadius = expected.radius;
        bench.settings.cullingAngleDegrees = expected.angle;
        bench.pathTraced = expected.pathTraced;
        RenderInstanceGroupValues values = GroupValues(LineSlots);
        values.minDrawDistance = expected.minimum;
        values.fadeEndDistance = expected.end;
        GroupUpdate update(bench.allocator, InstanceId(0), values);
        FillLine(update);
        // 축마다 달리 늘린 묶음이다.
        const Mat4d root = Mat4d::Scale(Vec3d(1.0, 1.5, 0.8)) * TranslationOf(100.0, -70.0, 40.0);
        REQUIRE(AddGroup(bench, update, root));

        const RenderInstanceGroup* const group = bench.scene.InstanceGroup(0);
        REQUIRE(group != nullptr);
        const RayCullingView view = expected.pathTraced
                                        ? MakeRayKeepingView(bench.origin, 1.0)
                                        : MakeRayCullingView(bench.settings, bench.origin, 1.0);
        DrawDistanceRange range;
        if (expected.end > 0.0f) {
            range = DrawDistanceRange{static_cast<double>(expected.minimum),
                                      static_cast<double>(expected.end)};
        }

        const RenderLocalBounds& mesh = bench.single.desc.bounds;
        const BoxSphereBounds<double> bounds{mesh.center, mesh.extent, mesh.sphereRadius};
        const uint32 first = bench.gpu.GroupRowsOf(0).first;
        usize picked = 0;
        uint32 culled = 0;
        bool same = true;
        for (uint32 slot = 0; slot < LineSlots; ++slot) {
            if (!group->IsOccupied(slot)) {
                continue;
            }

            if (IsRayInstanceCulled(
                    view,
                    TransformBoxSphereBounds(bounds, InstanceWorldMatrix(group->Local(slot), root)),
                    range)) {
                ++culled;
                continue;
            }

            same = same && picked < bench.instances.Candidates().Size() &&
                   GpuRowOfCandidate(bench, picked) == first + slot;
            ++picked;
        }

        CHECK(same && picked == bench.instances.Candidates().Size());
        REQUIRE(bench.instances.Views().Size() == 1);
        CHECK(bench.instances.Views()[0].culled == culled);
        // 최소 거리만 있으면 아무것도 빼지 않는다.
        const bool cullsNothing = expected.minimum > 0.0f && expected.end <= 0.0f;
        CHECK(picked > 0 && (culled == 0) == cullsNothing);
    }
}

// 아직 GPU Scene 행이 없는 자리는 넣지 않고, 행이 생기면 넣는다.
TEST(RaySceneInstances_GroupsWaitForTheirRows) {
    Bench bench(256, 64);
    REQUIRE(bench.ready);
    // 먼 자리도 넣는다.
    bench.settings.cullingAngleDegrees = 0.0f;
    bench.gpu.SetBufferRows(64);
    GroupUpdate update(bench.allocator, InstanceId(0), GroupValues(40));
    for (uint32 slot = 0; slot < 40; ++slot) {
        update.Spawn(slot, GroupLocalAt(150.0 * slot, 0.0, 0.0));
    }

    REQUIRE(AddGroup(bench, update, TranslationOf(0.0)));
    CHECK(bench.instances.Candidates().Size() == 40);

    // 자리가 버퍼보다 많아졌다. 버퍼가 늘 때까지 옛 구간의 자리만 있다.
    GroupUpdate more(bench.allocator, InstanceId(0), GroupValues(100));
    for (uint32 slot = 40; slot < 100; ++slot) {
        more.Spawn(slot, GroupLocalAt(150.0 * slot, 0.0, 0.0));
    }

    REQUIRE(bench.Apply(renderer_test::GroupChanges(more.View())));
    const uint32 rows = bench.gpu.GroupRowsOf(0).count;
    CHECK(rows < 100 && bench.instances.Candidates().Size() == rows);
    bench.gpu.SetBufferRows(bench.gpu.WantedRows());
    REQUIRE(bench.Apply());
    CHECK(bench.instances.Candidates().Size() == 100);
}

// 광선 추적에서 뺀 행과 지형을 대신 그리는 Polyte 행은 종류와 상관없이 없다.
TEST(RaySceneInstances_UntracedFlagsRemoveRows) {
    for (const uint32 flag : {RenderInstanceNoRayTracing, RenderInstancePolyteOnly}) {
        Bench bench(128);
        REQUIRE(bench.ready);
        GroupUpdate update(bench.allocator, InstanceId(0), GroupValues(1));
        update.Spawn(0, GroupLocalAt(0.0, 0.0, 0.0));
        REQUIRE(AddGroup(bench, update, TranslationOf(0.0), PlainInstanceFlags | flag));
        REQUIRE(bench.Add(InstanceAddOf(1, TranslationOf(0.0), PlainInstanceFlags | flag)));
        RenderInstanceAdd skinned =
            InstanceAddOf(2, TranslationOf(0.0), PlainInstanceFlags | flag, BoxMeshId(2));
        skinned.desc.kind = RenderInstanceKind::SkinnedMesh;
        REQUIRE(bench.Add(skinned));
        REQUIRE(bench.Add(InstanceAddOf(3, TranslationOf(0.0))));
        REQUIRE(bench.instances.Candidates().Size() == 1);
        CHECK(GpuRowOfCandidate(bench, 0) == bench.gpu.GpuRowOf(3));
        // 경로 추적에서도 보이지 않는다.
        bench.pathTraced = true;
        REQUIRE(bench.Apply());
        CHECK(bench.instances.Candidates().Size() == 1);
    }
}

} // namespace ray_scene_group_tests_file
