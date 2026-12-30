#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/SkeletalMesh/Clothing/ClothWeightTarget.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.generated.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>
#include <Cloth/ClothCollisionSource.h>
#include <Cloth/ClothSolver.h>
#include "../Private/ClothSolverInternal.h"
#include "../Private/ClothSolverTestAccess.h"

// CX5f2 충돌 원천 시험이다(Docs/Design/ClothSimulation 11.7.8절).
using namespace rocks;

namespace cloth_collision_source_tests_file {

namespace {

// 시험 패키지 하나와 그 안의 physics asset이다(ClothCollisionDataTests와 같은 차림).
struct SourceAssetRig {
    explicit SourceAssetRig(uint64 id) noexcept {
        if (!env.Ready()) {
            return;
        }

        ObjectRegistry& registry = *env.source;
        auto made = NewPackage(registry, registry.OwnerAccess(), asset_test::FixedId(id),
                               PackageKind::Editor);
        if (!made) {
            return;
        }

        package = made.Value().Handle();
        handle = asset_test::Make<PhysicsAsset>(registry, GeneratedType<PhysicsAsset>::Id(),
                                                package, "");
        asset = asset_test::Pointer<PhysicsAsset>(registry, handle);
    }

    Name Intern(StringView text) noexcept {
        return env.names.TryIntern(text).Value();
    }

    template <class Fill>
    bool AddBody(StringView bone, Fill fill) noexcept {
        ObjectRegistry& registry = *env.source;
        const Name name = Intern(bone);
        return asset_test::WithBorrow<PhysicsAsset>(
            registry, handle, [&](PhysicsAsset& value) noexcept {
                auto added = registry.AddElement(registry.OwnerAccess(), handle, value.bodies);
                if (!added) {
                    return false;
                }

                PhysicsAssetBody& body = value.bodies[added.Value()];
                body.boneName = name;
                return fill(body.geometry);
            });
    }

