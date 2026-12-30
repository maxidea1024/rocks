// SkeletalMeshComponent 뼈 body weld 시험이다(Docs/Design/PhysicsModule 9.9.7절 PH9e8a): 시뮬레이션
// 뼈 socket에 WeldTo하면 그 뼈 body에 합쳐짐(질량·ray hit — 뼈 이름 None), 풀기, 떨어지는 뼈를
// 따라감, 자식 직접 이동의 다시 합치기, weldToKinematicParent면 kinematic 뼈에 합치고 mesh 이동을
// 따라감, skeletal 물리 상태 파괴·컴포넌트 파괴의 풀기(다시 만든 래그돌은 합치지 않음), 손자 weld
// 옮기기, 운동 전환에도 weld 유지, weld 자식 body API를 뼈 body로(PH9e8b), 물리 handle·constraint
// 컴포넌트가 weld 자식을 고르면 뼈 body(PH9e9 — 9.9.8절).
#include "RagdollTestSupport.h"

#include <Base/InitializerList.h>
#include <World/ActorPlacement.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/PhysicsConstraintComponent.generated.h>
#include <World/Physics/PhysicsConstraintComponent.h>
#include <World/Physics/PhysicsHandleComponent.generated.h>
#include <World/Physics/PhysicsHandleComponent.h>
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
using ragdoll_test_support::RootBody;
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
// 전달 시험의 arm 속도(cm/s)와 감쇠 값이다.
constexpr double Speed = 50.0;
constexpr float Damping = 0.5f;
// 시뮬레이션 body가 잠드는 프레임 수와 전달 시험의 질량 scale이다. 잠듦은 Jolt 판정(문턱 아래
// 속도로 기본 mTimeBeforeSleep 0.5초 = 60 Hz 30프레임)이라 여유를 둔 값이다.
constexpr int SleepFrames = 45;
constexpr float BoxMassScale = 2.0f;
// handle이 끄는 프레임 수·허용 거리(cm)와 constraint가 붙잡는 프레임 수·허용 거리(cm)다.
constexpr int PullFrames = 90;
constexpr double PullTolerance = 3.0;
constexpr int HoldFrames = 30;
constexpr double HoldTolerance = 1.0;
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

// constraint 없고 중력 없는 래그돌에서 root(Default)도 시뮬레이션한다(root·arm 시뮬레이션, hand
// kinematic).
ObjectHandle SpawnSimulatingRoot(Ragdoll& rig) noexcept {
    SharedPtr<PhysicsAssetShared> physics =
        rig.MakeMutablePhysics(BodyCollisionResponse::Enabled, false);
    if (!physics) {
        return {};
    }

    return rig.Spawn(
        [](SkeletalMeshComponent& component) noexcept {
            component.SetEnableGravity(false);
            component.SetSimulatePhysics(true);
        },
        SharedPtr<const PhysicsAssetShared>(Move(physics)));
}

// 깨움 이벤트 시험이 세는 잠듦 수다(arm·root에 weld한 상자마다).
struct WakeCounts {
    static inline ObjectHandle armBox;
    static inline ObjectHandle rootBox;
    static inline int armSleeps = 0;
    static inline int rootSleeps = 0;

    static void Reset() noexcept {
        armBox = {};
        rootBox = {};
        armSleeps = 0;
        rootSleeps = 0;
    }

    static void OnSleep(WeakObjectRef<PrimitiveComponent> component) noexcept {
        if (component.Handle() == armBox) {
            ++armSleeps;
        } else if (component.Handle() == rootBox) {
            ++rootSleeps;
        }
    }
};

PhysicsBodyHandle BodyOf(Ragdoll& rig, ObjectHandle mesh, int32 body) noexcept {
    PhysicsBodyHandle handle;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        REQUIRE(component.PhysicsBodies().Size() > static_cast<usize>(body));
        handle = component.PhysicsBodies()[static_cast<usize>(body)];
    });
    return handle;
}

// 상자를 물리 충돌(PhysicsBody 물체)로 두고 location에 놓는다.
bool ConfigureBox(BoxComponent& component, const Vec3d& location) noexcept {
    return component.SetBoxExtent(Vec3d(BoxHalf, BoxHalf, BoxHalf)).IsOk() &&
           component.SetCollisionEnabled(CollisionEnabled::QueryAndPhysics).IsOk() &&
           component.SetCollisionObjectType(CollisionChannel::PhysicsBody).IsOk() &&
           component.SetCollisionResponseToAllChannels(CollisionResponse::Block).IsOk() &&
           component.SetWorldLocationAndRotation(location, component.WorldQuaternion()).IsOk();
}

