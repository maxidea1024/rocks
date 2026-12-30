// Physics 모듈 PH14a 장면 시험이다(Docs/Design/PhysicsModule 13.2절·13.5절): 번호 body의
// SetBodyIndex·BodyIndex(질의·접촉 hit·overlap item, 오류, body 유지), CreateBodies(차례
// CreateBody와 같은 handle·값·질의 결과·깨운 집합, 실패 뒤 장면·다음 handle 그대로, 같은 원인
// Warning 한 번), multiBodyOverlap 합치기 훑기 건너뜀의 결과. Jolt 장면을 직접 쓰므로 Monolithic
// 시험(EngineTests)에서만 돈다(BuildTargets 3.8절 BD29).
#include "../Private/JoltPhysicsScene.h"

#include <Collision/CollisionShape.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Physics/PhysicsSettings.h>
#include <TestSupport/Test.h>
#include <World/Physics/BodyCreateDesc.h>

using namespace rocks;
namespace physics_indexed_body_tests_file {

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
constexpr double FloorHalfExtent = 3000.0;
constexpr double FloorHalfThickness = 50.0;
constexpr double RayReach = 1000.0;
constexpr double SweepRadius = 5.0;
constexpr double OverlapRadius = 20000.0;
constexpr uint64 FakeRegistry = 1;
constexpr uint32 FakeGeneration = 1;
// 묶음 시험의 desc 수다(Static·Kinematic·Dynamic × 깨움 둘).
constexpr usize BatchCount = 6;

PhysicsSettings TestSettings() noexcept {
    PhysicsSettings settings;
    settings.maxBodies = TestMaxBodies;
    settings.maxBodyPairs = TestMaxBodyPairs;
    settings.maxContactConstraints = TestMaxContactConstraints;
    settings.tempAllocatorBytes = TestTempAllocatorBytes;
    return settings;
}

ObjectHandle Component(uint32 slot) noexcept {
    return ObjectHandle{FakeRegistry, slot, FakeGeneration};
}

QueryFilter AllObjects() noexcept {
    return QueryFilter::ByObjectTypes(CollisionObjectTypeBit(CollisionChannel::WorldStatic) |
                                      CollisionObjectTypeBit(CollisionChannel::WorldDynamic) |
                                      CollisionObjectTypeBit(CollisionChannel::PhysicsBody));
}

Vec3d Location(int column) noexcept {
    return Vec3d(static_cast<double>(column) * BodySpacing, 0.0, BodyHeight);
}

struct IndexedScene {
    IndexedScene() noexcept
        : sphere(BodyShapeElement::Sphere(SphereRadius)),
          cylinder(BodyShapeElement::Cylinder(SphereRadius, SphereRadius)), floating(allocator),
          falling(allocator) {
        floating.enableGravity = false;
        floating.linearDamping = 0.0f;
        floating.angularDamping = 0.0f;
        falling.notifyRigidBodyCollision = true;
        auto created = physics::JoltPhysicsScene::Create(allocator, TestSettings(), nullptr);
        if (created) {
            scene = Move(created.Value());
            scene->SetSimulates(true);
        }
    }

    // column 자리 구 body desc다(번호·overlap·운동·깨움은 인자).
    BodyCreateDesc Desc(ObjectHandle component, int column, int32 bodyIndex = NoBodyIndex,
                        bool multiBodyOverlap = false, BodyMotion motion = BodyMotion::Dynamic,
                        bool startAwake = true) const noexcept {
        BodyCreateDesc desc;
        desc.component = component;
        desc.actor = component;
        desc.geometry = Span<const BodyShapeElement>(&sphere, 1);
        desc.worldTransform.translation = Location(column);
        desc.motion = motion;
        desc.startAwake = startAwake;
        desc.collision.collisionEnabled = CollisionEnabled::QueryAndPhysics;
        desc.collision.objectType = motion == BodyMotion::Static ? CollisionChannel::WorldStatic
                                                                 : CollisionChannel::PhysicsBody;
        desc.settings = &floating;
        desc.bodyIndex = bodyIndex;
        desc.multiBodyOverlap = multiBodyOverlap;
        return desc;
    }

    PhysicsBodyHandle Create(const BodyCreateDesc& desc) noexcept {
        auto created = scene->CreateBody(desc);
        CHECK(created);
        return created ? created.Value() : PhysicsBodyHandle{};
    }

