// Physics 모듈 PH9c 장면 시험이다(Docs/Design/PhysicsModule 9.4절): articulated body(physics asset
// body 번호)의 질의·접촉 hit item·boneName, overlap 합치기와 multiBodyOverlap, 결과 반영 제외,
// 충돌 끔 쌍 API(constraint 몫과 따로 세기·칸 재사용), Kinematic 목표의 프레임 스텝 나눔(PMD34).
// Jolt 장면을 직접 쓰므로 Monolithic 시험(EngineTests)에서만 돈다(BuildTargets 3.8절 BD29).
#include "../Private/JoltPhysicsScene.h"

#include <Collision/CollisionShape.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Physics/PhysicsSettings.h>
#include <TestSupport/Test.h>
#include <World/Physics/BodyCreateDesc.h>
#include <World/Physics/PhysicsConstraintDesc.h>

using namespace rocks;
namespace physics_articulated_scene_tests_file {

namespace {

constexpr double StepSeconds = 1.0 / 60.0;
constexpr int FallSteps = 90;
constexpr uint32 TestMaxBodies = 64;
constexpr uint32 TestMaxBodyPairs = 256;
constexpr uint32 TestMaxContactConstraints = 256;
constexpr uint32 TestTempAllocatorBytes = 4u * 1024u * 1024u;
constexpr double SphereRadius = 20.0;
constexpr double BodySpacing = 500.0; // cm(body끼리 닿지 않는 간격)
constexpr double BodyHeight = 200.0;  // cm
constexpr double FloorHalfExtent = 1500.0;
constexpr double FloorHalfThickness = 50.0;
constexpr double RestTolerance = 3.0; // cm(Jolt 침투 여유)
constexpr double RayReach = 1000.0;
constexpr double OverlapRadius = 5000.0;
constexpr double MoveDistance = 90.0;
constexpr double RetargetDistance = 120.0;
constexpr double TurnDegrees = 90.0;
constexpr double PositionTolerance = 0.01; // cm(Jolt float 위치)
constexpr double VelocityTolerance = 0.05; // cm/s
constexpr double AngleTolerance = 1.0e-4;  // rad
constexpr uint32 ThreeSteps = 3;
constexpr uint32 TwoSteps = 2;
constexpr uint64 FakeRegistry = 1;
constexpr uint32 FakeGeneration = 1;
constexpr int32 PelvisIndex = 0;
constexpr int32 SpineIndex = 1;

PhysicsSettings TestSettings() noexcept {
    PhysicsSettings settings;
    settings.maxBodies = TestMaxBodies;
    settings.maxBodyPairs = TestMaxBodyPairs;
    settings.maxContactConstraints = TestMaxContactConstraints;
    settings.tempAllocatorBytes = TestTempAllocatorBytes;
    return settings;
}

bool Near(double value, double expected, double tolerance) noexcept {
    return math::Abs(value - expected) <= tolerance;
}

// Z축 회전이다(도).
Quatd Yaw(double degrees) noexcept {
    return Quatd::TryFromAxisAngle(Vec3d::UnitZ(), math::DegreesToRadians(degrees)).Value();
}

ObjectHandle Component(uint32 slot) noexcept {
    return ObjectHandle{FakeRegistry, slot, FakeGeneration};
}

QueryFilter StaticObjects() noexcept {
    return QueryFilter::ByObjectTypes(CollisionObjectTypeBit(CollisionChannel::WorldStatic));
}

struct ArticulatedScene {
    ArticulatedScene() noexcept : falling(allocator), floating(allocator), names(allocator) {
        floating.enableGravity = false;
        floating.linearDamping = 0.0f;
        floating.angularDamping = 0.0f;
        named = names.Initialize().IsOk();
        auto created = physics::JoltPhysicsScene::Create(allocator, TestSettings(), nullptr);
        if (created) {
            scene = Move(created.Value());
            scene->SetSimulates(true);
        }
    }

    Name Intern(StringView text) noexcept {
        auto interned = names.TryIntern(text);
        CHECK(interned);
        return interned ? interned.Value() : Name();
    }