// 다른 Actor에 상자(물리 충돌)를 (x, 0, BoxHeight)에 만들고 mesh socket에 WeldTo한다.
// wakeEvents면 깨움 이벤트를 켜고 잠듦을 WakeCounts로 센다. simulate면 weld 전에 자기 시뮬레이션을
// 켠다.
ObjectHandle WeldBox(Ragdoll& rig, ObjectHandle mesh, double x, StringView socket,
                     bool weldToKinematicParent = false, bool wakeEvents = false,
                     bool simulate = false) noexcept {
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
        if (!ConfigureBox(component, Vec3d(x, 0.0, BoxHeight))) {
            return false;
        }

        if (wakeEvents) {
            component.SetGenerateWakeEvents(true);
            (void)component.componentSleep.TryAddLambda(
                [](WeakObjectRef<PrimitiveComponent> slept) noexcept {
                    WakeCounts::OnSleep(slept);
                });
        }

        component.SetEnableGravity(false);
        component.SetSimulatePhysics(simulate);
        return true;
    });
    if (!configured || !configured.Value()) {
        return {};
    }

    // 시뮬레이션하는 component는 시작할 때 부모에서 떨어진다. 그 뒤에 합친다.
    if (simulate) {
        rig.Frames(1);
    }

    auto welded = world.With<BoxComponent>(box, [&](BoxComponent& component) noexcept {
        component.WeldTo(mesh, socket, weldToKinematicParent);
    });
    return welded ? box : ObjectHandle{};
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

// weld 자식의 body API는 weld body(arm)에 한다(UE GetBodyInstance()의 WeldParent — PH9e8b): 질량은
// arm body 질량이고 skeletal 합과 다르다. 속도는 arm에 하고 hand는 그대로다. 중력 끔은 arm만이고
// skeletal 값(루트 body)은 그대로다. 감쇠는 arm 값이고, 깨움·깨어 있음은 arm 기준이다.
TEST(SkeletalPhysics_BoneWeldForwardsApiToBone) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnLoose(rig, true);
    REQUIRE(!mesh.IsNull());
    const ObjectHandle box = WeldBox(rig, mesh, ArmX, "arm");
    REQUIRE(!box.IsNull());
    REQUIRE(Welded(rig, box));
    const PhysicsBodyHandle arm = BodyOf(rig, mesh, ArmBody);
    const PhysicsBodyHandle hand = BodyOf(rig, mesh, HandBody);

    float boxMass = 0.0f;
    float meshMass = 0.0f;
    InspectBox(rig, box, [&](BoxComponent& component) noexcept { boxMass = component.GetMass(); });
    rig.Inspect(mesh,
                [&](SkeletalMeshComponent& component) noexcept { meshMass = component.GetMass(); });
    CHECK(Near(boxMass, rig.Read(arm).mass));
    CHECK(rig.Read(hand).mass > 0.0);
    CHECK(meshMass > boxMass);

    InspectBox(rig, box, [](BoxComponent& component) noexcept {
        component.SetPhysicsLinearVelocity(Vec3d(0.0, Speed, 0.0));
        CHECK(Near(component.GetPhysicsLinearVelocity().y, Speed));
    });
    CHECK(Near(rig.Read(arm).linearVelocity.y, Speed));
    CHECK(NearLocation(rig.Read(hand).linearVelocity, Vec3d::Zero()));

    InspectBox(rig, box, [](BoxComponent& component) noexcept {
        component.SetPhysicsLinearVelocity(Vec3d::Zero());
        component.SetEnableGravity(false);
        CHECK(!component.IsGravityEnabled());
        component.SetLinearDamping(Damping);
        CHECK(component.GetLinearDamping() == Damping);
        component.WakeRigidBody();
        CHECK(component.RigidBodyIsAwake());
    });
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        CHECK(component.IsGravityEnabled());
        CHECK(component.GetLinearDamping() != Damping);
    });
    const double armHeight = rig.Read(arm).location.z;
    rig.Frames(FallFrames);
    CHECK(Near(rig.Read(arm).location.z, armHeight));
}

