// SkeletalMeshComponent 뼈 body weld 시험이다(Docs/Design/PhysicsModule 9.9.7절 PH9e8a): 시뮬레이션
// 뼈 socket에 WeldTo하면 그 뼈 body에 합쳐짐(질량·ray hit — 뼈 이름 None), 풀기, 떨어지는 뼈를
// 따라감, 자식 직접 이동의 다시 합치기, weldToKinematicParent면 kinematic 뼈에 합치고 mesh 이동을
// 따라감, skeletal 물리 상태 파괴의 풀기(다시 만든 래그돌은 합치지 않음).
#include "RagdollTestSupport.h"

#include <World/Physics/HitResult.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/WorldCollision.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/ShapeComponent.generated.h>

namespace rocks::test::skeletal_mesh_bone_weld_tests_file {

using ragdoll_test_support::ArmBody;
using ragdoll_test_support::BoneSpacing;
using ragdoll_test_support::HandBody;
using ragdoll_test_support::Near;
using ragdoll_test_support::Ragdoll;
using skinned_mesh_component_tests_file::EmptyActor;

namespace {

// 상자 반 크기(cm)와 뼈 위 높이(cm)다.
constexpr double BoxHalf = 2.0;
constexpr double BoxHeight = 30.0;
// 자식 직접 이동·mesh 이동 거리(cm)다.
constexpr double Lift = 20.0;
constexpr double Shift = 30.0;
// ray 시작·끝 높이(cm)다.
constexpr double TraceReach = 1000.0;
// 떨어지는 프레임 수와 떨어졌다고 볼 거리(cm)다.
constexpr int FallFrames = 10;
constexpr double FallDistance = 1.0;
// 뼈 x 자리(cm)다(root 0 → arm → hand).
constexpr double ArmX = BoneSpacing;
constexpr double HandX = BoneSpacing * 2.0;

bool NearLocation(const Vec3d& value, const Vec3d& expected) noexcept {
    return Near(value.x, expected.x) && Near(value.y, expected.y) && Near(value.z, expected.z);
}

// constraint 없는 래그돌이다(arm 시뮬레이션·root·hand kinematic). gravity면 중력을 켠다.
ObjectHandle SpawnLoose(Ragdoll& rig, bool gravity) noexcept {
    SharedPtr<PhysicsAssetShared> physics =
        rig.MakeMutablePhysics(BodyCollisionResponse::Enabled, false);
    if (!physics) {
        return {};
    }

    return rig.Spawn(
        [&](SkeletalMeshComponent& component) noexcept { component.SetEnableGravity(gravity); },
        SharedPtr<const PhysicsAssetShared>(Move(physics)));
}

PhysicsBodyHandle BodyOf(Ragdoll& rig, ObjectHandle mesh, int32 body) noexcept {
    PhysicsBodyHandle handle;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        REQUIRE(component.PhysicsBodies().Size() > static_cast<usize>(body));
        handle = component.PhysicsBodies()[static_cast<usize>(body)];
    });
    return handle;
}

// 다른 Actor에 상자(물리 충돌)를 (x, 0, BoxHeight)에 만들고 mesh socket에 WeldTo한다.
ObjectHandle WeldBox(Ragdoll& rig, ObjectHandle mesh, double x, StringView socket,
                     bool weldToKinematicParent = false) noexcept {
    World& world = *rig.fixture.world;
    auto actor = world.SpawnActor<EmptyActor>(SpawnParams{});
    if (!actor) {
        return {};
    }

    auto added = world.AddComponent<BoxComponent>(actor.Value());
    if (!added) {
        return {};
    }

    const ObjectHandle box = added.Value();
    auto configured = world.With<BoxComponent>(box, [&](BoxComponent& component) noexcept {
        if (!component.SetBoxExtent(Vec3d(BoxHalf, BoxHalf, BoxHalf)) ||
            !component.SetCollisionEnabled(CollisionEnabled::QueryAndPhysics) ||
            !component.SetCollisionObjectType(CollisionChannel::PhysicsBody) ||
            !component.SetCollisionResponseToAllChannels(CollisionResponse::Block) ||
            !component.SetWorldLocationAndRotation(Vec3d(x, 0.0, BoxHeight),
                                                   component.WorldQuaternion())) {
            return false;
        }

        component.WeldTo(mesh, socket, weldToKinematicParent);
        return true;
    });
    return configured && configured.Value() ? box : ObjectHandle{};
}

