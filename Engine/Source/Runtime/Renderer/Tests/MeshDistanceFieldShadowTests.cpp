#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Renderer/MeshDistanceFieldShadow.h>
#include <Shared/DistanceFieldSceneLayout.h>
#include <TestSupport/Test.h>

#include "MeshDistanceFieldTestData.h"

// 객체 거리장 그림자의 CPU 짝 시험이다(Docs/Design/Renderer 37.5i절): 구와 얇은 판, 빗나감, 자기
// 그림자 거리, 축마다 다른 배율, mip 수.
using namespace rocks;
using namespace rocks::render;

namespace mesh_distance_field_shadow_tests_file {

constexpr double SphereRadius = 0.8;
constexpr double FarAway = 10'000.0;

// 축에 나란한 배율(cm)로 원점에 놓은 객체 행이다.
struct ShadowRow {
    explicit ShadowRow(const Vec3d& scale, float selfShadowBias = 0.0f) noexcept {
        for (uint32 axis = 0; axis < 3; ++axis) {
            const float inverse = static_cast<float>(1.0 / scale[axis]);
            rows[DistanceFieldObjectWorldToVolume + axis] = {axis == 0 ? inverse : 0.0f,
                                                             axis == 1 ? inverse : 0.0f,
                                                             axis == 2 ? inverse : 0.0f, 0.0f};
        }

        rows[DistanceFieldObjectVolumeExtent] = {1.0f, 1.0f, 1.0f, 0.01f};
        rows[DistanceFieldObjectDrawDistance].w = selfShadowBias;
        rows[DistanceFieldObjectVolumeScale] = {
            static_cast<float>(scale.x), static_cast<float>(scale.y), static_cast<float>(scale.z),
            static_cast<float>(scale.MinComponent())};
    }

    Span<const shader::ShaderFloat4> View() const noexcept {
        return Span<const shader::ShaderFloat4>(rows, DistanceFieldObjectFloat4Count);
    }

    shader::ShaderFloat4 rows[DistanceFieldObjectFloat4Count] = {};
};

double Shadow(distance_field_test::Field& field, const ShadowRow& row, const Vec3d& start,
              const Vec3d& direction, double maxDistance = FarAway, uint32 mips = 3) noexcept {
    return TraceDistanceFieldObjectShadow(row.View(), field.Views(), mips, start,
                                          direction * (1.0 / direction.Length()), maxDistance);
}

TEST(MeshDistanceFieldShadow_Sphere) {
    SystemAllocator allocator;
    distance_field_test::Field field(allocator);
    REQUIRE(field.BuildSphere(50.0, SphereRadius, 16, 3));
    const ShadowRow row(Vec3d(50.0, 50.0, 50.0));
    const Vec3d directions[] = {Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, -1.0, 0.0), Vec3d(0.3, 0.5, 0.9),
                                Vec3d(-0.6, 0.7, -0.2)};
    for (const Vec3d& direction : directions) {
        const Vec3d unit = direction * (1.0 / direction.Length());
        CHECK(Shadow(field, row, unit * -300.0, unit) < DistanceFieldShadowMinimum);
        // 안에서 시작해도 가려진다.
        CHECK(Shadow(field, row, unit * -20.0, unit) < DistanceFieldShadowMinimum);
        // 지나쳤거나 닿기 전에 광선이 끝난다.
        CHECK(Shadow(field, row, unit * 200.0, unit) == 1.0);
        CHECK(Shadow(field, row, unit * -300.0, unit, 200.0) == 1.0);
        // 표면에서 2 cm 뜬 자리는 자기를 가리지 않는다.
        CHECK(Shadow(field, row, unit * 42.0, unit) > 0.7);
    }