// 상자에 weld된 손자는 상자가 뼈 body에 합쳐질 때 같이 뼈 body로 간다(WeldInto 자손 옮기기 —
// UE Weld의 ShapeToBodiesMap 다시 weld).
TEST(SkeletalPhysics_BoneWeldMovesNestedWelds) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnLoose(rig, false);
    REQUIRE(!mesh.IsNull());
    World& world = *rig.fixture.world;
    auto actor = world.SpawnActor<EmptyActor>(SpawnParams{});
    REQUIRE(actor);
    auto boxAdded = world.AddComponent<BoxComponent>(actor.Value());
    auto leafAdded = world.AddComponent<BoxComponent>(actor.Value());
    REQUIRE(boxAdded && leafAdded);
    const ObjectHandle box = boxAdded.Value();
    const ObjectHandle leaf = leafAdded.Value();
    InspectBox(rig, box, [](BoxComponent& component) noexcept {
        CHECK(ConfigureBox(component, Vec3d(ArmX, 0.0, BoxHeight)));
        component.SetEnableGravity(false);
        component.SetSimulatePhysics(true);
    });
    InspectBox(rig, leaf, [&](BoxComponent& component) noexcept {
        CHECK(ConfigureBox(component, Vec3d(ArmX, 0.0, BoxHeight + Lift)));
        component.WeldTo(box);
    });
    REQUIRE(Welded(rig, leaf));

    InspectBox(rig, box, [&](BoxComponent& component) noexcept { component.WeldTo(mesh, "arm"); });
    REQUIRE(Welded(rig, box));
    const PhysicsBodyHandle arm = BodyOf(rig, mesh, ArmBody);
    InspectBox(rig, leaf, [&](BoxComponent& component) noexcept {
        CHECK(component.WeldRoot() == mesh);
        CHECK(component.PhysicsBody() == arm);
    });
    HitResult hit;
    REQUIRE(TraceDown(rig, ArmX, 0.0, hit));
    CHECK(hit.component == leaf);
    CHECK(Near(hit.impactPoint.z, BoxHeight + Lift + BoxHalf));
}

// 뼈 body가 시뮬레이션에서 kinematic으로 바뀌어도 weld는 남는다(UE — 운동 전환은 형상을 두고
// WeldParent를 바꾸지 않는다).
TEST(SkeletalPhysics_BoneWeldSurvivesMotionSwitch) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnLoose(rig, false);
    REQUIRE(!mesh.IsNull());
    const ObjectHandle box = WeldBox(rig, mesh, ArmX, "arm");
    REQUIRE(!box.IsNull());
    REQUIRE(Welded(rig, box));
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        component.SetAllBodiesSimulatePhysics(false);
        CHECK(!component.IsBodySimulating(ArmBody));
    });
    rig.Frames(1);
    CHECK(Welded(rig, box));
    HitResult hit;
    REQUIRE(TraceDown(rig, ArmX, 0.0, hit));
    CHECK(hit.component == box);
}

// skeletal 컴포넌트를 지워도 weld 자식이 풀리고 자기 body를 만든다.
TEST(SkeletalPhysics_BoneWeldReleasedOnDestroy) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnLoose(rig, false);
    REQUIRE(!mesh.IsNull());
    const ObjectHandle box = WeldBox(rig, mesh, ArmX, "arm");
    REQUIRE(!box.IsNull());
    REQUIRE(Welded(rig, box));
    REQUIRE(rig.fixture.world->DestroyComponent(mesh));
    rig.Frames(1);
    CHECK(!Welded(rig, box));
    CHECK(HasOwnBody(rig, box));
    // 부모 파괴 뒤 자리는 계층 규칙(고아 처리)이 정한다. 자기 body는 그 컴포넌트 자리에 있다.
    PhysicsBodyHandle own;
    InspectBox(rig, box, [&](BoxComponent& component) noexcept { own = component.PhysicsBody(); });
    CHECK(NearLocation(rig.Read(own).location, BoxLocation(rig, box)));
}