template <class Fn>
void InspectBox(Ragdoll& rig, ObjectHandle box, Fn&& fn) noexcept {
    auto called = rig.fixture.world->With<BoxComponent>(box, [&](BoxComponent& component) noexcept {
        fn(component);
        return true;
    });
    CHECK(called && called.Value());
}

bool Welded(Ragdoll& rig, ObjectHandle box) noexcept {
    bool welded = false;
    InspectBox(rig, box, [&](BoxComponent& component) noexcept { welded = component.IsWelded(); });
    return welded;
}

bool HasOwnBody(Ragdoll& rig, ObjectHandle box) noexcept {
    bool own = false;
    InspectBox(rig, box,
               [&](BoxComponent& component) noexcept { own = !component.PhysicsBody().IsNull(); });
    return own;
}

Vec3d BoxLocation(Ragdoll& rig, ObjectHandle box) noexcept {
    Vec3d location;
    InspectBox(rig, box,
               [&](BoxComponent& component) noexcept { location = component.WorldLocation(); });
    return location;
}

// (x, y) 위에서 아래로 쏜 PhysicsBody 물체 ray의 첫 hit다.
bool TraceDown(Ragdoll& rig, double x, double y, HitResult& hit) noexcept {
    return LineTraceFirst(
        *rig.fixture.world, Vec3d(x, y, TraceReach), Vec3d(x, y, -TraceReach),
        QueryFilter::ByObjectTypes(CollisionObjectTypeBit(CollisionChannel::PhysicsBody)), {}, hit);
}

} // namespace

// 시뮬레이션 뼈(arm) socket에 WeldTo하면 그 뼈 body에 합쳐진다: 자기 body가 없고 arm 질량이 늘며,
// 위에서 쏜 ray가 상자 윗면을 상자 컴포넌트로 맞힌다(뼈 이름 None — UE 자식 BodySetup). 풀면 자기
// body가 생기고 arm 질량이 돌아온다.
TEST(SkeletalPhysics_BoneWeldIntoSimulatingBone) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnLoose(rig, false);
    REQUIRE(!mesh.IsNull());
    rig.Frames(1);
    const PhysicsBodyHandle arm = BodyOf(rig, mesh, ArmBody);
    const double armMass = rig.Read(arm).mass;
    const ObjectHandle box = WeldBox(rig, mesh, ArmX, "arm");
    REQUIRE(!box.IsNull());
    REQUIRE(Welded(rig, box));
    InspectBox(rig, box, [&](BoxComponent& component) noexcept {
        CHECK(component.WeldRoot() == mesh);
        // weld면 루트 body다(UE GetBodyInstance — WeldParent).
        CHECK(component.PhysicsBody() == arm);
    });
    CHECK(rig.Read(arm).mass > armMass);

    HitResult hit;
    REQUIRE(TraceDown(rig, ArmX, 0.0, hit));
    CHECK(hit.component == box);
    CHECK(hit.boneName.IsNone());
    CHECK(Near(hit.impactPoint.z, BoxHeight + BoxHalf));

    InspectBox(rig, box, [](BoxComponent& component) noexcept { component.UnWeldFromParent(); });
    CHECK(!Welded(rig, box));
    CHECK(HasOwnBody(rig, box));
    CHECK(Near(rig.Read(arm).mass, armMass));
    REQUIRE(TraceDown(rig, ArmX, 0.0, hit));
    CHECK(hit.component == box);
}

// 합친 형상은 뼈 body와 같이 떨어지고, 상자 컴포넌트도 socket 부착으로 arm body와 같은 만큼
// 움직인다(부모에서 전해진 변경이라 다시 합치지 않는다).
TEST(SkeletalPhysics_BoneWeldFollowsFallingBone) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnLoose(rig, true);
    REQUIRE(!mesh.IsNull());
    const ObjectHandle box = WeldBox(rig, mesh, ArmX, "arm");
    REQUIRE(!box.IsNull());
    REQUIRE(Welded(rig, box));
    const PhysicsBodyHandle arm = BodyOf(rig, mesh, ArmBody);
    const Vec3d armStart = rig.Read(arm).location;
    const Vec3d boxStart = BoxLocation(rig, box);

    rig.Frames(FallFrames);
    const Vec3d armMoved = rig.Read(arm).location - armStart;
    CHECK(armMoved.z < -FallDistance);
    CHECK(NearLocation(BoxLocation(rig, box) - boxStart, armMoved));
    CHECK(Welded(rig, box));

    HitResult hit;
    REQUIRE(TraceDown(rig, ArmX, 0.0, hit));
    CHECK(hit.component == box);
    CHECK(Near(hit.impactPoint.z, BoxHeight + BoxHalf + armMoved.z));
}

