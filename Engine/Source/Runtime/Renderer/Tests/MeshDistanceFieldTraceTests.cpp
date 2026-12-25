#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <Renderer/MeshDistanceFieldTrace.h>
#include <Shared/DistanceFieldSceneLayout.h>
#include <TestSupport/Test.h>

#include "MeshDistanceFieldTestData.h"

// 객체 거리장 추적의 CPU 짝 시험이다(Docs/Design/Renderer 37.5d절 4): 구와 상자, 빗나감, 안에서
// 시작, 최대 거리, 비균등·거울 배율, mip 수.
using namespace rocks;
using namespace rocks::render;

namespace mesh_distance_field_trace_tests_file {

constexpr double SphereRadius = 0.8;
constexpr double SurfaceExpand = 0.01;

// 축에 나란한 배율(cm, 음수면 거울)과 자리로 만든 객체 행이다.
struct ObjectRow {
    ObjectRow(const Vec3d& position, const Vec3d& scaleIn) noexcept
        : center(position), scale(scaleIn) {
        rows[DistanceFieldObjectCenterHigh] = {static_cast<float>(center.x),
                                               static_cast<float>(center.y),
                                               static_cast<float>(center.z), 0.0f};
        rows[DistanceFieldObjectWorldToVolume] = {static_cast<float>(1.0 / scale.x), 0.0f, 0.0f,
                                                  0.0f};
        rows[DistanceFieldObjectWorldToVolume + 1] = {0.0f, static_cast<float>(1.0 / scale.y), 0.0f,
                                                      0.0f};
        rows[DistanceFieldObjectWorldToVolume + 2] = {0.0f, 0.0f, static_cast<float>(1.0 / scale.z),
                                                      0.0f};
        rows[DistanceFieldObjectVolumeExtent] = {1.0f, 1.0f, 1.0f,
                                                 static_cast<float>(SurfaceExpand)};
    }

    Span<const shader::ShaderFloat4> View() const noexcept {
        return Span<const shader::ShaderFloat4>(rows, DistanceFieldObjectFloat4Count);
    }

    Vec3d ToWorld(const Vec3d& volume) const noexcept {
        return center + volume * scale;
    }