// 깨움·잠듦 이벤트는 skeletal 루트 body에 weld된 자식만 받는다(UE DispatchWakeEvents — 자식
// WeldParent == GetBodyInstance(None)). 루트 body에 weld된 상자는 body마다(root·arm) 받고, arm에
// weld된 상자는 받지 않는다.
TEST(SkeletalPhysics_BoneWeldWakeEventsFromRootBody) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnSimulatingRoot(rig);
    REQUIRE(!mesh.IsNull());
    WakeCounts::Reset();
    WakeCounts::armBox = WeldBox(rig, mesh, ArmX, "arm", false, true);
    WakeCounts::rootBox = WeldBox(rig, mesh, 0.0, "root", false, true);
    REQUIRE(!WakeCounts::armBox.IsNull() && !WakeCounts::rootBox.IsNull());
    REQUIRE(Welded(rig, WakeCounts::armBox) && Welded(rig, WakeCounts::rootBox));

    rig.Frames(SleepFrames);
    CHECK(WakeCounts::rootSleeps == 2);
    CHECK(WakeCounts::armSleeps == 0);
}

// 전달한 재움·질량 setter는 weld body(arm)만 바꾼다(루트 body·hand는 그대로). 깨어 있음도 arm
// 기준이다.
TEST(SkeletalPhysics_BoneWeldForwardsSleepAndMass) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnSimulatingRoot(rig);
    REQUIRE(!mesh.IsNull());
    const ObjectHandle box = WeldBox(rig, mesh, ArmX, "arm");
    REQUIRE(!box.IsNull());
    REQUIRE(Welded(rig, box));
    rig.Frames(1);
    const PhysicsBodyHandle arm = BodyOf(rig, mesh, ArmBody);
    const PhysicsBodyHandle root = BodyOf(rig, mesh, RootBody);
    const double rootMass = rig.Read(root).mass;
    const double armMass = rig.Read(arm).mass;

    InspectBox(rig, box, [](BoxComponent& component) noexcept {
        component.PutRigidBodyToSleep();
        CHECK(!component.RigidBodyIsAwake());
        component.SetMassScale(BoxMassScale);
        CHECK(component.GetMassScale() == BoxMassScale);
    });
    CHECK(!rig.Read(arm).awake);
    CHECK(rig.Read(root).awake);
    CHECK(rig.Read(arm).mass > armMass);
    CHECK(Near(rig.Read(root).mass, rootMass));
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        const BodySettings* armSettings =
            component.GetBodyInstanceSettings(rig.assets.Intern("arm"));
        REQUIRE(armSettings != nullptr);
        CHECK(armSettings->massScale == BoxMassScale);
        CHECK(component.GetMassScale() != BoxMassScale);
        CHECK(component.RigidBodyIsAwake());
    });
}

// kinematic 뼈(hand)에 weld된 자식은 자기 simulatePhysics가 참이어도 시뮬레이션하지 않는다고
// 읽히고(UE IsSimulatingPhysics — WeldParent 값) 깨어 있지 않다. 시뮬레이션 뼈(arm)에 weld된
// 자식은 자기 값이 거짓이어도 시뮬레이션한다고 읽힌다.
TEST(SkeletalPhysics_BoneWeldSimulatingFromWeldBody) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnLoose(rig, false);
    REQUIRE(!mesh.IsNull());
    const ObjectHandle handBox = WeldBox(rig, mesh, HandX, "hand", true, false, true);
    const ObjectHandle armBox = WeldBox(rig, mesh, ArmX, "arm");
    REQUIRE(!handBox.IsNull() && !armBox.IsNull());
    REQUIRE(Welded(rig, handBox) && Welded(rig, armBox));
    InspectBox(rig, handBox, [](BoxComponent& component) noexcept {
        CHECK(component.GetBodySettings().simulatePhysics);
        CHECK(!component.IsSimulatingPhysics());
        component.WakeRigidBody();
        CHECK(!component.RigidBodyIsAwake());
    });
    InspectBox(rig, armBox, [](BoxComponent& component) noexcept {
        CHECK(!component.GetBodySettings().simulatePhysics);
        CHECK(component.IsSimulatingPhysics());
    });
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