// 자식을 직접 옮기면 지금 뼈 body 자세 기준으로 다시 합친다(UE SetWeldedBodyTransform): 질량은
// 같고 ray가 새 윗면을 맞힌다.
TEST(SkeletalPhysics_BoneWeldRewelds) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnLoose(rig, false);
    REQUIRE(!mesh.IsNull());
    const ObjectHandle box = WeldBox(rig, mesh, ArmX, "arm");
    REQUIRE(!box.IsNull());
    REQUIRE(Welded(rig, box));
    const PhysicsBodyHandle arm = BodyOf(rig, mesh, ArmBody);
    const double weldedMass = rig.Read(arm).mass;

    InspectBox(rig, box, [](BoxComponent& component) noexcept {
        CHECK(component.SetWorldLocationAndRotation(
            component.WorldLocation() + Vec3d(0.0, 0.0, Lift), component.WorldQuaternion()));
    });
    CHECK(Welded(rig, box));
    CHECK(Near(rig.Read(arm).mass, weldedMass));
    HitResult hit;
    REQUIRE(TraceDown(rig, ArmX, 0.0, hit));
    CHECK(hit.component == box);
    CHECK(Near(hit.impactPoint.z, BoxHeight + Lift + BoxHalf));
}

// kinematic 뼈(hand)는 weldToKinematicParent면 합친다. mesh를 옮기면 뼈 body 갱신과 같이 합친
// 형상도 간다.
TEST(SkeletalPhysics_BoneWeldToKinematicBone) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnLoose(rig, false);
    REQUIRE(!mesh.IsNull());
    const ObjectHandle box = WeldBox(rig, mesh, HandX, "hand", true);
    REQUIRE(!box.IsNull());
    REQUIRE(Welded(rig, box));

    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetWorldLocationAndRotation(
            component.WorldLocation() + Vec3d(0.0, Shift, 0.0), component.WorldQuaternion()));
    });
    rig.Frames(1);
    CHECK(Welded(rig, box));
    CHECK(NearLocation(BoxLocation(rig, box), Vec3d(HandX, Shift, BoxHeight)));
    HitResult hit;
    REQUIRE(TraceDown(rig, HandX, Shift, hit));
    CHECK(hit.component == box);
    CHECK(Near(hit.impactPoint.z, BoxHeight + BoxHalf));
}

// skeletal 물리 상태를 지우면(충돌 끔) 뼈 body를 지우기 전에 weld 자식을 풀고 자식은 자기 body를
// 만든다. 다시 켜서 만든 래그돌은 자식을 합치지 않는다(UE skeletal ApplyWeldOnChildren 없음).
TEST(SkeletalPhysics_BoneWeldReleasedWithPhysicsState) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnLoose(rig, false);
    REQUIRE(!mesh.IsNull());
    const ObjectHandle box = WeldBox(rig, mesh, ArmX, "arm");
    REQUIRE(!box.IsNull());
    REQUIRE(Welded(rig, box));

    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetCollisionEnabled(CollisionEnabled::NoCollision));
        CHECK(component.PhysicsBodies().IsEmpty());
    });
    CHECK(!Welded(rig, box));
    CHECK(HasOwnBody(rig, box));

    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetCollisionEnabled(CollisionEnabled::QueryAndPhysics));
        CHECK(!component.PhysicsBodies().IsEmpty());
    });
    CHECK(!Welded(rig, box));
    CHECK(HasOwnBody(rig, box));
    rig.Frames(1);
    HitResult hit;
    REQUIRE(TraceDown(rig, ArmX, 0.0, hit));
    CHECK(hit.component == box);
}

} // namespace rocks::test::skeletal_mesh_bone_weld_tests_file