    Vec3d center;
    Vec3d scale;
    shader::ShaderFloat4 rows[DistanceFieldObjectFloat4Count] = {};
};

const Vec3d Directions[] = {Vec3d(1.0, 0.0, 0.0),   Vec3d(0.0, -1.0, 0.0),
                            Vec3d(0.0, 0.0, 1.0),   Vec3d(0.6, 0.0, -0.8),
                            Vec3d(0.48, 0.64, 0.6), Vec3d(-0.36, 0.48, -0.8)};

// 구의 중심을 조금 비켜 지나는 광선을 여러 방향에서 쏘아 해석 값과 견준다.
void CheckSphere(distance_field_test::Field& field, const ObjectRow& row,
                 uint32 residentMips) noexcept {
    const Span<const MeshDistanceFieldMipBytes> mips = field.Views();
    const double voxel = field.VoxelSize(static_cast<uint32>(mips.Size()) - residentMips);
    for (const Vec3d& toward : Directions) {
        // 상자 공간에서 시작은 상자 밖이고, 겨누는 점은 구 안쪽이다.
        const Vec3d start = row.ToWorld(toward * -3.0);
        const Vec3d target = row.ToWorld(Vec3d(toward.y, toward.z, toward.x) * 0.25);
        const double length = (target - start).Length();
        const Vec3d direction = (target - start) * (1.0 / length);
        const DistanceFieldObjectHit hit =
            TraceDistanceFieldObject(row.View(), mips, residentMips, start, direction, 10000.0);
        CHECK(hit.found && hit.steps > 0 && hit.steps < 64);

        // 상자 공간의 구와 만나는 해석한 자리다.
        const Vec3d volumeStart = toward * -3.0;
        const Vec3d volumeRay = direction / row.scale;
        const double perWorld = volumeRay.Length();
        const Vec3d unit = volumeRay * (1.0 / perWorld);
        const double along = Dot(volumeStart, unit);
        const double root =
            along * along - volumeStart.LengthSquared() + SphereRadius * SphereRadius;
        REQUIRE(root > 0.0);
        const double expected = (-along - platform::PlatformMath::Sqrt(root)) / perWorld;
        const double tolerance = (voxel + 2.0 * SurfaceExpand) / perWorld;
        CHECK(math::Abs(hit.distance - expected) <= tolerance);

        // 법선은 타원면의 것이다.
        const Vec3d position = start + direction * hit.distance;
        const Vec3d volumePosition = (position - row.center) / row.scale;
        const Vec3d gradient = volumePosition / row.scale;
        const Vec3d normal = DistanceFieldObjectHitNormal(row.View(), mips, residentMips, position);
        CHECK(math::Abs(normal.Length() - 1.0) < 1.0e-9);
        CHECK(Dot(normal, gradient) > 0.97 * gradient.Length());
    }
}

TEST(MeshDistanceFieldTrace_SphereFromManyDirections) {
    SystemAllocator allocator;
    distance_field_test::Field field(allocator);
    REQUIRE(field.BuildSphere(50.0, SphereRadius, 16, 3));
    CheckSphere(field, ObjectRow(Vec3d(100.0, -200.0, 300.0), Vec3d(50.0, 50.0, 50.0)), 3);
}

// 배율이 축마다 다르거나 거울이어도 맞은 자리와 법선이 맞다.
TEST(MeshDistanceFieldTrace_NonUniformAndMirroredScale) {
    SystemAllocator allocator;
    distance_field_test::Field field(allocator);
    REQUIRE(field.BuildSphere(50.0, SphereRadius, 16, 3));
    CheckSphere(field, ObjectRow(Vec3d(10.0, 20.0, 30.0), Vec3d(50.0, 120.0, 80.0)), 3);
    CheckSphere(field, ObjectRow(Vec3d(10.0, 20.0, 30.0), Vec3d(-50.0, 50.0, 90.0)), 3);
}

// 올라온 mip만으로 추적한다. 없으면 맞지 않는다.
TEST(MeshDistanceFieldTrace_ResidentMips) {
    SystemAllocator allocator;
    distance_field_test::Field field(allocator);
    REQUIRE(field.BuildSphere(50.0, SphereRadius, 32, 3));
    const ObjectRow row(Vec3d(), Vec3d(50.0, 50.0, 50.0));
    CheckSphere(field, row, 1);
    CheckSphere(field, row, 2);
    const DistanceFieldObjectHit hit = TraceDistanceFieldObject(
        row.View(), field.Views(), 0, Vec3d(-200.0, 0.0, 0.0), Vec3d(1.0, 0.0, 0.0), 1000.0);
    CHECK(!hit.found && hit.distance == 1000.0 && hit.steps == 0);
}

TEST(MeshDistanceFieldTrace_Box) {
    SystemAllocator allocator;
    distance_field_test::Field field(allocator);
    const Vec3d half(0.75, 0.5, 0.25);
    REQUIRE(field.BuildBox(100.0, half, 16, 3));
    const ObjectRow row(Vec3d(0.0, 0.0, 50.0), Vec3d(100.0, 100.0, 100.0));
    const double tolerance = (field.VoxelSize(0) + 2.0 * SurfaceExpand) * 100.0;
    const struct {
        Vec3d direction;
        double face;
    } faces[] = {{Vec3d(1.0, 0.0, 0.0), 75.0}, {Vec3d(-1.0, 0.0, 0.0), 75.0},
                 {Vec3d(0.0, 1.0, 0.0), 50.0}, {Vec3d(0.0, -1.0, 0.0), 50.0},
                 {Vec3d(0.0, 0.0, 1.0), 25.0}, {Vec3d(0.0, 0.0, -1.0), 25.0}};
    for (const auto& face : faces) {
        const Vec3d start = row.center - face.direction * 400.0 + Vec3d(5.0, 7.0, 3.0);
        const DistanceFieldObjectHit hit =
            TraceDistanceFieldObject(row.View(), field.Views(), 3, start, face.direction, 1000.0);
        CHECK(hit.found);
        const double offset = Dot(Vec3d(5.0, 7.0, 3.0), face.direction);
        CHECK(math::Abs(hit.distance - (400.0 - face.face - offset)) <= tolerance);
        const Vec3d normal = DistanceFieldObjectHitNormal(row.View(), field.Views(), 3,
                                                          start + face.direction * hit.distance);
        CHECK(Dot(normal, face.direction) < -0.99);
    }
}

TEST(MeshDistanceFieldTrace_MissesAndLimits) {
    SystemAllocator allocator;
    distance_field_test::Field field(allocator);
    REQUIRE(field.BuildSphere(50.0, SphereRadius, 16, 3));
    const ObjectRow row(Vec3d(), Vec3d(50.0, 50.0, 50.0));
    const auto trace = [&](const Vec3d& start, const Vec3d& direction,
                           double maxDistance) noexcept {
        return TraceDistanceFieldObject(row.View(), field.Views(), 3, start, direction,
                                        maxDistance);
    };
    const Vec3d forward(1.0, 0.0, 0.0);

    // 상자를 비껴간다. 상자의 모서리만 지난다. 반대쪽을 본다.
    const DistanceFieldObjectHit outside = trace(Vec3d(-200.0, 60.0, 0.0), forward, 1000.0);
    CHECK(!outside.found && outside.distance == 1000.0 && outside.steps == 0);
    const DistanceFieldObjectHit corner = trace(Vec3d(-200.0, 45.0, 45.0), forward, 1000.0);
    CHECK(!corner.found && corner.distance == 1000.0 && corner.steps > 0);
    CHECK(!trace(Vec3d(-200.0, 0.0, 0.0), Vec3d(-1.0, 0.0, 0.0), 1000.0).found);

    // 표면은 160cm 앞이다. 그보다 짧은 광선은 닿지 않는다.
    CHECK(!trace(Vec3d(-200.0, 0.0, 0.0), forward, 140.0).found);
    const DistanceFieldObjectHit reached = trace(Vec3d(-200.0, 0.0, 0.0), forward, 170.0);
    CHECK(reached.found && reached.distance <= 170.0);

    // 안에서 시작하면 그 자리 가까이를 맞은 것으로 본다.
    const DistanceFieldObjectHit inside = trace(Vec3d(), forward, 1000.0);
    CHECK(inside.found && inside.distance < 5.0);
}

} // namespace mesh_distance_field_trace_tests_file