// 9.9.8절: 물리 handle·constraint 컴포넌트가 arm에 weld된 상자를 고르면(뼈 이름 None) 그 weld
// body, 곧 arm body를 잡고 묶는다(UE GetBodyInstance — WeldParent). handle로 상자를 끌어 올리면
// arm이 따라 올라가고, 놓은 뒤 arm 원점을 월드에 묶으면 중력 아래에서도 arm이 머문다.
TEST(SkeletalPhysics_BoneWeldHelpersTargetBoneBody) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnLoose(rig, true);
    REQUIRE(!mesh.IsNull());
    const ObjectHandle box = WeldBox(rig, mesh, ArmX, "arm");
    REQUIRE(!box.IsNull());
    REQUIRE(Welded(rig, box));
    const PhysicsBodyHandle arm = BodyOf(rig, mesh, ArmBody);
    ObjectHandle owner;
    rig.Inspect(mesh,
                [&](SkeletalMeshComponent& component) noexcept { owner = component.GetOwner(); });
    REQUIRE(!owner.IsNull());
    World& world = *rig.fixture.world;

    auto handle = world.AddComponent<PhysicsHandleComponent>(owner);
    REQUIRE(handle);
    const Vec3d armStart = rig.Read(arm).location;
    const Vec3d boxStart = BoxLocation(rig, box);
    const Vec3d lift(0.0, 0.0, Lift);
    CHECK(world.With<PhysicsHandleComponent>(
        handle.Value(), [&](PhysicsHandleComponent& value) noexcept {
            value.SetInterpolateTarget(false);
            CHECK(value.GrabComponentAtLocation(box, Name(), boxStart));
            CHECK(value.GetGrabbedComponent() == box);
            CHECK(value.SetTargetLocation(boxStart + lift));
        }));
    rig.Frames(PullFrames);
    CHECK((rig.Read(arm).location - (armStart + lift)).Length() < PullTolerance);
    CHECK((BoxLocation(rig, box) - (boxStart + lift)).Length() < PullTolerance);
    CHECK(Welded(rig, box));
    CHECK(world.With<PhysicsHandleComponent>(
        handle.Value(), [](PhysicsHandleComponent& value) noexcept { value.ReleaseComponent(); }));

    auto constraint = world.AddComponent<PhysicsConstraintComponent>(owner);
    REQUIRE(constraint);
    const Vec3d armHeld = rig.Read(arm).location;
    CHECK(world.With<PhysicsConstraintComponent>(
        constraint.Value(), [&](PhysicsConstraintComponent& value) noexcept {
            CHECK(value.SetWorldLocationAndRotation(armHeld, value.WorldQuaternion()));
            value.SetConstrainedComponents(box, Name(), {}, Name());
            CHECK(!value.ConstraintHandle().IsNull());
        }));
    rig.Frames(HoldFrames);
    CHECK((rig.Read(arm).location - armHeld).Length() < HoldTolerance);
}

// 서버가 위치를 정하는 루트 mesh의 래그돌은 멈춘다(게임 네트워킹 6.33절). 켜 둔 값은 남아서, 그
// 뼈에 합치는 자식의 시뮬레이션 설정을 끄지 않고 놓으면 이어서 떨어진다. 다시 만든 body도 같다.
TEST(SkeletalPhysics_ServerMovedRagdollWaits) {
    for (const bool recreate : {false, true}) {
        Ragdoll rig;
        REQUIRE(rig.ready);
        World& world = *rig.fixture.world;
        const ObjectHandle mesh = SpawnLoose(rig, true);
        REQUIRE(!mesh.IsNull());
        ObjectHandle owner;
        rig.Inspect(
            mesh, [&](SkeletalMeshComponent& component) noexcept { owner = component.GetOwner(); });
        REQUIRE(world.With<Actor>(
            owner, [&](Actor& value) noexcept { return value.SetRootComponent(mesh); }));
        REQUIRE(world.MarkActorReceived(owner) && world.SetActorMovedByServer(owner, true));
        if (recreate) {
            rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
                CHECK(component.SetCollisionEnabled(CollisionEnabled::NoCollision));
                CHECK(component.SetCollisionEnabled(CollisionEnabled::QueryAndPhysics));
            });
        }

        const Vec3d start = rig.Read(BodyOf(rig, mesh, ArmBody)).location;
        // 시뮬레이션하는 상자를 받는 동안 합친다.
        const ObjectHandle box = WeldBox(rig, mesh, ArmX, "arm", false, false, true);
        REQUIRE(!box.IsNull());
        CHECK(Welded(rig, box));
        InspectBox(rig, box, [](BoxComponent& component) noexcept {
            CHECK(component.GetBodySettings().simulatePhysics);
        });
        rig.Frames(FallFrames);
        CHECK(NearLocation(rig.Read(BodyOf(rig, mesh, ArmBody)).location, start));
        rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
            CHECK(!component.IsBodySimulating(ArmBody));
            // 받는 동안 켜고 꺼도 body는 움직이지 않고 값만 남는다.
            component.SetAllBodiesSimulatePhysics(false);
            component.SetAllBodiesSimulatePhysics(true);
            CHECK(!component.IsBodySimulating(ArmBody));
        });
        rig.Frames(FallFrames);
        CHECK(NearLocation(rig.Read(BodyOf(rig, mesh, ArmBody)).location, start));

        REQUIRE(world.ReleaseReceivedActor(owner));
        rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
            CHECK(component.IsBodySimulating(ArmBody));
        });
        rig.Frames(FallFrames);
        CHECK(rig.Read(BodyOf(rig, mesh, ArmBody)).location.z < start.z - FallDistance);
        CHECK(Welded(rig, box));
    }
}

