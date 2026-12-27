// 물리가 받는 형상을 가리는 시험이다(Docs/Design/DynamicMesh 4.3절).
#include "../Private/SolidShapeChecks.h"

#include "SectionTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

using namespace rocks;

namespace solid_shape_checks_tests_file {
namespace {

// 밑면이 한 변 size인 직각이등변삼각형이고 높이가 height인 사면체다. offset만큼 옮긴다.
struct Tetrahedron {
    Tetrahedron(float size, float height, const Vec3& offset = Vec3()) noexcept
        : points{offset, offset + Vec3(size, 0.0f, 0.0f), offset + Vec3(0.0f, size, 0.0f),
                 offset + Vec3(0.0f, 0.0f, height)} {
    }

    bool IsSolid() const noexcept {
        return detail::IsSolidConvex(Span<const Vec3>(points));
    }

    Vec3 points[4];
};

} // namespace

TEST(SolidShapeChecks_ConvexNeedsVolume) {
    CHECK(Tetrahedron(100.0f, 50.0f).IsSolid());
    CHECK(Tetrahedron(1.0f, 1.0f).IsSolid());
    CHECK(Tetrahedron(100.0f, 0.05f).IsSolid());
    CHECK(Tetrahedron(100.0f, -50.0f).IsSolid());
    // 한 평면, 한 점, 너무 얇은 판이다.
    CHECK(!Tetrahedron(100.0f, 0.0f).IsSolid());
    CHECK(!Tetrahedron(0.0f, 0.0f).IsSolid());
    CHECK(!Tetrahedron(100.0f, 0.005f).IsSolid());
    // 한 줄이다. 비스듬해도 같다.
    const Vec3 line[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(10.0f, 20.0f, 30.0f),
                         Vec3(20.0f, 40.0f, 60.0f), Vec3(5.0f, 10.0f, 15.0f)};
    CHECK(!detail::IsSolidConvex(Span<const Vec3>(line)));

    const Tetrahedron solid(100.0f, 50.0f);
    CHECK(!detail::IsSolidConvex(Span<const Vec3>(solid.points).Left(3)));
    CHECK(!detail::IsSolidConvex(Span<const Vec3>()));
    Tetrahedron broken(100.0f, 50.0f);
    broken.points[3].z = platform::PlatformMath::Infinity<float>();
    CHECK(!broken.IsSolid());
}

// 원점에서 멀면 float 자리의 반올림보다 두꺼워야 한다.
TEST(SolidShapeChecks_FarConvexNeedsMoreThickness) {
    const Vec3 far(1000000.0f, 0.0f, 0.0f);
    CHECK(!Tetrahedron(100.0f, 1.0f, far).IsSolid());
    CHECK(Tetrahedron(100.0f, 50.0f, far).IsSolid());
}

TEST(SolidShapeChecks_SurfaceNeedsOneTriangle) {
    SystemAllocator allocator;
    ProceduralMeshSection section(allocator);
    CHECK(!detail::HasSurface(section));
    REQUIRE(procedural_mesh_test::AppendBox(Vec3(), Vec3(10.0f, 10.0f, 10.0f), false, section));
    CHECK(detail::HasSurface(section));

    // 한 삼각형만 남기고 접는다.
    const uint32 kept[] = {section.indices[0], section.indices[1], section.indices[2]};
    for (uint32& index : section.indices) {
        index = kept[0];
    }
    CHECK(!detail::HasSurface(section));
    const usize last = section.indices.Size() - 3;
    section.indices[last] = kept[0];
    section.indices[last + 1] = kept[1];
    section.indices[last + 2] = kept[2];
    CHECK(detail::HasSurface(section));

    // 넓이가 0.01 cm²에 못 미치면 없는 것으로 본다.
    for (ProceduralMeshVertex& vertex : section.vertices) {
        vertex.position = vertex.position * 0.001f;
    }
    CHECK(!detail::HasSurface(section));
}

} // namespace solid_shape_checks_tests_file
