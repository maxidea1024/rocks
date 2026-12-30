#include <Core/Memory/SystemAllocator.h>
#include <Renderer/VoxelLightChanges.h>
#include <TestSupport/Test.h>

// 바뀐 광원이 닿는 범위 시험이다(Docs/Design/Renderer 36.7.7절).
using namespace rocks;

namespace voxel_light_changes_tests_file {

namespace {

render::VoxelInjectLight PointLight(double x, double radius) noexcept {
    render::VoxelInjectLight light;
    light.kind = render::VoxelInjectKindPoint;
    light.position = Vec3d(x, 0.0, 0.0);
    light.color = Vec3d(1.0, 1.0, 1.0);
    light.invRadius = 1.0 / radius;
    return light;
}

bool TouchesAt(const render::VoxelLightChanges& changes, double x) noexcept {
    return changes.Touches(Vec3d(x - 1.0, -1.0, -1.0), Vec3d(x + 1.0, 1.0, 1.0));
}

} // namespace

// 바뀐 local 광원의 옛 자리와 새 자리만 닿는다(36.7.7절). 그대로인 광원과 꺼진 광원은 닿지 않는다.
TEST(VoxelLightChanges_MovedLightTouchesBothPlaces) {
    SystemAllocator allocator;
    render::VoxelLightChanges changes(allocator);
    const render::VoxelInjectLight before[2] = {PointLight(0.0, 10.0), PointLight(100.0, 10.0)};
    const render::VoxelInjectLight now[2] = {PointLight(0.0, 10.0), PointLight(200.0, 10.0)};
    const uint32 rows[2] = {3, 5};
    REQUIRE(changes.Collect(before, rows, before, rows));
    CHECK(changes.IsEmpty() && !changes.Everywhere());
    CHECK(!TouchesAt(changes, 0.0));
    REQUIRE(changes.Collect(before, rows, now, rows));
    CHECK(!changes.IsEmpty() && !changes.Everywhere());
    CHECK(!TouchesAt(changes, 0.0));
    CHECK(TouchesAt(changes, 100.0) && TouchesAt(changes, 200.0));
    CHECK(TouchesAt(changes, 111.0) && !TouchesAt(changes, 111.5));

    render::VoxelInjectLight dark = PointLight(300.0, 10.0);
    dark.color = Vec3d(0.0, 0.0, 0.0);
    const render::VoxelInjectLight darkNow[1] = {dark};
    const uint32 darkRow[1] = {9};
    REQUIRE(changes.Collect({}, {}, darkNow, darkRow));
    CHECK(changes.IsEmpty());
}

// 목록 앞에 광원이 끼어들거나 빠져도 행 번호로 짝지어 나머지는 그대로다.
TEST(VoxelLightChanges_AddedAndRemovedLightsMatchByRow) {
    SystemAllocator allocator;
    render::VoxelLightChanges changes(allocator);
    const render::VoxelInjectLight few[1] = {PointLight(100.0, 10.0)};
    const render::VoxelInjectLight many[3] = {PointLight(0.0, 10.0), PointLight(100.0, 10.0),
                                              PointLight(200.0, 10.0)};
    const uint32 fewRows[1] = {4};
    const uint32 manyRows[3] = {1, 4, 7};
    for (int direction = 0; direction < 2; ++direction) {
        if (direction == 0) {
            REQUIRE(changes.Collect(few, fewRows, many, manyRows));
        } else {
            REQUIRE(changes.Collect(many, manyRows, few, fewRows));
        }

        CHECK(TouchesAt(changes, 0.0) && !TouchesAt(changes, 100.0) && TouchesAt(changes, 200.0));
    }

    CHECK(!changes.Collect(few, manyRows, many, manyRows));
}

// directional과 반경 없는 광원이 바뀌면 모든 voxel이 달라진다.
TEST(VoxelLightChanges_UnboundedLightTouchesEverything) {
    SystemAllocator allocator;
    render::VoxelLightChanges changes(allocator);
    render::VoxelInjectLight sun;
    sun.color = Vec3d(1.0, 1.0, 1.0);
    render::VoxelInjectLight moved = sun;
    moved.direction = Vec3d(1.0, 0.0, 0.0);
    const render::VoxelInjectLight before[1] = {sun};
    const render::VoxelInjectLight now[1] = {moved};
    const uint32 rows[1] = {0};
    REQUIRE(changes.Collect(before, rows, before, rows));
    CHECK(!changes.Everywhere());
    REQUIRE(changes.Collect(before, rows, now, rows));
    CHECK(changes.Everywhere() && !changes.IsEmpty() && TouchesAt(changes, 1.0e9));
}

} // namespace voxel_light_changes_tests_file