    PhysicsBodyHandle Floor(ObjectHandle component) noexcept {
        static const BodyShapeElement box =
            BodyShapeElement::Box(Vec3d(FloorHalfExtent, FloorHalfExtent, FloorHalfThickness));
        BodyCreateDesc desc;
        desc.component = component;
        desc.actor = component;
        desc.geometry = Span<const BodyShapeElement>(&box, 1);
        desc.worldTransform.translation = Vec3d(FloorHalfExtent - BodySpacing, 0.0, 0.0);
        desc.motion = BodyMotion::Kinematic;
        desc.collision.collisionEnabled = CollisionEnabled::QueryAndPhysics;
        desc.collision.objectType = CollisionChannel::WorldStatic;
        desc.settings = &falling;
        return Create(desc);
    }

    void Steps(int count) noexcept {
        for (int step = 0; step < count; ++step) {
            CHECK(scene->Step(static_cast<float>(StepSeconds)));
        }
    }

    bool TraceDown(int column, HitResult& hit) noexcept {
        const Vec3d at = Location(column);
        auto traced =
            scene->TraceLine(at + Vec3d(0.0, 0.0, RayReach), at - Vec3d(0.0, 0.0, RayReach),
                             AllObjects(), {}, TraceMode::First, &hit, nullptr);
        return traced && traced.Value();
    }

    bool SweepDown(int column, HitResult& hit) noexcept {
        const Vec3d at = Location(column);
        auto traced = scene->TraceShape(
            at + Vec3d(0.0, 0.0, RayReach), at - Vec3d(0.0, 0.0, RayReach), Quatd::Identity(),
            CollisionShape::Sphere(SweepRadius), AllObjects(), {}, TraceMode::First, &hit, nullptr);
        return traced && traced.Value();
    }

    bool OverlapAll(Array<OverlapResult>& out, const QueryParams& params = {}) noexcept {
        out.Clear();
        auto overlapped = scene->OverlapShape(Vec3d::Zero(), Quatd::Identity(),
                                              CollisionShape::Sphere(OverlapRadius), AllObjects(),
                                              params, OverlapMode::All, &out);
        return overlapped.IsOk();
    }

    SystemAllocator allocator;
    BodyShapeElement sphere;
    BodyShapeElement cylinder;
    BodySettings floating;
    BodySettings falling;
    UniquePtr<physics::JoltPhysicsScene> scene;
};

bool SameKinematics(const BodyKinematics& a, const BodyKinematics& b) noexcept {
    return a.location == b.location && a.rotation.x == b.rotation.x &&
           a.rotation.y == b.rotation.y && a.rotation.z == b.rotation.z &&
           a.rotation.w == b.rotation.w && a.centerOfMass == b.centerOfMass && a.mass == b.mass &&
           a.inertia == b.inertia && a.linearVelocity == b.linearVelocity && a.awake == b.awake;
}

bool SameOverlaps(const Array<OverlapResult>& a, const Array<OverlapResult>& b) noexcept {
    if (a.Size() != b.Size()) {
        return false;
    }

    for (usize index = 0; index < a.Size(); ++index) {
        if (a[index].component != b[index].component || a[index].item != b[index].item ||
            a[index].body != b[index].body || a[index].blockingHit != b[index].blockingHit) {
            return false;
        }
    }

    return true;
}

bool SameStats(const PhysicsSceneStats& a, const PhysicsSceneStats& b) noexcept {
    return a.bodies == b.bodies && a.activeBodies == b.activeBodies &&
           a.responseSets == b.responseSets && a.sharedShapes == b.sharedShapes;
}

// 메시지에 text가 든 Warning 수다.
class MessageCounter final : public RuntimeLogSink {
public:
    explicit MessageCounter(StringView text) noexcept : text_(text) {
    }

