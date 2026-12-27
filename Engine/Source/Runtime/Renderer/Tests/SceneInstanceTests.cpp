#include "InstanceGroupBench.h"
#include "RendererTestInstances.h"
#include "RendererTestMaterials.h"

#include <Core/Math/BoxSphereBounds.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Quaternion.h>
#include <Core/Memory/SystemAllocator.h>
#include <Renderer/GpuScene.h>
#include <Renderer/SceneInstance.h>
#include <Renderer/SceneInstanceMap.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 장면 인스턴스(행, 자리)의 값과 번호 테이블 시험이다(Docs/Design/Renderer 55.5절 RSI3b).
using namespace rocks;
using namespace rocks::render;

namespace scene_instance_tests_file {

using renderer_test::GroupBench;
using renderer_test::GroupChanges;
using renderer_test::GroupId;
using renderer_test::GroupLocal;
using renderer_test::GroupUpdate;
using renderer_test::GroupValues;

constexpr uint32 None = SceneInstanceMap::None;

TEST(SceneInstanceMap_SingleSlotRows) {
    SystemAllocator allocator;
    SceneInstanceMap map(allocator);
    CHECK(map.SlotCount(0) == 0 && map.Get(SceneInstance{0, 0}) == None);
    map.Set(SceneInstance{0, 0}, 5);
    CHECK(map.Get(SceneInstance{0, 0}) == None);

    REQUIRE(map.Open(3, 0));
    CHECK(map.SlotCount(3) == 0);
    REQUIRE(map.Open(3, 1));
    CHECK(map.SlotCount(3) == 1 && map.SlotCount(2) == 0 && map.Get(SceneInstance{3, 0}) == None);
    map.Set(SceneInstance{3, 0}, 7);
    map.Set(SceneInstance{3, 1}, 8);
    CHECK(map.Get(SceneInstance{3, 0}) == 7 && map.Get(SceneInstance{3, 1}) == None);
    // 다시 열어도 번호가 그대로다.
    REQUIRE(map.Open(3, 1));
    CHECK(map.Get(SceneInstance{3, 0}) == 7);
    map.Close(3);
    map.Close(100);
    CHECK(map.SlotCount(3) == 0 && map.Get(SceneInstance{3, 0}) == None);
    REQUIRE(map.Open(3, 1));
    CHECK(map.Get(SceneInstance{3, 0}) == None);
}

// 자리가 늘면 번호를 옮겨 지키고, 닫은 행의 칸을 다시 쓰는 행은 빈 번호로 시작한다.
TEST(SceneInstanceMap_GrowthKeepsTheNumbers) {
    SystemAllocator allocator;
    SceneInstanceMap map(allocator);
    REQUIRE(map.Open(0, 1) && map.Open(1, 4));
    map.Set(SceneInstance{0, 0}, 100);
    for (uint32 slot = 0; slot < 4; ++slot) {
        map.Set(SceneInstance{1, slot}, 200 + slot);
    }

    // 하나 → 여럿, 여럿 → 더 여럿이다.
    REQUIRE(map.Open(0, 3) && map.Open(1, 70));
    CHECK(map.SlotCount(0) == 3 && map.SlotCount(1) == 70);
    CHECK(map.Get(SceneInstance{0, 0}) == 100 && map.Get(SceneInstance{0, 1}) == None &&
          map.Get(SceneInstance{0, 2}) == None && map.Get(SceneInstance{0, 3}) == None);
    for (uint32 slot = 0; slot < 70; ++slot) {
        CHECK(map.Get(SceneInstance{1, slot}) == (slot < 4 ? 200 + slot : None));
    }

    // 줄이지 않는다.
    REQUIRE(map.Open(1, 2));
    CHECK(map.SlotCount(1) == 70);

    // 채운 칸을 돌려준 뒤 다시 열면 비어 있다.
    for (uint32 slot = 0; slot < 70; ++slot) {
        map.Set(SceneInstance{1, slot}, slot);
    }

    map.Close(1);
    REQUIRE(map.Open(2, 70));
    for (uint32 slot = 0; slot < 70; ++slot) {
        CHECK(map.Get(SceneInstance{2, slot}) == None);
    }

    CHECK(map.Get(SceneInstance{0, 0}) == 100);
    map.Clear();
    CHECK(map.SlotCount(0) == 0 && map.SlotCount(2) == 0);
}

// 할당에 실패하면 자리 수와 번호가 그대로이고, 다시 열 수 있다.
TEST(SceneInstanceMap_AllocationFailureChangesNothing) {
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    bool opened = false;
    for (uint64 attempt = 1; attempt < 16 && !opened; ++attempt) {
        SceneInstanceMap map(allocator);
        REQUIRE(map.Open(0, 2));
        map.Set(SceneInstance{0, 1}, 9);
        allocator.FailOnAttempt(attempt);
        opened = map.Open(0, 500).IsOk();
        allocator.DisableFailure();
        CHECK(map.SlotCount(0) == (opened ? 500u : 2u));
        CHECK(map.Get(SceneInstance{0, 0}) == None && map.Get(SceneInstance{0, 1}) == 9);
        REQUIRE(map.Open(0, 500));
        CHECK(map.SlotCount(0) == 500 && map.Get(SceneInstance{0, 1}) == 9 &&
              map.Get(SceneInstance{0, 499}) == None);
    }

    CHECK(opened);
}

bool AreNear(const Vec3d& left, const Vec3d& right, double tolerance) noexcept {
    const Vec3d difference = left - right;
    return math::Abs(difference.x) <= tolerance && math::Abs(difference.y) <= tolerance &&
           math::Abs(difference.z) <= tolerance;
}

// 묶음의 인스턴스는 같은 행렬로 놓은 낱개와 변환·경계·거울상이 같고, WPO만큼 경계가 는다.
TEST(SceneInstance_MatchesSingleMeshes) {
    SystemAllocator allocator;
    renderer_test::TestMaterialOptions options;
    options.usesWpo = true;
    options.maxWorldPositionOffset = 25.0f;
    const renderer_test::TestMaterial material(allocator, options);
    GroupBench bench;
    REQUIRE(bench.ready && material.ready);
    const RenderMaterialId id{SlotHandle{1, 1}};
    REQUIRE(bench.materials.table.Add(id, material.Desc()));

    // 묶음도 뒤집혀 있다. 거울상 자리를 놓으면 다시 뒤집힌다.
    const Quatd turn = Quatd::FromUnitAxisAngle(Vec3d(0.6, 0.0, 0.8), 0.7);
    const Mat4d root = Mat4d::Scale(Vec3d(-1.5, 1.5, 1.5)) * MakeRotation(turn) *
                       Mat4d::Translation(Vec3d(1000.0, 200.0, -300.0));
    const Mat4d locals[] = {Mat4d::Translation(Vec3d(50.0, 0.0, 0.0)),
                            Mat4d::Scale(Vec3d(2.0, 0.5, 1.0)) * MakeRotation(turn),
                            Mat4d::Scale(Vec3d(1.0, 1.0, -1.0)) *
                                Mat4d::Translation(Vec3d(0.0, 400.0, 0.0))};
    constexpr uint32 Count = 3;
    GroupUpdate update(bench.allocator, GroupId(0), GroupValues(Count));
    RenderInstanceAdd adds[Count + 1];
    adds[0] = RenderInstanceAdd{GroupId(0), bench.Desc(root)};
    for (uint32 slot = 0; slot < Count; ++slot) {
        update.Spawn(slot, GroupLocal(locals[slot]));
        adds[slot + 1] = RenderInstanceAdd{
            GroupId(slot + 1), bench.Desc(locals[slot] * root, RenderInstanceKind::StaticMesh)};
    }

    for (RenderInstanceAdd& add : adds) {
        add.desc.sectionMaterials = Span<const RenderMaterialId>(&id, 1);
    }

    SceneChangeList changes = GroupChanges(update.View());
    changes.adds = adds;
    REQUIRE(bench.Apply(changes));
    REQUIRE(bench.scene.WorldOffsetExtent(0) == 25.0f);
    for (uint32 slot = 0; slot < Count; ++slot) {
        const SceneInstance grouped{0, slot};
        const SceneInstance single{slot + 1, 0};
        const Mat4d left = SceneInstanceToWorld(bench.scene, grouped);
        const Mat4d right = SceneInstanceToWorld(bench.scene, single);
        for (int row = 0; row < 4; ++row) {
            for (int column = 0; column < 4; ++column) {
                CHECK(math::Abs(left.At(row, column) - right.At(row, column)) < 1.0e-4);
            }
        }

        const BoxSphereBounds<double> a = SceneInstanceWorldBounds(bench.scene, grouped);
        const BoxSphereBounds<double> b = SceneInstanceWorldBounds(bench.scene, single);
        CHECK(AreNear(a.origin, b.origin, 1.0e-3) && AreNear(a.boxExtent, b.boxExtent, 1.0e-3));
        CHECK(math::Abs(a.sphereRadius - b.sphereRadius) < 1.0e-3);
        CHECK(IsSceneInstanceMirrored(bench.scene, grouped) == (slot != 2));
        CHECK(IsSceneInstanceMirrored(bench.scene, single) == (slot != 2));
        CHECK(SceneInstanceGpuRow(bench.gpu, grouped) == bench.gpu.GroupRowsOf(0).first + slot);
        CHECK(SceneInstanceGpuRow(bench.gpu, single) == bench.gpu.GpuRowOf(slot + 1));
    }

    // 구간 밖의 자리와 없는 행은 GPU 행이 없다.
    CHECK(SceneInstanceGpuRow(bench.gpu, SceneInstance{0, 5000}) == NoGpuSceneRow);
    CHECK(SceneInstanceGpuRow(bench.gpu, SceneInstance{50, 0}) == NoGpuSceneRow);
}

} // namespace scene_instance_tests_file