// 배치를 서버에서 받는, 루트가 아닌 mesh의 래그돌은 이쪽 화면만의 것이라 계속 돈다. 루트 body가
// 떨어져도 컴포넌트는 서버가 준 자리에 있고, 풀면 다시 body를 따라간다.
TEST(SkeletalPhysics_ServerPlacedRagdollKeepsSimulating) {
    for (const bool recreate : {false, true}) {
        Ragdoll rig;
        REQUIRE(rig.ready);
        World& world = *rig.fixture.world;
        const ObjectHandle mesh = SpawnLoose(rig, true);
        REQUIRE(!mesh.IsNull());
        ObjectHandle owner;
        rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
            owner = component.GetOwner();
            component.SetSimulatePhysics(true);
        });
        auto root = world.AddComponent<BoxComponent>(owner);
        REQUIRE(root);
        // 래그돌이 루트 상자에 걸리지 않게 한다.
        InspectBox(rig, root.Value(), [](BoxComponent& component) noexcept {
            CHECK(component.SetCollisionEnabled(CollisionEnabled::NoCollision));
        });
        REQUIRE(world.With<Actor>(
            owner, [&](Actor& value) noexcept { return value.SetRootComponent(root.Value()); }));
        REQUIRE(world.MarkActorReceived(owner));
        REQUIRE(world.SetActorMovedByServer(owner, true));
        REQUIRE(world.SetComponentMovedByServer(mesh, true));
        if (recreate) {
            rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
                CHECK(component.SetCollisionEnabled(CollisionEnabled::NoCollision));
                CHECK(component.SetCollisionEnabled(CollisionEnabled::QueryAndPhysics));
            });
        }

        const Vec3d place(0.0, 0.0, Lift);
        ReceivedPlacement placement;
        placement.parent = root.Value();
        placement.transform = Transform(Quatd::Identity(), place, Vec3d::One());
        placement.teleport = true;
        rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
            CHECK(component.ApplyReceivedPlacement(placement));
            CHECK(component.IsBodySimulating(ArmBody) && component.IsBodySimulating(RootBody));
            CHECK(component.IsSimulatingPhysics());
        });
        // 뼈에 용접한 것도 그 뼈의 답을 한다.
        const ObjectHandle box = WeldBox(rig, mesh, ArmX, "arm");
        REQUIRE(!box.IsNull() && Welded(rig, box));
        InspectBox(rig, box, [](BoxComponent& component) noexcept {
            component.WakeRigidBody();
            CHECK(component.IsSimulatingPhysics() && component.RigidBodyIsAwake());
        });
        const Vec3d start = rig.Read(BodyOf(rig, mesh, RootBody)).location;
        rig.Frames(FallFrames);
        CHECK(rig.Read(BodyOf(rig, mesh, RootBody)).location.z < start.z - FallDistance);
        rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
            CHECK(NearLocation(component.WorldLocation(), place));
            CHECK(component.Parent() == root.Value());
        });

        REQUIRE(world.SetComponentMovedByServer(mesh, false));
        rig.Frames(FallFrames);
        rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
            CHECK(component.IsBodySimulating(RootBody));
            CHECK(component.WorldLocation().z < place.z - FallDistance);
        });
    }
}