    asset_test::AssetEnv env;
    ObjectHandle package;
    ObjectHandle handle;
    PhysicsAsset* asset = nullptr;
};

bool SourceSphereIs(const ClothCollisionSphere& sphere, int32 bone, const Vec3d& position,
                    float radius) noexcept {
    return sphere.bone == bone && sphere.localPosition == position && sphere.radius == radius;
}

bool SourceSameDouble(double a, double b) noexcept {
    return platform::BitCast<uint64>(a) == platform::BitCast<uint64>(b);
}

bool SourceSameVecd(const Vec3d& a, const Vec3d& b) noexcept {
    return SourceSameDouble(a.x, b.x) && SourceSameDouble(a.y, b.y) && SourceSameDouble(a.z, b.z);
}

bool SourceNear(const Vec3d& a, const Vec3d& b, double tolerance) noexcept {
    return math::Abs(a.x - b.x) <= tolerance && math::Abs(a.y - b.y) <= tolerance &&
           math::Abs(a.z - b.z) <= tolerance;
}

// 구 하나(bone)와 구 둘 + 연결 하나(bone)인 캐시다.
bool SourceCache(ClothCollisionSourceShapes& cache, int32 bone) noexcept {
    ClothCollisionSphere sphere;
    sphere.bone = bone;
    sphere.radius = 1.5f;
    sphere.localPosition = Vec3d(1.0, -2.0, 0.5);
    if (!cache.spheres.TryPushBack(sphere)) {
        return false;
    }

    sphere.radius = 2.0f;
    sphere.localPosition = Vec3d(0.0, 0.0, -3.0);
    if (!cache.spheres.TryPushBack(sphere)) {
        return false;
    }

    sphere.localPosition = Vec3d(0.0, 0.0, 3.0);
    if (!cache.spheres.TryPushBack(sphere)) {
        return false;
    }

    ClothCollisionConnection connection;
    connection.sphere0 = 1;
    connection.sphere1 = 2;
    return cache.connections.TryPushBack(connection).IsOk();
}

constexpr float SourceDelta = 1.0f / 60.0f;
const Vec3 SourceTriangle[] = {Vec3(1.0f, 2.0f, 3.0f), Vec3(11.0f, 2.0f, 3.0f),
                               Vec3(1.0f, 12.0f, 3.0f)};
const uint32 SourceTriangleIndices[] = {0, 1, 2};
const float SourceFree[] = {10000.0f, 10000.0f, 10000.0f};
const Mat4 SourceBoneMatrices[] = {Mat4::Identity()};
const Transform3f SourceIdentityBones[] = {Transform3f::Identity()};

bool SourceCloth(ClothingData& data, Allocator& allocator) noexcept {
    if (!data.usedBoneIndices.TryPushBack(0)) {
        return false;
    }

    auto lod = data.lods.TryEmplaceBack(allocator);
    if (!lod) {
        return false;
    }

    ClothSimMesh& mesh = lod.Value()->simMesh;
    if (!mesh.positions.TryAppend(Span<const Vec3>(SourceTriangle, 3)) ||
        !mesh.indices.TryAppend(Span<const uint32>(SourceTriangleIndices, 3))) {
        return false;
    }

    for (usize i = 0; i < 3; ++i) {
        ClothVertexBones bones;
        bones.influenceCount = 1;
        bones.boneIndices[0] = 0;
        bones.boneWeights[0] = 1.0f;
        if (!mesh.normals.TryPushBack(Vec3(0.0f, 0.0f, 1.0f)) ||
            !mesh.boneData.TryPushBack(bones)) {
            return false;
        }
    }

    auto weights = mesh.weightMaps.TryEmplaceBack(allocator);
    if (!weights) {
        return false;
    }

    weights.Value()->target = ClothWeightTarget::MaxDistance;
    return static_cast<bool>(weights.Value()->values.TryAppend(Span<const float>(SourceFree, 3)));
}

} // namespace

// 13.4.4절 몸 꺼내기·묶기: body 차례로 구 → 캡슐 → 테이퍼드 캡슐(길이 0도 연결), 상자·실린더는
// 꺼내지 않는다. 몸은 모든 body(구 bone = body 번호)이고, 묶기는 원천 메시에 없는 뼈의 body를 빼고
// 뒤 body의 연결 번호를 고친다.
TEST(ClothCollisionSource_Cache) {
    SourceAssetRig rig(0xC105F201u);
    REQUIRE(rig.asset != nullptr);
    REQUIRE(rig.AddBody("pelvis", [](SimpleCollision& geometry) noexcept {
        CollisionSphere sphere;
        sphere.center = Vec3d(7.0, 8.0, 9.0);
        sphere.radius = 2.0f;
        CollisionCapsule still;
        still.center = Vec3d(1.0, 2.0, 3.0);
        still.radius = 4.0f;
        still.length = 0.0f;
        CollisionCapsule capsule;
        capsule.radius = 1.0f;
        capsule.length = 10.0f;
        CollisionTaperedCapsule tapered;
        tapered.center = Vec3d(0.0, 0.0, 1.0);
        tapered.radius0 = 2.0f;
        tapered.radius1 = 3.0f;
        tapered.length = 6.0f;
        CollisionBox box;
        box.size = Vec3d(2.0, 4.0, 6.0);
        CollisionCylinder cylinder;
        // 원소 종류 차례를 섞어 넣어도 구 → 캡슐 → 테이퍼드 캡슐이다.
        return geometry.taperedCapsules.TryPushBack(tapered).IsOk() &&
               geometry.capsules.TryPushBack(still).IsOk() &&
               geometry.capsules.TryPushBack(capsule).IsOk() &&
               geometry.spheres.TryPushBack(sphere).IsOk() &&
               geometry.boxes.TryPushBack(box).IsOk() &&
               geometry.cylinders.TryPushBack(cylinder).IsOk();
    }));
    REQUIRE(rig.AddBody("ghost", [](SimpleCollision& geometry) noexcept {
        CollisionSphere sphere;
        sphere.radius = 1.0f;
        return geometry.spheres.TryPushBack(sphere).IsOk();
    }));
    REQUIRE(rig.AddBody("root", [](SimpleCollision& geometry) noexcept {
        CollisionSphere sphere;
        sphere.radius = 1.0f;
        CollisionCapsule capsule;
        capsule.radius = 0.5f;
        capsule.length = 2.0f;
        return geometry.spheres.TryPushBack(sphere).IsOk() &&
               geometry.capsules.TryPushBack(capsule).IsOk();
    }));

    SystemAllocator allocator;
    ClothCollisionSourceBodies bodies(allocator);
    REQUIRE(ExtractClothCollisionSourceBodies(*rig.asset, bodies));
    REQUIRE(bodies.boneNames.Size() == 3);
    CHECK(bodies.boneNames[0] == rig.Intern("pelvis"));
    CHECK(bodies.boneNames[1] == rig.Intern("ghost"));
    CHECK(bodies.boneNames[2] == rig.Intern("root"));
    REQUIRE(bodies.shapes.spheres.Size() == 11);
    CHECK(SourceSphereIs(bodies.shapes.spheres[0], 0, Vec3d(7.0, 8.0, 9.0), 2.0f));
    CHECK(SourceSphereIs(bodies.shapes.spheres[7], 1, Vec3d(0.0, 0.0, 0.0), 1.0f));
    CHECK(SourceSphereIs(bodies.shapes.spheres[8], 2, Vec3d(0.0, 0.0, 0.0), 1.0f));
    CHECK(SourceSphereIs(bodies.shapes.spheres[9], 2, Vec3d(0.0, 0.0, -1.0), 0.5f));
    REQUIRE(bodies.shapes.connections.Size() == 4);
    CHECK(bodies.shapes.connections[3].sphere0 == 9);
    CHECK(bodies.shapes.connections[3].sphere1 == 10);

    const Name bones[] = {rig.Intern("root"), rig.Intern("pelvis")};
    ClothCollisionSourceShapes cache(allocator);
    REQUIRE(BindClothCollisionSource(bodies, Span<const Name>(bones, 2), cache));
    REQUIRE(cache.spheres.Size() == 10);
    CHECK(SourceSphereIs(cache.spheres[0], 1, Vec3d(7.0, 8.0, 9.0), 2.0f));
    CHECK(SourceSphereIs(cache.spheres[1], 1, Vec3d(1.0, 2.0, 3.0), 4.0f));
    CHECK(SourceSphereIs(cache.spheres[2], 1, Vec3d(1.0, 2.0, 3.0), 4.0f));
    CHECK(SourceSphereIs(cache.spheres[3], 1, Vec3d(0.0, 0.0, -5.0), 1.0f));
    CHECK(SourceSphereIs(cache.spheres[4], 1, Vec3d(0.0, 0.0, 5.0), 1.0f));
    CHECK(SourceSphereIs(cache.spheres[5], 1, Vec3d(0.0, 0.0, 4.0), 2.0f));
    CHECK(SourceSphereIs(cache.spheres[6], 1, Vec3d(0.0, 0.0, -2.0), 3.0f));
    CHECK(SourceSphereIs(cache.spheres[7], 0, Vec3d(0.0, 0.0, 0.0), 1.0f));
    CHECK(SourceSphereIs(cache.spheres[8], 0, Vec3d(0.0, 0.0, -1.0), 0.5f));
    CHECK(SourceSphereIs(cache.spheres[9], 0, Vec3d(0.0, 0.0, 1.0), 0.5f));
    REQUIRE(cache.connections.Size() == 4);
    CHECK(cache.connections[0].sphere0 == 1);
    CHECK(cache.connections[0].sphere1 == 2);
    CHECK(cache.connections[1].sphere0 == 3);
    CHECK(cache.connections[1].sphere1 == 4);
    CHECK(cache.connections[2].sphere0 == 5);
    CHECK(cache.connections[2].sphere1 == 6);
    // 빠진 ghost 구 하나만큼 root 캡슐 연결 번호가 당겨진다.
    CHECK(cache.connections[3].sphere0 == 8);
    CHECK(cache.connections[3].sphere1 == 9);

    // 같은 이름의 첫 뼈다(뒤 번호의 같은 이름은 보지 않는다).
    const Name repeated[] = {rig.Intern("spine"), rig.Intern("root"), rig.Intern("root")};
    REQUIRE(BindClothCollisionSource(bodies, Span<const Name>(repeated, 3), cache));
    REQUIRE(cache.spheres.Size() == 3);
    CHECK(cache.spheres[0].bone == 1);
    CHECK(cache.spheres[2].bone == 1);
    REQUIRE(cache.connections.Size() == 1);
    CHECK(cache.connections[0].sphere0 == 1);
    CHECK(cache.connections[0].sphere1 == 2);

    // 다시 묶으면 먼저 비운다. 뼈 이름이 하나도 맞지 않으면 비어 있다.
    const Name none[] = {rig.Intern("spine")};
    REQUIRE(BindClothCollisionSource(bodies, Span<const Name>(none, 1), cache));
    CHECK(cache.spheres.Size() == 0);
    CHECK(cache.connections.Size() == 0);
}

// 11.7.6절 K: 원천 점을 천 외부 충돌 공간(scale을 뺀 천 컴포넌트 공간)으로 옮기고, 천 scale은
// 결과를 바꾸지 않는다.
TEST(ClothCollisionSource_ToCloth) {
    const Transform source(Quatd(0.0, 0.6, 0.0, 0.8), Vec3d(5.0, -3.0, 2.0), Vec3d(2.0, 2.0, 2.0));
    const Transform cloth(Quatd(0.0, 0.0, 0.6, 0.8), Vec3d(-1.0, 4.0, 7.0), Vec3d(3.0, 3.0, 3.0));
    Transform unscaled = cloth;
    unscaled.scale = Vec3d(1.0, 1.0, 1.0);
    const Transform k = ClothCollisionSourceToCloth(source, cloth);
    const Transform kUnscaled = ClothCollisionSourceToCloth(source, unscaled);
    CHECK(SourceSameVecd(k.translation, kUnscaled.translation));
    CHECK(SourceSameVecd(k.scale, kUnscaled.scale));
    CHECK(k.scale == Vec3d(2.0, 2.0, 2.0));

    const Vec3d point(1.0, 2.0, -0.5);
    const Vec3d world = source.TransformPoint(point);
    const Vec3d expected = cloth.rotation.Conjugate().RotateVector(world - cloth.translation);
    const Vec3d actual = k.rotation.RotateVector(point * k.scale) + k.translation;
    CHECK(SourceNear(actual, expected, 1.0e-12));
}

// 11.7.6절 덧붙이기: 위치 = M(점), 반경 = 반경 × M scale X, 뼈 −1. 범위 밖 뼈는 항등 뼈, 같은
// 컴포넌트는 항등 K다. 기존 외부 목록 값은 그대로다.
TEST(ClothCollisionSource_Append) {
    SystemAllocator allocator;
    ClothCollisionSourceShapes cache(allocator);
    REQUIRE(SourceCache(cache, 0));
    cache.spheres[0].bone = 5;
    const Transform3f bones[] = {
        Transform3f(Quat(0.0f, 0.0f, 0.6f, 0.8f), Vec3(1.0f, 2.0f, 3.0f), Vec3(1.5f, 1.5f, 1.5f))};
    const Transform k(Quatd(0.6, 0.0, 0.0, 0.8), Vec3d(10.0, 0.0, -4.0), Vec3d(2.0, 2.0, 2.0));
    ClothCollisionData external(allocator);
    ClothCollisionSphere existing;
    existing.radius = 9.0f;
    REQUIRE(external.spheres.TryPushBack(existing));
    REQUIRE(external.usedBones.TryPushBack(3));
    REQUIRE(AppendClothCollisionSource(cache, Span<const Transform3f>(bones, 1), k, external));
    REQUIRE(external.spheres.Size() == 4);
    CHECK(external.spheres[0].radius == 9.0f);
    CHECK(external.usedBones.Size() == 1);

    // 범위 밖 뼈(5): K만 건다.
    CHECK(external.spheres[1].bone == -1);
    CHECK(external.spheres[1].radius == 1.5f * 2.0f);
    const Vec3d direct = k.rotation.RotateVector(Vec3d(1.0, -2.0, 0.5) * k.scale) + k.translation;
    CHECK(SourceSameVecd(external.spheres[1].localPosition, direct));

    // 뼈 0: K(뼈(점))와 같은 곳이고 반경은 1.5 × 2배다.
    const Transform3d bone = bones[0].ToTransform3d();
    for (usize index = 2; index < 4; ++index) {
        const Vec3d local = cache.spheres[index - 1].localPosition;
        const Vec3d boned = bone.rotation.RotateVector(local * bone.scale) + bone.translation;
        const Vec3d expected = k.rotation.RotateVector(boned * k.scale) + k.translation;
        CHECK(SourceNear(external.spheres[index].localPosition, expected, 1.0e-5));
        CHECK(external.spheres[index].radius == 2.0f * 3.0f);
        CHECK(external.spheres[index].bone == -1);
    }

    REQUIRE(external.connections.Size() == 1);
    CHECK(external.connections[0].sphere0 == 2);
    CHECK(external.connections[0].sphere1 == 3);

    // 같은 컴포넌트(항등 K): 뼈 transform만 건다.
    ClothCollisionData same(allocator);
    REQUIRE(AppendClothCollisionSource(cache, Span<const Transform3f>(bones, 1),
                                       Transform::Identity(), same));
    CHECK(SourceSameVecd(same.spheres[0].localPosition, Vec3d(1.0, -2.0, 0.5)));
    CHECK(same.spheres[1].radius == 3.0f);
}

// 11.7.6절: 원천 둘이면 두 번째 원천의 연결은 자기 구를 가리킨다(UE는 연결 수를 더해 엉뚱한 구를
// 가리킨다 — 고친다).
TEST(ClothCollisionSource_TwoSources) {
    SystemAllocator allocator;
    ClothCollisionSourceShapes first(allocator);
    REQUIRE(SourceCache(first, 0));
    ClothCollisionSourceShapes second(allocator);
    REQUIRE(SourceCache(second, 0));
    const Transform3f bones[] = {Transform3f::Identity()};
    ClothCollisionData external(allocator);
    REQUIRE(AppendClothCollisionSource(first, Span<const Transform3f>(bones, 1),
                                       Transform::Identity(), external));
    REQUIRE(AppendClothCollisionSource(second, Span<const Transform3f>(bones, 1),
                                       Transform::Identity(), external));
    REQUIRE(external.spheres.Size() == 6);
    REQUIRE(external.connections.Size() == 2);
    CHECK(external.connections[0].sphere0 == 1);
    CHECK(external.connections[0].sphere1 == 2);
    CHECK(external.connections[1].sphere0 == 4);
    CHECK(external.connections[1].sphere1 == 5);
    // 외부 목록 검사를 지난다(UE 번호 (2, 3)이면 첫 원천 구를 잇는다).
    CHECK(cloth_solver::ValidExternalCollisions(external));
}

// 11.7.6절: 읽는 뼈·K가 IsValid가 아니거나 캐시 연결이 잘못되면 InvalidArgument이고 out은
// 그대로다. 읽지 않는 뼈(범위 밖 번호가 가리키지 않는 칸)는 보지 않는다.
TEST(ClothCollisionSource_Invalid) {
    SystemAllocator allocator;
    ClothCollisionSourceShapes cache(allocator);
    REQUIRE(SourceCache(cache, 0));
    const float nan = platform::PlatformMath::QuietNaN<float>();
    const Transform3f bad[] = {
        Transform3f(Quat::Identity(), Vec3(nan, 0.0f, 0.0f), Vec3(1.0f, 1.0f, 1.0f)),
        Transform3f::Identity()};
    const Transform3f good[] = {
        Transform3f::Identity(),
        Transform3f(Quat::Identity(), Vec3(nan, 0.0f, 0.0f), Vec3(1.0f, 1.0f, 1.0f))};
    ClothCollisionData external(allocator);
    const auto badBone = AppendClothCollisionSource(cache, Span<const Transform3f>(bad, 2),
                                                    Transform::Identity(), external);
    CHECK(!badBone);
    CHECK(badBone.Error() == ErrorCode::InvalidArgument);
    CHECK(external.spheres.Size() == 0);

    Transform broken = Transform::Identity();
    broken.rotation = Quatd(0.0, 0.0, 0.0, 2.0);
    const auto badToCloth =
        AppendClothCollisionSource(cache, Span<const Transform3f>(good, 2), broken, external);
    CHECK(!badToCloth);
    CHECK(badToCloth.Error() == ErrorCode::InvalidArgument);

    ClothCollisionSourceShapes wrong(allocator);
    REQUIRE(SourceCache(wrong, 0));
    wrong.connections[0].sphere1 = 3;
    const auto badConnection = AppendClothCollisionSource(wrong, Span<const Transform3f>(good, 2),
                                                          Transform::Identity(), external);
    CHECK(!badConnection);
    CHECK(badConnection.Error() == ErrorCode::InvalidArgument);
    CHECK(external.spheres.Size() == 0);
    CHECK(external.connections.Size() == 0);

    // 뼈 1은 어느 구도 읽지 않는다.
    REQUIRE(AppendClothCollisionSource(cache, Span<const Transform3f>(good, 2),
                                       Transform::Identity(), external));
    CHECK(external.spheres.Size() == 3);
}

// 끝에서 끝: 원천 캡슐을 외부 목록으로 넣으면 그 위에 떨어진 천이 두께만큼 떨어져 멈춘다.
TEST(ClothCollisionSource_EndToEnd) {
    SystemAllocator allocator;
    ClothCollisionSourceShapes cache(allocator);
    ClothCollisionSphere end;
    end.bone = 0;
    end.radius = 20.0f;
    end.localPosition = Vec3d(-20.0, 0.0, 0.0);
    REQUIRE(cache.spheres.TryPushBack(end));
    end.localPosition = Vec3d(30.0, 0.0, 0.0);
    REQUIRE(cache.spheres.TryPushBack(end));
    ClothCollisionConnection connection;
    connection.sphere0 = 0;
    connection.sphere1 = 1;
    REQUIRE(cache.connections.TryPushBack(connection));
    // 원천 뼈가 캡슐 축을 천 아래(y = 7, z = −20)로 옮긴다.
    const Transform3f sourceBones[] = {
        Transform3f(Quat::Identity(), Vec3(0.0f, 7.0f, -20.0f), Vec3(1.0f, 1.0f, 1.0f))};
    ClothCollisionData external(allocator);
    REQUIRE(AppendClothCollisionSource(cache, Span<const Transform3f>(sourceBones, 1),
                                       Transform::Identity(), external));

    ClothingData data(allocator);
    REQUIRE(SourceCloth(data, allocator));
    ClothSolverFrame frame;
    frame.timeStepSmoothing = false;
    frame.deltaTime = SourceDelta;
    frame.boneMatrices = Span<const Mat4>(SourceBoneMatrices, 1);
    frame.boneTransforms = Span<const Transform3f>(SourceIdentityBones, 1);
    frame.externalCollisions = &external;
    ClothSolver solver(allocator);
    REQUIRE(solver.AddCloth(data, frame));
    REQUIRE(solver.SetActiveLod(0, 0));
    for (int32 step = 0; step < 60; ++step) {
        REQUIRE(solver.Step(frame));
    }

    const ClothSolverState& state = ClothSolverTestAccess::State(solver);
    REQUIRE(state.externalShapes.Size() == 1);
    CHECK(state.externalShapes[0].kind == ClothCollisionShapeKind::Capsule);
    const ClothCollisionParticles& particles = state.cloths[0].externalParticles;
    for (uint32 i = 0; i < 3; ++i) {
        const Vec3 local = particles.r[0].UnrotateVector(solver.Positions(0)[i] - particles.x[0]);
        Vec3d normal;
        const double phi = cloth_solver::ClothCollisionPhi(state.externalShapes[0],
                                                           Vec3d(static_cast<double>(local.x),
                                                                 static_cast<double>(local.y),
                                                                 static_cast<double>(local.z)),
                                                           normal);
        CHECK(phi >= 1.0 - 1.0e-3);
        CHECK(phi < 1.5);
    }
}

} // namespace cloth_collision_source_tests_file