    // component의 body 하나다(bodyIndex ≥ 0이면 articulated body).
    PhysicsBodyHandle Body(ObjectHandle component, const BodyShapeElement& element,
                           const Vec3d& location, const BodySettings& settings,
                           BodyMotion motion = BodyMotion::Dynamic, int32 bodyIndex = NoBodyIndex,
                           Name boneName = {}, bool multiBodyOverlap = false) noexcept {
        BodyCreateDesc desc;
        desc.component = component;
        desc.actor = component;
        desc.geometry = Span<const BodyShapeElement>(&element, 1);
        desc.worldTransform.translation = location;
        desc.motion = motion;
        desc.collision.collisionEnabled = CollisionEnabled::QueryAndPhysics;
        desc.settings = &settings;
        desc.bodyIndex = bodyIndex;
        desc.boneName = boneName;
        desc.multiBodyOverlap = multiBodyOverlap;
        auto created = scene->CreateBody(desc);
        CHECK(created);
        return created ? created.Value() : PhysicsBodyHandle{};
    }

    PhysicsBodyHandle Sphere(ObjectHandle component, int column, const BodySettings& settings,
                             int32 bodyIndex = NoBodyIndex, Name boneName = {},
                             bool multiBodyOverlap = false) noexcept {
        return Body(component, BodyShapeElement::Sphere(SphereRadius), Location(column), settings,
                    BodyMotion::Dynamic, bodyIndex, boneName, multiBodyOverlap);
    }

    PhysicsBodyHandle Floor(ObjectHandle component, const BodySettings& settings) noexcept {
        return Body(
            component,
            BodyShapeElement::Box(Vec3d(FloorHalfExtent, FloorHalfExtent, FloorHalfThickness)),
            Vec3d(FloorHalfExtent - BodySpacing, 0.0, 0.0), settings, BodyMotion::Kinematic);
    }

    static Vec3d Location(int column) noexcept {
        return Vec3d(static_cast<double>(column) * BodySpacing, 0.0, BodyHeight);
    }

    void Steps(int count) noexcept {
        for (int step = 0; step < count; ++step) {
            CHECK(scene->Step(static_cast<float>(StepSeconds)));
        }
    }

    BodyKinematics Read(PhysicsBodyHandle body) noexcept {
        auto read = scene->ReadKinematics(body);
        CHECK(read);
        return read ? read.Value() : BodyKinematics{};
    }

    // column 자리 body를 위에서 아래로 맞힌 hit다.
    bool TraceDown(int column, HitResult& hit) noexcept {
        const Vec3d at = Location(column);
        auto traced =
            scene->TraceLine(at + Vec3d(0.0, 0.0, RayReach), at - Vec3d(0.0, 0.0, RayReach),
                             StaticObjects(), {}, TraceMode::First, &hit, nullptr);
        return traced && traced.Value();
    }