// 루트이면서 배치도 받는 mesh다. 루트라는 까닭이 풀리면 래그돌이 돌고, 배치를 받는 까닭까지
// 풀려야 component가 body를 따라간다. 먼저 배치 쪽만 풀면 래그돌은 멈춘 채다.
TEST(SkeletalPhysics_RagdollFollowsTheRootReason) {
    for (const bool rootFirst : {true, false}) {
        Ragdoll rig;
        REQUIRE(rig.ready);
        World& world = *rig.fixture.world;
        const ObjectHandle mesh = SpawnLoose(rig, true);
        REQUIRE(!mesh.IsNull());
        ObjectHandle owner;
        rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
            owner = component.GetOwner();
            component.SetSimulatePhysics(true);
        });
        REQUIRE(world.With<Actor>(
            owner, [&](Actor& value) noexcept { return value.SetRootComponent(mesh); }));
        REQUIRE(world.MarkActorReceived(owner) && world.SetActorMovedByServer(owner, true));
        REQUIRE(world.SetComponentMovedByServer(mesh, true));
        const auto locate = [&]() noexcept {
            Vec3d location;
            rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
                location = component.WorldLocation();
            });
            return location;
        };
        const Vec3d place = locate();
        const Vec3d start = rig.Read(BodyOf(rig, mesh, RootBody)).location;
        const auto falls = [&]() noexcept {
            const double before = rig.Read(BodyOf(rig, mesh, RootBody)).location.z;
            rig.Frames(FallFrames);
            return rig.Read(BodyOf(rig, mesh, RootBody)).location.z < before - FallDistance;
        };
        CHECK(!falls());
        if (rootFirst) {
            REQUIRE(world.SetActorMovedByServer(owner, false));
            CHECK(falls() && NearLocation(locate(), place));
            REQUIRE(world.SetComponentMovedByServer(mesh, false));
        } else {
            REQUIRE(world.SetComponentMovedByServer(mesh, false));
            CHECK(!falls() && NearLocation(locate(), place));
            CHECK(NearLocation(rig.Read(BodyOf(rig, mesh, RootBody)).location, start));
            REQUIRE(world.SetActorMovedByServer(owner, false));
        }

        CHECK(falls() && locate().z < place.z - FallDistance);
    }
}

// 뼈에 받은 용접은 mesh의 body가 다시 만들어져도 이어진다.
TEST(SkeletalPhysics_ReceivedBoneWeldSurvivesRecreation) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    World& world = *rig.fixture.world;
    const ObjectHandle mesh = SpawnLoose(rig, false);
    REQUIRE(!mesh.IsNull());
    auto actor = world.SpawnActorDeferred<EmptyActor>(SpawnParams{});
    REQUIRE(actor && world.MarkActorReceived(actor.Value()));
    auto added = world.AddComponent<BoxComponent>(actor.Value());
    REQUIRE(added);
    const ObjectHandle box = added.Value();
    InspectBox(rig, box, [](BoxComponent& component) noexcept {
        CHECK(ConfigureBox(component, Vec3d(0.0, 0.0, BoxHeight)));
        component.SetSimulatePhysics(true);
    });
    REQUIRE(world.With<Actor>(actor.Value(),
                              [&](Actor& value) noexcept { return value.SetRootComponent(box); }));
    REQUIRE(world.SetActorMovedByServer(actor.Value(), true));
    REQUIRE(world.FinishSpawning(actor.Value()));
    const auto collide = [&](CollisionEnabled enabled) noexcept {
        rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
            CHECK(component.SetCollisionEnabled(enabled));
        });
    };
    collide(CollisionEnabled::NoCollision);
    ReceivedPlacement placement;
    placement.parent = mesh;
    placement.socket = "arm";
    placement.transform = Transform(Quatd::Identity(), Vec3d(0.0, 0.0, BoxHeight), Vec3d::One());
    placement.welded = true;
    InspectBox(rig, box, [&](BoxComponent& component) noexcept {
        CHECK(component.ApplyReceivedPlacement(placement));
        CHECK(!component.IsWelded());
    });
    for (uint32 round = 0; round < 2; ++round) {
        collide(CollisionEnabled::QueryAndPhysics);
        InspectBox(rig, box,
                   [&](BoxComponent& component) noexcept { CHECK(component.WeldRoot() == mesh); });
        CHECK(NearLocation(BoxLocation(rig, box), Vec3d(ArmX, 0.0, BoxHeight)));
        collide(CollisionEnabled::NoCollision);
        CHECK(!Welded(rig, box) && HasOwnBody(rig, box));
    }
}

} // namespace rocks::test::skeletal_mesh_bone_weld_tests_file