    Result<void> Write(const LogEvent& event) noexcept override {
        if (StringView(event.message).Contains(text_, StringComparison::CaseSensitive)) {
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 count = 0;

private:
    StringView text_;
};

// 묶음 시험 desc다: 컴포넌트 7의 번호 body 0..5(Static·Kinematic·Dynamic × 깨움 둘,
// multiBodyOverlap 섞음)이고 자리는 column 10부터다.
void BatchDescs(const IndexedScene& world, BodyCreateDesc (&descs)[BatchCount]) noexcept {
    const BodyMotion motions[3] = {BodyMotion::Static, BodyMotion::Kinematic, BodyMotion::Dynamic};
    for (usize index = 0; index < BatchCount; ++index) {
        descs[index] =
            world.Desc(Component(7), static_cast<int>(10 + index), static_cast<int32>(index),
                       index % 2 == 0, motions[index % 3], index < 3);
    }
}

// 두 장면에 같은 앞 상태를 만든다(body 셋 뒤 가운데를 지워 빈 칸 하나).
void Prefill(IndexedScene& world) noexcept {
    world.Create(world.Desc(Component(1), 0));
    const PhysicsBodyHandle middle = world.Create(world.Desc(Component(2), 1));
    world.Create(world.Desc(Component(3), 2));
    world.scene->DestroyBody(middle);
}

} // namespace

// SetBodyIndex: 바꾼 뒤 line·shape trace hit item·overlap item·BodyIndex가 새 번호이고 body는
// 그대로다(handle· 위치·깨움). 컴포넌트 body·음수 번호는 InvalidArgument, 없는 handle·옛 세대는
// StaleHandle이고 번호가 그대로다.
TEST(PhysicsIndexedBody_SetBodyIndex) {
    IndexedScene world;
    REQUIRE(world.scene);
    const PhysicsBodyHandle first = world.Create(world.Desc(Component(1), 0, 0, true));
    const PhysicsBodyHandle second = world.Create(world.Desc(Component(1), 1, 1, true));
    const PhysicsBodyHandle plain = world.Create(world.Desc(Component(2), 2));
    const BodyKinematics before = world.scene->ReadKinematics(first).Value();
    REQUIRE(world.scene->SetBodyIndex(first, 5));
    auto index = world.scene->BodyIndex(first);
    REQUIRE(index);
    CHECK(index.Value() == 5);
    CHECK(SameKinematics(before, world.scene->ReadKinematics(first).Value()));
    HitResult hit;
    REQUIRE(world.TraceDown(0, hit));
    CHECK(hit.component == Component(1) && hit.item == 5);
    REQUIRE(world.SweepDown(0, hit));
    CHECK(hit.component == Component(1) && hit.item == 5);
    REQUIRE(world.TraceDown(1, hit));
    CHECK(hit.item == 1);
    Array<OverlapResult> overlaps(world.allocator);
    REQUIRE(world.OverlapAll(overlaps));
    REQUIRE(overlaps.Size() == 3);
    CHECK(overlaps[0].body == first && overlaps[0].item == 5);
    CHECK(overlaps[1].body == second && overlaps[1].item == 1);
    CHECK(overlaps[2].body == plain && overlaps[2].item == NoBodyIndex);

    auto component = world.scene->SetBodyIndex(plain, 3);
    CHECK(!component && component.Error() == ErrorCode::InvalidArgument);
    CHECK(world.scene->BodyIndex(plain).Value() == NoBodyIndex);
    auto negative = world.scene->SetBodyIndex(first, -1);
    CHECK(!negative && negative.Error() == ErrorCode::InvalidArgument);
    CHECK(world.scene->BodyIndex(first).Value() == 5);
    auto empty = world.scene->SetBodyIndex(PhysicsBodyHandle{}, 1);
    CHECK(!empty && empty.Error() == ErrorCode::StaleHandle);
    world.scene->DestroyBody(second);
    auto stale = world.scene->SetBodyIndex(second, 2);
    CHECK(!stale && stale.Error() == ErrorCode::StaleHandle);
    auto staleRead = world.scene->BodyIndex(second);
    CHECK(!staleRead && staleRead.Error() == ErrorCode::StaleHandle);
}

// 접촉 hit의 item·myItem은 기록 당시 번호다: 떨어지기 전에 번호를 바꾸면 새 번호로 나간다.
TEST(PhysicsIndexedBody_ContactItemsFollowIndex) {
    IndexedScene world;
    REQUIRE(world.scene);
    world.Floor(Component(9));
    BodyCreateDesc desc = world.Desc(Component(1), 0, 0, true);
    desc.settings = &world.falling;
    const PhysicsBodyHandle ball = world.Create(desc);
    REQUIRE(world.scene->SetBodyIndex(ball, 7));
    world.Steps(FallSteps);
    bool mine = false;
    bool theirs = false;
    for (const PhysicsContactHit& hit : world.scene->TakeContactHits()) {
        if (hit.myComponent == Component(1)) {
            mine = true;
            CHECK(hit.hit.myItem == 7);
        } else if (hit.myComponent == Component(9) && hit.otherComponent == Component(1)) {
            theirs = true;
            CHECK(hit.hit.item == 7);
        }
    }

    CHECK(mine && theirs);
}

// 이미 기록한 접촉 hit는 기록 당시 번호다: step 뒤 번호를 바꿔도 꺼낸 hit의 item·myItem은 옛
// 번호다.
TEST(PhysicsIndexedBody_ContactItemsKeepRecordedIndex) {
    IndexedScene world;
    REQUIRE(world.scene);
    world.Floor(Component(9));
    BodyCreateDesc desc = world.Desc(Component(1), 0, 0, true);
    desc.settings = &world.falling;
    const PhysicsBodyHandle ball = world.Create(desc);
    world.Steps(FallSteps);
    REQUIRE(world.scene->SetBodyIndex(ball, 7));
    bool mine = false;
    bool theirs = false;
    for (const PhysicsContactHit& hit : world.scene->TakeContactHits()) {
        if (hit.myComponent == Component(1)) {
            mine = true;
            CHECK(hit.hit.myItem == 0);
        } else if (hit.myComponent == Component(9) && hit.otherComponent == Component(1)) {
            theirs = true;
            CHECK(hit.hit.item == 0);
        }
    }

    CHECK(mine && theirs);
}

// CreateBodies: 같은 앞 상태(빈 칸 하나)의 두 장면에 같은 desc를 하나는 묶음, 하나는 차례
// CreateBody로 넣으면 만든 직후 handle·운동 값·깨움·통계·질의 결과가 같다.
TEST(PhysicsIndexedBody_CreateBodiesMatchesCreateBody) {
    IndexedScene batched;
    IndexedScene sequential;
    REQUIRE(batched.scene && sequential.scene);
    Prefill(batched);
    Prefill(sequential);
    BodyCreateDesc descs[BatchCount];
    BatchDescs(batched, descs);
    PhysicsBodyHandle handles[BatchCount];
    REQUIRE(batched.scene->CreateBodies(descs, handles));
    for (usize index = 0; index < BatchCount; ++index) {
        const PhysicsBodyHandle expected = sequential.Create(descs[index]);
        CHECK(handles[index] == expected);
        auto a = batched.scene->ReadKinematics(handles[index]);
        auto b = sequential.scene->ReadKinematics(expected);
        REQUIRE(a && b);
        CHECK(SameKinematics(a.Value(), b.Value()));
        CHECK(batched.scene->BodyIndex(handles[index]).Value() == static_cast<int32>(index));
    }

    CHECK(SameStats(batched.scene->Stats(), sequential.scene->Stats()));
    Array<OverlapResult> a(batched.allocator);
    Array<OverlapResult> b(sequential.allocator);
    REQUIRE(batched.OverlapAll(a) && sequential.OverlapAll(b));
    // Prefill 둘 + multiBodyOverlap 번호 body(짝수 번호 셋) body마다 하나 + multiBodyOverlap이 아닌
    // 번호 body(홀수 번호 셋)는 컴포넌트 7 하나로 합친다.
    CHECK(a.Size() == 2 + BatchCount / 2 + 1 && SameOverlaps(a, b));
    QueryParams perBody;
    perBody.overlapPerBody = true;
    REQUIRE(batched.OverlapAll(a, perBody) && sequential.OverlapAll(b, perBody));
    CHECK(SameOverlaps(a, b));
    for (int column = 0; column < static_cast<int>(10 + BatchCount); ++column) {
        HitResult left;
        HitResult right;
        const bool hitLeft = batched.TraceDown(column, left);
        CHECK(hitLeft == sequential.TraceDown(column, right));
        if (hitLeft) {
            CHECK(left.component == right.component && left.item == right.item &&
                  left.location == right.location);
        }
    }
}

// 실패: 크기가 다르면 InvalidArgument, 빈 입력은 성공·무동작, 가운데 desc가 잘못되면
// InvalidArgument, 장면 용량을 넘으면 CapacityExceeded다. 실패 뒤 통계(body·응답 묶음·공유 형상)와
// 다음 CreateBody의 handle이 호출 전과 같다.
TEST(PhysicsIndexedBody_CreateBodiesRollsBack) {
    IndexedScene failing;
    IndexedScene clean;
    REQUIRE(failing.scene && clean.scene);
    Prefill(failing);
    Prefill(clean);
    BodyCreateDesc descs[BatchCount];
    BatchDescs(failing, descs);
    PhysicsBodyHandle handles[BatchCount];
    const PhysicsSceneStats before = failing.scene->Stats();
    auto mismatch = failing.scene->CreateBodies(descs, Span<PhysicsBodyHandle>(handles, 2));
    CHECK(!mismatch && mismatch.Error() == ErrorCode::InvalidArgument);
    CHECK(failing.scene->CreateBodies({}, {}));
    // 다른 응답 묶음을 쓰는 desc가 앞에 있어야 응답 묶음 되돌리기를 본다.
    (void)descs[1].collision.responses.Set(CollisionChannel::Camera, CollisionResponse::Ignore);
    descs[3].bodyIndex = NoBodyIndex - 1;
    auto invalid = failing.scene->CreateBodies(descs, handles);
    CHECK(!invalid && invalid.Error() == ErrorCode::InvalidArgument);
    CHECK(SameStats(before, failing.scene->Stats()));
    descs[3].bodyIndex = 3;
    CHECK(handles[0] == PhysicsBodyHandle{});

    // 장면 상한(64)을 넘는 묶음이다.
    constexpr usize Overflow = TestMaxBodies;
    BodyCreateDesc many[Overflow];
    PhysicsBodyHandle manyHandles[Overflow];
    for (usize index = 0; index < Overflow; ++index) {
        many[index] =
            failing.Desc(Component(8), static_cast<int>(index), static_cast<int32>(index));
    }

    (void)many[0].collision.responses.Set(CollisionChannel::Camera, CollisionResponse::Ignore);
    auto capacity = failing.scene->CreateBodies(many, manyHandles);
    CHECK(!capacity && capacity.Error() == ErrorCode::CapacityExceeded);
    CHECK(SameStats(before, failing.scene->Stats()));

    // 다음 CreateBody의 handle(빈 칸 재사용 포함)이 실패 없던 장면과 같다.
    const PhysicsBodyHandle reusedFailing = failing.Create(failing.Desc(Component(4), 3));
    const PhysicsBodyHandle reusedClean = clean.Create(clean.Desc(Component(4), 3));
    const PhysicsBodyHandle newFailing = failing.Create(failing.Desc(Component(5), 4));
    const PhysicsBodyHandle newClean = clean.Create(clean.Desc(Component(5), 4));
    CHECK(reusedFailing == reusedClean && newFailing == newClean);
    CHECK(SameStats(failing.scene->Stats(), clean.scene->Stats()));
}

// 같은 원인 Warning(Dynamic 원기둥)은 묶음당 한 번이고, 차례 CreateBody는 body마다다.
TEST(PhysicsIndexedBody_CreateBodiesWarnsOnce) {
    MessageCounter cylinders("simulates a cylinder element");
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(cylinders));
    LogInstallScope installed(logs);
    IndexedScene world;
    REQUIRE(world.scene);
    constexpr usize Count = 3;
    BodyCreateDesc descs[Count];
    for (usize index = 0; index < Count; ++index) {
        descs[index] = world.Desc(Component(1), static_cast<int>(index), static_cast<int32>(index));
        descs[index].geometry = Span<const BodyShapeElement>(&world.cylinder, 1);
    }