    // 상자의 모서리만 지나면 걸음 수만큼만 어둡다.
    const double corner = Shadow(field, row, Vec3d(-300.0, 45.0, 45.0), Vec3d(1.0, 0.0, 0.0));
    CHECK(corner > 0.6 && corner < 1.0);
    // 상자를 비껴간다. 올라온 mip이 없다.
    CHECK(Shadow(field, row, Vec3d(-300.0, 60.0, 0.0), Vec3d(1.0, 0.0, 0.0)) == 1.0);
    CHECK(Shadow(field, row, Vec3d(-300.0, 0.0, 0.0), Vec3d(1.0, 0.0, 0.0), FarAway, 0) == 1.0);
}

// 얇은 판은 거친 mip만 올라와도 빛을 막는다.
TEST(MeshDistanceFieldShadow_ThinPlate) {
    SystemAllocator allocator;
    distance_field_test::Field field(allocator);
    REQUIRE(field.BuildBox(100.0, Vec3d(0.75, 0.75, 0.05), 16, 3));
    const ShadowRow row(Vec3d(100.0, 100.0, 100.0));
    const Vec3d directions[] = {Vec3d(0.0, 0.0, 1.0), Vec3d(0.4, 0.1, 1.0), Vec3d(0.8, -0.5, 1.0)};
    for (uint32 mips = 1; mips <= 3; ++mips) {
        for (const Vec3d& direction : directions) {
            const Vec3d unit = direction * (1.0 / direction.Length());
            const Vec3d start = Vec3d(10.0, -15.0, 0.0) - unit * 250.0;
            CHECK(Shadow(field, row, start, unit, FarAway, mips) < DistanceFieldShadowMinimum);
        }
    }
}

// 자기 그림자 거리 안에서 표면을 뚫고 나오면 다 가려지지 않는다. 배율은 가장 큰 축의 것이다.
TEST(MeshDistanceFieldShadow_SelfShadowDistance) {
    SystemAllocator allocator;
    distance_field_test::Field field(allocator);
    REQUIRE(field.BuildSphere(50.0, SphereRadius, 16, 3));
    const Vec3d outward(1.0, 0.0, 0.0);
    const Vec3d inside(38.0, 0.0, 0.0);
    CHECK(Shadow(field, ShadowRow(Vec3d(50.0, 50.0, 50.0)), inside, outward) <
          DistanceFieldShadowMinimum);
    const double near = Shadow(field, ShadowRow(Vec3d(50.0, 50.0, 50.0), 20.0f), inside, outward);
    CHECK(near > 0.5 && near < 1.0);
    const double wide = Shadow(field, ShadowRow(Vec3d(50.0, 50.0, 100.0), 20.0f), inside, outward);
    CHECK(wide > DistanceFieldShadowMinimum && wide < near);
    // 먼 표면은 그대로 가린다.
    CHECK(Shadow(field, ShadowRow(Vec3d(50.0, 50.0, 50.0), 20.0f), outward * -300.0, outward) <
          DistanceFieldShadowMinimum);
}

TEST(MeshDistanceFieldShadow_NonUniformScale) {
    SystemAllocator allocator;
    distance_field_test::Field field(allocator);
    REQUIRE(field.BuildSphere(50.0, SphereRadius, 16, 3));
    const ShadowRow row(Vec3d(50.0, 120.0, 80.0));
    // 타원체의 반지름은 (40, 96, 64)다.
    CHECK(Shadow(field, row, Vec3d(-300.0, 85.0, 0.0), Vec3d(1.0, 0.0, 0.0)) <
          DistanceFieldShadowMinimum);
    CHECK(Shadow(field, row, Vec3d(-300.0, 112.0, 0.0), Vec3d(1.0, 0.0, 0.0)) > 0.6);
    CHECK(Shadow(field, row, Vec3d(30.0, -400.0, 0.0), Vec3d(0.0, 1.0, 0.0)) <
          DistanceFieldShadowMinimum);
    CHECK(Shadow(field, row, Vec3d(47.0, -400.0, 0.0), Vec3d(0.0, 1.0, 0.0)) > 0.6);
}

} // namespace mesh_distance_field_shadow_tests_file
