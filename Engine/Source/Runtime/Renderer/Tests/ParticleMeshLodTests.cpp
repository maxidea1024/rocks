#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Quaternion.h>
#include <Renderer/ParticleMeshLod.h>
#include <TestSupport/Test.h>

// mesh 입자의 LOD 고르기와 메시 구의 시험이다(Docs/Design/Renderer 53.13c절 3).
using namespace rocks;

namespace particle_mesh_lod_tests_file {

using render::ParticleMeshObjectSphere;
using render::ParticleMeshParticleSphere;
using render::ParticleMeshSphere;
using render::ParticleMeshWorldOffset;
using render::RenderLocalBounds;
using render::RenderMeshParticleLod;
using render::RenderMeshParticleOffsetSpace;
using render::RenderMeshParticleSettings;
using render::SelectParticleMeshLod;

RenderLocalBounds Bounds() noexcept {
    RenderLocalBounds bounds;
    bounds.center = Vec3d(10.0, 0.0, 0.0);
    bounds.extent = Vec3d(30.0, 40.0, 0.0);
    bounds.sphereRadius = 50.0;
    return bounds;
}

bool Near(const Vec3d& left, const Vec3d& right) noexcept {
    return (left - right).LengthSquared() < 1.0e-6;
}

bool Near(double left, double right) noexcept {
    return math::Abs(left - right) < 1.0e-3;
}

// +Z 축으로 90° 돌린다(X → Y).
Quat QuarterTurn() noexcept {
    return Quat::FromUnitAxisAngle(Vec3(0.0f, 0.0f, 1.0f), math::Pi<float> * 0.5f);
}

} // namespace particle_mesh_lod_tests_file

using namespace particle_mesh_lod_tests_file;

// UE ComputeStaticMeshLOD와 같다: 뒤 LOD부터 보고, 경계의 값은 앞 LOD다.
TEST(ParticleMeshLod_SelectsFromTheBack) {
    RenderMeshParticleLod lods[3];
    lods[1].screenSize = 0.5f;
    lods[2].screenSize = 0.25f;
    CHECK(SelectParticleMeshLod(lods, 1.0, 1.0f) == 0);
    CHECK(SelectParticleMeshLod(lods, 1.0, 0.0625f) == 0);
    CHECK(SelectParticleMeshLod(lods, 1.0, 0.0624f) == 1);
    CHECK(SelectParticleMeshLod(lods, 1.0, 0.015625f) == 1);
    CHECK(SelectParticleMeshLod(lods, 1.0, 0.0156f) == 2);
    CHECK(SelectParticleMeshLod(lods, 1.0, 0.0f) == 2);
    // 배율이 크면 더 일찍 바뀐다.
    CHECK(SelectParticleMeshLod(lods, 2.0, 0.2f) == 1);
    CHECK(SelectParticleMeshLod(lods, 0.5, 0.0624f) == 0);
    // 0번의 화면 크기는 보지 않는다.
    lods[0].screenSize = 0.0f;
    CHECK(SelectParticleMeshLod(Span<const RenderMeshParticleLod>(lods, 1), 1.0, 0.0f) == 0);
    // 화면 크기가 같은 LOD는 뒤가 이긴다.
    lods[2].screenSize = 0.5f;
    CHECK(SelectParticleMeshLod(lods, 1.0, 0.0624f) == 2);
}

TEST(ParticleMeshLod_ObjectSphere) {
    RenderMeshParticleSettings settings;
    settings.meshScale = Vec3(2.0f, 1.0f, 1.0f);
    const Mat4d moved = Mat4d::Translation(Vec3d(0.0, 0.0, 100.0));
    const ParticleMeshSphere sphere = ParticleMeshObjectSphere(settings, Bounds(), moved);
    CHECK(Near(sphere.center, Vec3d(20.0, 0.0, 100.0)));
    CHECK(Near(sphere.radius, math::Sqrt(60.0 * 60.0 + 40.0 * 40.0)));
    // bounds 배율은 중심을 옮기지 않는다.
    settings.boundsScale = Vec3(1.0f, 2.0f, 1.0f);
    const ParticleMeshSphere wide = ParticleMeshObjectSphere(settings, Bounds(), moved);
    CHECK(Near(wide.center, sphere.center));
    CHECK(Near(wide.radius, 100.0));
}