    SystemAllocator allocator;
    BodySettings falling;
    BodySettings floating;
    NamePool names;
    bool named = false;
    UniquePtr<physics::JoltPhysicsScene> scene;
};

} // namespace

// 질의 hit는 맞은 body의 item·boneName이고 자기 쪽(myItem·myBoneName)은 없다. 컴포넌트 body는
// NoBodyIndex·None이다. 범위 밖 body 번호는 InvalidArgument다.
TEST(Physics_ArticulatedQueryHitItems) {
    ArticulatedScene world;
    REQUIRE(world.scene && world.named);
    const Name pelvis = world.Intern("pelvis");
    const Name spine = world.Intern("spine");
    world.Sphere(Component(1), 0, world.floating, PelvisIndex, pelvis);
    world.Sphere(Component(1), 1, world.floating, SpineIndex, spine);
    world.Sphere(Component(2), 2, world.floating);
    HitResult hit;
    REQUIRE(world.TraceDown(1, hit));
    CHECK(hit.component == Component(1));
    CHECK(hit.item == SpineIndex && hit.boneName == spine);
    CHECK(hit.myItem == NoBodyIndex && hit.myBoneName.IsNone());
    REQUIRE(world.TraceDown(0, hit));
    CHECK(hit.item == PelvisIndex && hit.boneName == pelvis);
    REQUIRE(world.TraceDown(2, hit));
    CHECK(hit.component == Component(2));
    CHECK(hit.item == NoBodyIndex && hit.boneName.IsNone());

    BodyCreateDesc bad;
    const BodyShapeElement sphere = BodyShapeElement::Sphere(SphereRadius);
    bad.component = Component(3);
    bad.geometry = Span<const BodyShapeElement>(&sphere, 1);
    bad.bodyIndex = NoBodyIndex - 1;
    auto rejected = world.scene->CreateBody(bad);
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
}

// overlap: multiBodyOverlap가 아닌 컴포넌트의 body 여럿은 결과 하나(item NoBodyIndex)로 합치고,
// multiBodyOverlap이면 body마다 하나(item = body 번호)다. 컴포넌트 body는 그대로 하나다. 결과
// body는 그 장면 body이고 합친 결과는 가장 낮은 handle이다(Docs/Design/ClothSimulation 13.4.9절).
TEST(Physics_ArticulatedOverlapMergesUnlessMultiBody) {
    ArticulatedScene world;
    REQUIRE(world.scene && world.named);
    const Name pelvis = world.Intern("pelvis");
    const Name spine = world.Intern("spine");
    const PhysicsBodyHandle mergedPelvis =
        world.Sphere(Component(1), 0, world.floating, PelvisIndex, pelvis);
    const PhysicsBodyHandle single = world.Sphere(Component(2), 1, world.floating);
    const PhysicsBodyHandle multiPelvis =
        world.Sphere(Component(3), 2, world.floating, PelvisIndex, pelvis, true);
    const PhysicsBodyHandle mergedSpine =
        world.Sphere(Component(1), 3, world.floating, SpineIndex, spine);
    const PhysicsBodyHandle multiSpine =
        world.Sphere(Component(3), 4, world.floating, SpineIndex, spine, true);
    REQUIRE(mergedPelvis.index < mergedSpine.index);
    Array<OverlapResult> overlaps(world.allocator);
    REQUIRE(world.scene->OverlapShape(Vec3d::Zero(), Quatd::Identity(),
                                      CollisionShape::Sphere(OverlapRadius), StaticObjects(), {},
                                      OverlapMode::All, &overlaps));
    // 처음 나온 body handle 자리 순이다: 1(합침), 2, 3·pelvis, 3·spine.
    REQUIRE(overlaps.Size() == 4u);
    CHECK(overlaps[0].component == Component(1) && overlaps[0].item == NoBodyIndex);
    CHECK(overlaps[1].component == Component(2) && overlaps[1].item == NoBodyIndex);
    CHECK(overlaps[2].component == Component(3) && overlaps[2].item == PelvisIndex);
    CHECK(overlaps[3].component == Component(3) && overlaps[3].item == SpineIndex);
    CHECK(overlaps[0].body == mergedPelvis);
    CHECK(overlaps[1].body == single);
    CHECK(overlaps[2].body == multiPelvis);
    CHECK(overlaps[3].body == multiSpine);
    // 낮은 handle body가 겹치지 않으면 합친 결과는 겹친 body다.
    overlaps.Clear();
    REQUIRE(world.scene->OverlapShape(ArticulatedScene::Location(3), Quatd::Identity(),
                                      CollisionShape::Sphere(SphereRadius), StaticObjects(), {},
                                      OverlapMode::All, &overlaps));
    REQUIRE(overlaps.Size() == 1u);
    CHECK(overlaps[0].component == Component(1) && overlaps[0].body == mergedSpine);
    // overlapPerBody면 합치지 않고 body마다다(UE FOverlapKey). item은 multiBodyOverlap일 때만이다.
    constexpr usize PerBodyResults = 5;
    QueryParams perBody;
    perBody.overlapPerBody = true;
    overlaps.Clear();
    REQUIRE(world.scene->OverlapShape(Vec3d::Zero(), Quatd::Identity(),
                                      CollisionShape::Sphere(OverlapRadius), StaticObjects(),
                                      perBody, OverlapMode::All, &overlaps));
    REQUIRE(overlaps.Size() == PerBodyResults);
    CHECK(overlaps[0].component == Component(1) && overlaps[0].item == NoBodyIndex &&
          overlaps[0].body == mergedPelvis);
    CHECK(overlaps[1].component == Component(2) && overlaps[1].body == single);
    CHECK(overlaps[2].component == Component(3) && overlaps[2].item == PelvisIndex &&
          overlaps[2].body == multiPelvis);
    CHECK(overlaps[3].component == Component(1) && overlaps[3].item == NoBodyIndex &&
          overlaps[3].body == mergedSpine);
    CHECK(overlaps[4].component == Component(3) && overlaps[4].item == SpineIndex &&
          overlaps[4].body == multiSpine);
}

// 결과 반영 목록은 articulated body를 내지 않는다(컴포넌트가 end physics에서 읽는다). 접촉 hit는
// 양쪽 item·boneName을 나른다.
TEST(Physics_ArticulatedResultsAndContactItems) {
    ArticulatedScene world;
    REQUIRE(world.scene && world.named);
    const Name pelvis = world.Intern("pelvis");
    BodySettings notify(world.allocator);
    notify.notifyRigidBodyCollision = true;
    world.Floor(Component(9), notify);
    const PhysicsBodyHandle bone = world.Sphere(Component(1), 0, notify, PelvisIndex, pelvis);
    const PhysicsBodyHandle plain = world.Sphere(Component(2), 1, world.falling);
    world.Steps(1);
    auto moved = world.scene->TakeMovedBodies();
    REQUIRE(moved);
    REQUIRE(moved.Value().Size() == 1u);
    CHECK(moved.Value()[0].component == Component(2));
    world.Steps(FallSteps);
    CHECK(Near(world.Read(bone).location.z, FloorHalfThickness + SphereRadius, RestTolerance));
    CHECK(Near(world.Read(plain).location.z, FloorHalfThickness + SphereRadius, RestTolerance));
    bool mine = false;
    bool theirs = false;
    for (const PhysicsContactHit& hit : world.scene->TakeContactHits()) {
        if (hit.myComponent == Component(1)) {
            mine = true;
            CHECK(hit.hit.myItem == PelvisIndex && hit.hit.myBoneName == pelvis);
            CHECK(hit.hit.item == NoBodyIndex && hit.hit.boneName.IsNone());
        } else if (hit.myComponent == Component(9) && hit.otherComponent == Component(1)) {
            theirs = true;
            CHECK(hit.hit.item == PelvisIndex && hit.hit.boneName == pelvis);
            CHECK(hit.hit.myItem == NoBodyIndex && hit.hit.myBoneName.IsNone());
        }
    }

    CHECK(mine && theirs);
}

// 충돌 끔 쌍 API: 끈 쌍은 지나가고, 두 번 끈 뒤 한 번 켜면 다시 닿는다(쌍마다 하나). constraint의
// 충돌 끔은 API 켜기로 줄지 않는다. 오류 표와 칸 재사용(지운 body의 쌍을 물려받지 않음).
TEST(Physics_BodyPairCollisionApi) {
    ArticulatedScene world;
    REQUIRE(world.scene && world.named);
    const PhysicsBodyHandle floor = world.Floor(Component(9), world.floating);
    const double restZ = FloorHalfThickness + SphereRadius;
    const PhysicsBodyHandle through = world.Sphere(Component(1), 0, world.falling);
    REQUIRE(world.scene->DisableBodyPairCollision(through, floor));
    const PhysicsBodyHandle twice = world.Sphere(Component(2), 1, world.falling);
    REQUIRE(world.scene->DisableBodyPairCollision(twice, floor));
    REQUIRE(world.scene->DisableBodyPairCollision(floor, twice));
    world.scene->EnableBodyPairCollision(twice, floor);
    const PhysicsBodyHandle linked = world.Sphere(Component(3), 2, world.falling);
    PhysicsConstraintDesc link;
    link.child = linked;
    link.parent = floor;
    link.limits.linearX = link.limits.linearY = link.limits.linearZ = ConstraintMotion::Free;
    link.disableCollision = true;
    REQUIRE(world.scene->CreateConstraint(link));
    REQUIRE(world.scene->DisableBodyPairCollision(linked, floor));
    world.scene->EnableBodyPairCollision(linked, floor);
    world.scene->EnableBodyPairCollision(linked, floor);

    CHECK(world.scene->DisableBodyPairCollision(floor, floor).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(world.scene->DisableBodyPairCollision(floor, PhysicsBodyHandle{}).Error() ==
          ErrorCode::StaleHandle);
    world.scene->EnableBodyPairCollision(floor, PhysicsBodyHandle{});

    // 지운 칸을 다시 쓰는 body는 지운 body의 쌍을 물려받지 않는다.
    const PhysicsBodyHandle removed = world.Sphere(Component(4), 3, world.falling);
    REQUIRE(world.scene->DisableBodyPairCollision(removed, floor));
    world.scene->DestroyBody(removed);
    const PhysicsBodyHandle reused = world.Sphere(Component(5), 3, world.falling);
    REQUIRE(reused.index == removed.index);

    world.Steps(FallSteps);
    CHECK(world.Read(through).location.z < 0.0);
    CHECK(Near(world.Read(twice).location.z, restZ, RestTolerance));
    CHECK(world.Read(linked).location.z < 0.0);
    CHECK(Near(world.Read(reused).location.z, restZ, RestTolerance));
}

// Kinematic 목표를 프레임 스텝에 나눈다(PMD34): 남은 스텝 3·2·1이면 스텝마다 1/3씩 가고(위치
// lerp·회전 slerp) 속도는 이동량 ÷ 프레임 시간이다. 목표 없는 다음 스텝은 정지다. 중간에 새 목표를
// 주면 남은 스텝에 나눈다. 0은 1로 본다.
TEST(Physics_KinematicTargetSplitsAcrossFrameSteps) {
    ArticulatedScene world;
    REQUIRE(world.scene && world.named);
    const PhysicsBodyHandle body = world.Body(Component(1), BodyShapeElement::Sphere(SphereRadius),
                                              Vec3d::Zero(), world.floating, BodyMotion::Kinematic);
    const float dt = static_cast<float>(StepSeconds);
    const Quatd turn = Yaw(TurnDegrees);
    world.scene->SetBodyTransform(
        body, Transform(turn, Vec3d(MoveDistance, 0.0, 0.0), Vec3d::One()), TeleportMode::None);
    // 질의가 보는 자리는 곧바로 목표다.
    CHECK(Near(world.Read(body).location.x, MoveDistance, PositionTolerance));
    const double frameSpeed = MoveDistance / (StepSeconds * ThreeSteps);
    const double frameTurn = math::DegreesToRadians(TurnDegrees) / (StepSeconds * ThreeSteps);
    REQUIRE(world.scene->Step(dt, ThreeSteps));
    BodyKinematics read = world.Read(body);
    CHECK(Near(read.location.x, MoveDistance / ThreeSteps, PositionTolerance));
    CHECK(Near(read.linearVelocity.x, frameSpeed, VelocityTolerance));
    CHECK(Near(read.angularVelocityRadians.z, frameTurn, AngleTolerance / StepSeconds));
    CHECK(AngularDistance(read.rotation, Yaw(TurnDegrees / ThreeSteps)) < AngleTolerance);
    REQUIRE(world.scene->Step(dt, TwoSteps));
    CHECK(Near(world.Read(body).location.x, MoveDistance * 2.0 / ThreeSteps, PositionTolerance));
    REQUIRE(world.scene->Step(dt, 1));
    read = world.Read(body);
    CHECK(Near(read.location.x, MoveDistance, PositionTolerance));
    CHECK(Near(read.linearVelocity.x, frameSpeed, VelocityTolerance));
    CHECK(AngularDistance(read.rotation, turn) < AngleTolerance);
    REQUIRE(world.scene->Step(dt, ThreeSteps));
    CHECK(world.Read(body).linearVelocity == Vec3d::Zero());

    // 첫 스텝 뒤 새 목표: 남은 두 스텝에 나눈다.
    world.scene->SetBodyTransform(body, Transform(turn, Vec3d::Zero(), Vec3d::One()),
                                  TeleportMode::None);
    REQUIRE(world.scene->Step(dt, ThreeSteps));
    const double first = MoveDistance - MoveDistance / ThreeSteps;
    CHECK(Near(world.Read(body).location.x, first, PositionTolerance));
    world.scene->SetBodyTransform(
        body, Transform(turn, Vec3d(RetargetDistance, 0.0, 0.0), Vec3d::One()), TeleportMode::None);
    REQUIRE(world.scene->Step(dt, TwoSteps));
    CHECK(Near(world.Read(body).location.x, first + (RetargetDistance - first) / TwoSteps,
               PositionTolerance));
    REQUIRE(world.scene->Step(dt, 0));
    CHECK(Near(world.Read(body).location.x, RetargetDistance, PositionTolerance));
}

// 고정 스텝 루프 안(Fixed hook)에서 준 목표는 그 스텝에 닿는다: 스텝마다 같은 거리를 주면 위치가
// 고르게 늘고 속도도 같다(나누지 않는다 — 3.3절). 루프 밖 목표는 그대로 나뉜다.
TEST(Physics_KinematicFixedHookTargetReachesItsStep) {
    ArticulatedScene world;
    REQUIRE(world.scene && world.named);
    const PhysicsBodyHandle body = world.Body(Component(1), BodyShapeElement::Sphere(SphereRadius),
                                              Vec3d::Zero(), world.floating, BodyMotion::Kinematic);
    const float dt = static_cast<float>(StepSeconds);
    const double stepMove = MoveDistance / ThreeSteps;
    world.scene->SetFixedStepLoop(true);
    for (uint32 step = 0; step < ThreeSteps; ++step) {
        const double target = stepMove * static_cast<double>(step + 1);
        world.scene->SetBodyTransform(
            body, Transform(Quatd::Identity(), Vec3d(target, 0.0, 0.0), Vec3d::One()),
            TeleportMode::None);
        REQUIRE(world.scene->Step(dt, ThreeSteps - step));
        const BodyKinematics read = world.Read(body);
        CHECK(Near(read.location.x, target, PositionTolerance));
        CHECK(Near(read.linearVelocity.x, stepMove / StepSeconds, VelocityTolerance));
    }

    world.scene->SetFixedStepLoop(false);
    world.scene->SetBodyTransform(body, Transform(Quatd::Identity(), Vec3d::Zero(), Vec3d::One()),
                                  TeleportMode::None);
    REQUIRE(world.scene->Step(dt, ThreeSteps));
    CHECK(Near(world.Read(body).location.x, MoveDistance - MoveDistance / ThreeSteps,
               PositionTolerance));
}

// 목표가 남은 body를 지우고 같은 칸에 Kinematic body를 만들어 목표를 주면, 목록에 한 번만 들어
// 스텝마다 1/3씩 간다(옛 항목이 두 번 적용되지 않는다).
TEST(Physics_KinematicTargetSlotReuseQueuesOnce) {
    ArticulatedScene world;
    REQUIRE(world.scene && world.named);
    const BodyShapeElement sphere = BodyShapeElement::Sphere(SphereRadius);
    const PhysicsBodyHandle removed =
        world.Body(Component(1), sphere, Vec3d::Zero(), world.floating, BodyMotion::Kinematic);
    world.scene->SetBodyTransform(
        removed, Transform(Quatd::Identity(), Vec3d(RetargetDistance, 0.0, 0.0), Vec3d::One()),
        TeleportMode::None);
    world.scene->DestroyBody(removed);
    const PhysicsBodyHandle body =
        world.Body(Component(2), sphere, Vec3d::Zero(), world.floating, BodyMotion::Kinematic);
    REQUIRE(body.index == removed.index);
    world.scene->SetBodyTransform(
        body, Transform(Quatd::Identity(), Vec3d(MoveDistance, 0.0, 0.0), Vec3d::One()),
        TeleportMode::None);
    const float dt = static_cast<float>(StepSeconds);
    const double frameSpeed = MoveDistance / (StepSeconds * ThreeSteps);
    REQUIRE(world.scene->Step(dt, ThreeSteps));
    BodyKinematics read = world.Read(body);
    CHECK(Near(read.location.x, MoveDistance / ThreeSteps, PositionTolerance));
    CHECK(Near(read.linearVelocity.x, frameSpeed, VelocityTolerance));
    REQUIRE(world.scene->Step(dt, TwoSteps));
    read = world.Read(body);
    CHECK(Near(read.location.x, MoveDistance * 2.0 / ThreeSteps, PositionTolerance));
    CHECK(Near(read.linearVelocity.x, frameSpeed, VelocityTolerance));
    REQUIRE(world.scene->Step(dt, 1));
    CHECK(Near(world.Read(body).location.x, MoveDistance, PositionTolerance));
}

// 같은 컴포넌트의 articulated body를 합칠 때 막음은 OR다: 겹침 body와 막음 body가 결과 하나로
// 합쳐지고 그 결과는 막음이다.
TEST(Physics_ArticulatedOverlapMergeOrsBlocking) {
    ArticulatedScene world;
    REQUIRE(world.scene && world.named);
    const BodyShapeElement sphere = BodyShapeElement::Sphere(SphereRadius);
    const auto add = [&](int column, int32 bodyIndex, CollisionResponse response) noexcept {
        BodyCreateDesc desc;
        desc.component = Component(1);
        desc.actor = Component(1);
        desc.geometry = Span<const BodyShapeElement>(&sphere, 1);
        desc.worldTransform.translation = ArticulatedScene::Location(column);
        desc.motion = BodyMotion::Kinematic;
        desc.collision.collisionEnabled = CollisionEnabled::QueryAndPhysics;
        (void)desc.collision.responses.Set(CollisionChannel::Visibility, response);
        desc.settings = &world.floating;
        desc.bodyIndex = bodyIndex;
        CHECK(world.scene->CreateBody(desc));
    };
    add(0, PelvisIndex, CollisionResponse::Overlap);
    add(1, SpineIndex, CollisionResponse::Block);
    Array<OverlapResult> overlaps(world.allocator);
    auto found = world.scene->OverlapShape(
        Vec3d::Zero(), Quatd::Identity(), CollisionShape::Sphere(OverlapRadius),
        QueryFilter::ByChannel(CollisionChannel::Visibility), {}, OverlapMode::All, &overlaps);
    REQUIRE(found);
    CHECK(found.Value());
    REQUIRE(overlaps.Size() == 1u);
    CHECK(overlaps[0].component == Component(1) && overlaps[0].item == NoBodyIndex);
    CHECK(overlaps[0].blockingHit);
}

// 쌍의 짝이 먼저 지워져도 남은 body를 켜고 지우는 것은 무동작이고, 두 칸을 다시 쓰는 body는 쌍을
// 물려받지 않는다(서로 닿는다).
TEST(Physics_BodyPairCollisionPartnerDestroyedFirst) {
    ArticulatedScene world;
    REQUIRE(world.scene && world.named);
    world.Floor(Component(9), world.floating);
    const PhysicsBodyHandle first = world.Sphere(Component(1), 0, world.falling);
    const PhysicsBodyHandle second = world.Sphere(Component(2), 1, world.falling);
    REQUIRE(world.scene->DisableBodyPairCollision(first, second));
    world.scene->DestroyBody(second);
    world.scene->EnableBodyPairCollision(first, second);
    world.scene->DestroyBody(first);

    // 다시 쓴 두 칸: 아래 body 위에 위 body를 떨어뜨리면 쌓인다.
    const PhysicsBodyHandle lower = world.Sphere(Component(3), 0, world.falling);
    const PhysicsBodyHandle upper = world.Body(
        Component(4), BodyShapeElement::Sphere(SphereRadius),
        ArticulatedScene::Location(0) + Vec3d(0.0, 0.0, SphereRadius * 4.0), world.falling);
    REQUIRE((lower.index == first.index || lower.index == second.index));
    REQUIRE((upper.index == first.index || upper.index == second.index));
    world.Steps(FallSteps);
    CHECK(Near(world.Read(lower).location.z, FloorHalfThickness + SphereRadius, RestTolerance));
    CHECK(world.Read(upper).location.z > FloorHalfThickness + SphereRadius * 2.0);
}

} // namespace physics_articulated_scene_tests_file