    PhysicsBodyHandle handles[Count];
    REQUIRE(world.scene->CreateBodies(descs, handles));
    (void)logs.Pump();
    CHECK(cylinders.count == 1u);
    for (usize index = 0; index < Count; ++index) {
        descs[index].worldTransform.translation = Location(static_cast<int>(index + Count));
        world.Create(descs[index]);
    }

    (void)logs.Pump();
    CHECK(cylinders.count == 1u + Count);
}

// overlap 합치기: multiBodyOverlap 번호 body 여럿은 body마다 결과 하나(handle 차례)이고,
// multiBodyOverlap이 아닌 번호 body는 컴포넌트 하나로 합친다(가장 낮은 handle body).
TEST(PhysicsIndexedBody_OverlapMergeSkipsScan) {
    IndexedScene world;
    REQUIRE(world.scene);
    constexpr usize Instances = 8;
    BodyCreateDesc descs[Instances];
    for (usize index = 0; index < Instances; ++index) {
        descs[index] =
            world.Desc(Component(1), static_cast<int>(index),
                       static_cast<int32>(Instances - 1 - index), true, BodyMotion::Static);
    }

    PhysicsBodyHandle handles[Instances];
    REQUIRE(world.scene->CreateBodies(descs, handles));
    const PhysicsBodyHandle boneA = world.Create(world.Desc(Component(2), 20, 0));
    world.Create(world.Desc(Component(2), 21, 1));
    Array<OverlapResult> overlaps(world.allocator);
    REQUIRE(world.OverlapAll(overlaps));
    REQUIRE(overlaps.Size() == Instances + 1);
    for (usize index = 0; index < Instances; ++index) {
        CHECK(overlaps[index].component == Component(1) && overlaps[index].body == handles[index] &&
              overlaps[index].item == static_cast<int32>(Instances - 1 - index));
    }

    CHECK(overlaps[Instances].component == Component(2) &&
          overlaps[Instances].item == NoBodyIndex && overlaps[Instances].body == boneA);
}

} // namespace physics_indexed_body_tests_file