TEST(ParticleMeshLod_ParticleSphere) {
    RenderMeshParticleSettings settings;
    settings.worldOrigin = Vec3d(1.0e6, 0.0, 0.0);
    settings.meshOffset = Vec3(0.0f, 0.0f, 5.0f);
    const Mat4d object = Mat4d::Scale(Vec3d(3.0, 1.0, 1.0));
    const Vec3 scale(2.0f, 1.0f, 1.0f);
    const Vec3d position(100.0, 0.0, 0.0);
    // 메시 공간 offset은 배율과 회전을 함께 받는다. 물체 행렬은 local 공간일 때만 건다.
    const ParticleMeshSphere world = ParticleMeshParticleSphere(
        settings, Bounds(), object, position, QuarterTurn(), scale, Vec3d());
    CHECK(Near(world.center, Vec3d(1.0e6 + 100.0, 20.0, 5.0)));
    CHECK(Near(world.radius, 100.0));

    settings.localSpace = true;
    const ParticleMeshSphere local = ParticleMeshParticleSphere(
        settings, Bounds(), object, position, QuarterTurn(), scale, Vec3d(0.0, 0.0, 7.0));
    CHECK(Near(local.center, Vec3d(300.0, 20.0, 12.0)));
    CHECK(Near(local.radius, 300.0));

    // 월드 offset도 그리는 자리처럼 물체 배율을 받는다.
    const ParticleMeshSphere shifted = ParticleMeshParticleSphere(
        settings, Bounds(), object, position, QuarterTurn(), scale, Vec3d(7.0, 0.0, 0.0));
    CHECK(Near(shifted.center, Vec3d(321.0, 20.0, 5.0)));

    // 메시 회전을 먼저, 입자 회전을 뒤에 건다. 길이가 없는 입자 회전은 항등이다.
    settings.localSpace = false;
    settings.worldOrigin = Vec3d();
    settings.meshOffset = Vec3();
    settings.meshRotation = QuarterTurn();
    const Vec3 one(1.0f, 1.0f, 1.0f);
    const ParticleMeshSphere twice = ParticleMeshParticleSphere(settings, Bounds(), object, Vec3d(),
                                                                QuarterTurn(), one, Vec3d());
    CHECK(Near(twice.center, Vec3d(-10.0, 0.0, 0.0)));
    const ParticleMeshSphere once = ParticleMeshParticleSphere(
        settings, Bounds(), object, Vec3d(), Quat(0.0f, 0.0f, 0.0f, 0.0f), one, Vec3d());
    CHECK(Near(once.center, Vec3d(0.0, 10.0, 0.0)));
}

TEST(ParticleMeshLod_WorldOffset) {
    const Mat4d object =
        Mat4d::Scale(Vec3d(3.0, 1.0, 1.0)) * Mat4d::Translation(Vec3d(9.0, 9.0, 9.0));
    RenderMeshParticleSettings settings;
    settings.meshOffset = Vec3(1.0f, 2.0f, 0.0f);
    const Vec3d plain(1.0, 2.0, 0.0);
    const Vec3d scaled(3.0, 2.0, 0.0);
    struct Case {
        RenderMeshParticleOffsetSpace space;
        bool localSpace;
        Vec3d expected;
    };

    const Case cases[] = {{RenderMeshParticleOffsetSpace::Mesh, true, Vec3d()},
                          {RenderMeshParticleOffsetSpace::Simulation, false, plain},
                          {RenderMeshParticleOffsetSpace::Simulation, true, scaled},
                          {RenderMeshParticleOffsetSpace::World, true, plain},
                          {RenderMeshParticleOffsetSpace::Local, false, scaled}};
    for (const Case& entry : cases) {
        settings.meshOffsetSpace = entry.space;
        settings.localSpace = entry.localSpace;
        CHECK(Near(ParticleMeshWorldOffset(settings, object), entry.expected));
    }
}
