// 백엔드가 함께 쓰는 자료의 시험(Docs/Design/Ignis 3.7·14.10.11·14.10.12절): 메모리 상한과 할당자,
// 작업 단위 나열, 단위 자료를 본다.
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <IgnisCore/Backend/BakeBudgetAllocator.h>
#include <IgnisCore/Backend/BakeMemoryBudget.h>
#include <IgnisCore/Backend/BakeUnitData.h>
#include <IgnisCore/Backend/BakeWorkUnit.h>
#include <TestSupport/Test.h>

namespace rocks::ignis::test::bake_backend_data_tests_file {

TEST(BakeMemoryBudget_CountsAndRefuses) {
    BakeMemoryBudget budget(100);
    CHECK(budget.LimitBytes() == 100);
    CHECK(budget.TryReserve(60));
    CHECK(budget.TryReserve(40));
    CHECK(!budget.WasRefused());
    CHECK(!budget.TryReserve(1));
    CHECK(budget.WasRefused());
    CHECK(budget.RefusedUsedBytes() == 100);
    CHECK(budget.RefusedRequestBytes() == 1);
    budget.Release(60);
    CHECK(budget.UsedBytes() == 40);
    // 거절 기록은 처음 것을 남긴다.
    CHECK(!budget.TryReserve(1000));
    CHECK(budget.RefusedRequestBytes() == 1);

    // 이미 한 할당은 상한을 넘어도 센다.
    budget.Count(80);
    CHECK(budget.UsedBytes() == 120);
    CHECK(budget.PeakBytes() == 120);
    CHECK(!budget.TryReserve(1));
    budget.Release(120);
    CHECK(budget.UsedBytes() == 0);
    CHECK(budget.TryReserve(100));
}

TEST(BakeBudgetAllocator_LimitsAndAligns) {
    constexpr uint64 Limit = 4096;
    SystemAllocator system;
    BakeMemoryBudget budget(Limit);
    BakeBudgetAllocator allocator(system, budget);
    const usize alignments[] = {1, 8, 16, 64, 256};
    for (const usize alignment : alignments) {
        auto block = allocator.Allocate(100, alignment);
        REQUIRE(block);
        CHECK(reinterpret_cast<uintptr_t>(block.Value()) % alignment == 0);
        CHECK(budget.UsedBytes() >= 100);
        CHECK(static_cast<bool>(allocator.Deallocate(block.Value())));
        CHECK(budget.UsedBytes() == 0);
    }

    CHECK(allocator.Allocate(16, 3).Error() == ErrorCode::InvalidArgument);
    CHECK(allocator.Allocate(16, 0).Error() == ErrorCode::InvalidArgument);
    auto empty = allocator.Allocate(0, 8);
    REQUIRE(empty);
    CHECK(empty.Value() == nullptr);
    CHECK(static_cast<bool>(allocator.Deallocate(nullptr)));
    CHECK(allocator.Allocate(Limit, 8).Error() == ErrorCode::OutOfMemory);
    CHECK(allocator.Allocate(NumericLimits<usize>::Max(), 8).Error() == ErrorCode::OutOfMemory);
    CHECK(budget.WasRefused());
    CHECK(budget.UsedBytes() == 0);

    // 컨테이너가 상한에 걸리면 앞 내용을 지킨다.
    Array<uint32> values(allocator);
    while (values.TryPushBack(static_cast<uint32>(values.Size()))) {
    }

    CHECK(values.Size() > 100);
    CHECK(values[100] == 100);
    CHECK(budget.UsedBytes() <= Limit);
}

TEST(BakeWorkUnit_ListsTilesInOrder) {
    SystemAllocator allocator;
    BakeScene scene(allocator);
    const uint32 resolutions[] = {130, 64, 4};
    for (const uint32 resolution : resolutions) {
        BakeAllocation allocation;
        allocation.resolution = resolution;
        REQUIRE(scene.allocations.TryPushBack(allocation));
    }

    auto made = ListBakeWorkUnits(scene, 0, allocator);
    REQUIRE(made);
    const Array<BakeWorkUnit>& units = made.Value();
    REQUIRE(units.Size() == 11);
    CHECK((units[0] == BakeWorkUnit{0, 0, BakeTexelRect{0, 0, 64, 64}}));
    CHECK((units[2] == BakeWorkUnit{2, 0, BakeTexelRect{128, 0, 2, 64}}));
    CHECK((units[3] == BakeWorkUnit{3, 0, BakeTexelRect{0, 64, 64, 64}}));
    CHECK((units[8] == BakeWorkUnit{8, 0, BakeTexelRect{128, 128, 2, 2}}));
    CHECK((units[9] == BakeWorkUnit{9, 1, BakeTexelRect{0, 0, 64, 64}}));
    CHECK((units[10] == BakeWorkUnit{10, 2, BakeTexelRect{0, 0, 4, 4}}));

    BakeScene empty(allocator);
    auto none = ListBakeWorkUnits(empty, 0, allocator);
    REQUIRE(none);
    CHECK(none.Value().IsEmpty());
}

TEST(BakeUnitData_SizesByHemispheres) {
    SystemAllocator allocator;
    BakeScene scene(allocator);
    REQUIRE(scene.meshes.TryEmplaceBack(allocator));
    BakeMesh& mesh = scene.meshes[0];
    const Vec2 uvs[] = {Vec2(0.0f, 0.0f), Vec2(0.0f, 1.0f), Vec2(1.0f, 0.0f)};
    for (uint32 corner = 0; corner < 3; ++corner) {
        REQUIRE(
            mesh.positions.TryPushBack(Vec3(uvs[corner].x * 100.0f, uvs[corner].y * 100.0f, 0.0f)));
        REQUIRE(mesh.normals.TryPushBack(Vec3::UnitZ()));
        REQUIRE(mesh.lightmapUvs.TryPushBack(uvs[corner]));
        REQUIRE(mesh.indices.TryPushBack(corner));
    }

    BakeInstance instance;
    instance.allocation = 0;
    REQUIRE(scene.instances.TryPushBack(instance));
    BakeAllocation allocation;
    allocation.resolution = 8;
    REQUIRE(scene.allocations.TryPushBack(allocation));

    const BakeWorkUnit unit{5, 0, BakeTexelRect{2, 1, 3, 6}};
    auto single = MakeBakeUnitData(scene, unit, allocator);
    REQUIRE(single);
    CHECK((single.Value().unit == unit));
    CHECK(single.Value().hemispheres == 1);
    CHECK(single.Value().texels.Size() == 18);
    CHECK(single.Value().overflowRays.Size() == 6);
    CHECK((single.Value().points.rect == unit.rect));
    CHECK(single.Value().At(17, 0).FinishedSamples() == 0);

    scene.instances[0].flags = BakeInstanceFlagBit(BakeInstanceFlags::UseTwoSidedLighting);
    auto both = MakeBakeUnitData(scene, unit, allocator);
    REQUIRE(both);
    CHECK(both.Value().hemispheres == BakeTwoSidedHemispheres);
    CHECK(both.Value().texels.Size() == 36);

    const BakeWorkUnit outside{0, 0, BakeTexelRect{4, 0, 5, 1}};
    CHECK(MakeBakeUnitData(scene, outside, allocator).Error() == ErrorCode::InvalidArgument);
}

} // namespace rocks::ignis::test::bake_backend_data_tests_file
