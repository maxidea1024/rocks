// SkeletalMeshComponent 래그돌 물리 상태 시험이다(Docs/Design/PhysicsModule 9.5절 PH9d1): physics
// asset 사본으로 body·constraint를 만드는 규칙(루트 body·운동 종류·시뮬레이션 표지·무게·뼈 없는
// body· 응답 Disabled), Static 컴포넌트, 충돌 끔·follower면 상태 없음, override 우선순위,
// 찾기·Below 규칙, 생성·파괴 통지.
#include "SkinnedMeshTestSupport.h"

#include <Physics/PhysicsWorldSubsystem.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.generated.h>
#include <World/Physics/BodyKinematics.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/PhysicsScene.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/WorldCollision.h>
#include <WorldIntegration/Physics/PhysicsAssetShared.h>

namespace rocks::test::skeletal_mesh_physics_tests_file {

using skinned_mesh_component_tests_file::EmptyActor;
using skinned_mesh_component_tests_file::Fixture;
using skinned_mesh_component_tests_file::HeroAsset;
using skinned_mesh_component_tests_file::SkinnedAssets;

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;
constexpr int FallFrames = 30;
constexpr double BodyRadius = 2.0;   // cm(뼈 사이 10 cm보다 작아 서로 닿지 않는다)
constexpr double BoneSpacing = 10.0; // cm(시험 메시 뼈 간격)
constexpr double PositionTolerance = 0.01;
constexpr double TraceReach = 50.0;
constexpr AssetId OverrideAsset{Guid{0x5048594100000000ull, 1}};
constexpr AssetId OtherOverrideAsset{Guid{0x5048594100000000ull, 2}};
// 시험 physics asset의 body 순서다: 뼈 순서와 다르게 둬 루트 body가 body 번호 1임을 본다.
constexpr int32 ArmBody = 0;
constexpr int32 RootBody = 1;
constexpr int32 HandBody = 2;
constexpr int32 MissingBody = 3;
constexpr usize TestBodies = 4;

bool Near(double value, double expected) noexcept {
    return math::Abs(value - expected) <= PositionTolerance;
}

struct Received {
    static inline int created = 0;
    static inline int destroyed = 0;
};

// fixture의 World를 물리 장면이 있는 Game World로 바꾼다(SkinnedAssets는 fixture 형식을 그대로
// 쓴다).
bool UsePhysicsWorld(Fixture& fixture, WorldSubsystemType (&subsystems)[1]) noexcept {
    fixture.world.Reset();
    subsystems[0] = PhysicsWorldSubsystem::Type();
    WorldDesc desc;
    desc.name = "SkeletalPhysics";
    desc.context = {0x534b4c5048ull, 1};
    desc.timeStep = {FrameSeconds, 0.25, 8};
    desc.kind = WorldKind::Game;
    desc.subsystems = Span<const WorldSubsystemType>(subsystems, 1);
    auto created =
        UniquePtr<World>::TryMake(fixture.allocator, fixture.allocator, fixture.types, desc);
    if (!created) {
        return false;
    }

    fixture.world = Move(created.Value());
    Received::created = 0;
    Received::destroyed = 0;
    return fixture.registered && fixture.world->Initialize().IsOk() &&
           fixture.world->BeginPlay().IsOk() && fixture.world->GetPhysicsScene() != nullptr;
}

// 시험 장면이다. 메시 뼈는 root(0) → arm(1, x 10) → hand(2, x 20)이다. physics asset body는
// arm(Simulated)·root(Default)·hand(Kinematic)·missing(메시에 없는 뼈) 순이고, constraint 하나(arm
// → root)와 충돌 끔 쌍 (arm, hand)를 둔다.
struct Ragdoll {
    Ragdoll() noexcept : assets(fixture), hero(fixture.allocator), none(fixture.allocator) {
        auto borrowed = assets.Write();
        SkeletalMesh* mesh =
            borrowed ? skinned_mesh_component_tests_file::Get(borrowed.Value()) : nullptr;
        ready = assets.ready && mesh != nullptr &&
                assets.AddBone(*mesh, "hand", 1, Vec3d(BoneSpacing, 0.0, 0.0)) &&
                UsePhysicsWorld(fixture, subsystems) && hero.TryAssign(HeroAsset, {}).IsOk();
    }

    // physics asset 사본을 만든다. handResponse는 hand body 응답, withConstraint면 constraint를
    // 둔다.
    SharedPtr<const PhysicsAssetShared>
    MakePhysics(BodyCollisionResponse handResponse = BodyCollisionResponse::Enabled,
                bool withConstraint = true) noexcept {
        Allocator& allocator = fixture.allocator;
        auto made = SharedPtr<PhysicsAssetShared>::TryMake(allocator, allocator);
        if (!made) {
            return {};
        }

        PhysicsAssetShared& physics = *made.Value();
        const char* const bones[] = {"arm", "root", "hand", "missing"};
        const BodyPhysicsType types[] = {BodyPhysicsType::Simulated, BodyPhysicsType::Default,
                                         BodyPhysicsType::Kinematic, BodyPhysicsType::Default};
        for (usize index = 0; index < TestBodies; ++index) {
            auto added = physics.bodies.TryEmplaceBack(allocator);
            if (!added) {
                return {};
            }

            PhysicsAssetBodyShared& body = *added.Value();
            body.boneName = assets.Intern(bones[index]);
            body.physicsType = types[index];
            body.collisionResponse = static_cast<int32>(index) == HandBody
                                         ? handResponse
                                         : BodyCollisionResponse::Enabled;
            if (!body.elements.TryPushBack(BodyShapeElement::Sphere(BodyRadius)) ||
                !physics.bodyIndices.Insert(body.boneName, static_cast<int32>(index))) {
                return {};
            }
        }

        if (withConstraint) {
            auto added = physics.constraints.TryEmplaceBack(allocator);
            if (!added) {
                return {};
            }

            PhysicsAssetConstraint& constraint = *added.Value();
            constraint.jointName = assets.Intern("arm");
            constraint.childBone = assets.Intern("arm");
            constraint.parentBone = assets.Intern("root");
            constraint.parentFrame.translation = Vec3d(BoneSpacing, 0.0, 0.0);
            if (!physics.constraintIndices.Insert(constraint.jointName, 0)) {
                return {};
            }
        }

        PhysicsAssetBodyPair pair;
        pair.first = ArmBody;
        pair.second = HandBody;
        if (!physics.collisionDisabledPairs.TryPushBack(pair)) {
            return {};
        }

        return SharedPtr<const PhysicsAssetShared>(Move(made.Value()));
    }

    // 메시 사본(physics를 붙인)을 component에 넣는다.
    bool ApplyMesh(ObjectHandle mesh, SharedPtr<const PhysicsAssetShared> physics) noexcept {
        auto made = SharedPtr<SkinnedMeshShared>::TryMake(fixture.allocator, fixture.allocator);
        auto borrowed = assets.Write();
        SkeletalMesh* skeletal =
            borrowed ? skinned_mesh_component_tests_file::Get(borrowed.Value()) : nullptr;
        if (!made || skeletal == nullptr ||
            !ReadSkinnedMeshShared(*skeletal, assets.skeleton, nullptr, &assets.registry,
                                   *made.Value())) {
            return false;
        }

        made.Value()->physicsAsset = Move(physics);
        SharedPtr<const SkinnedMeshShared> shared(Move(made.Value()));
        return With(mesh, [&](SkeletalMeshComponent& component) noexcept {
            return component.SetSkinnedAsset(hero).IsOk() &&
                   component.ApplyLoadedSkinnedMesh(HeroAsset, shared).IsOk();
        });
    }

    // 새 Actor에 SkeletalMeshComponent를 더하고 생성·파괴 통지를 센다. setup은 메시를 넣기 전에
    // 부른다.
    template <class Setup>
    ObjectHandle Spawn(Setup&& setup, SharedPtr<const PhysicsAssetShared> physics = {}) noexcept {
        auto spawned = fixture.world->SpawnActor<EmptyActor>(SpawnParams{});
        if (!spawned) {
            return {};
        }

        auto added = fixture.world->AddComponent<SkeletalMeshComponent>(spawned.Value());
        if (!added) {
            return {};
        }

        const ObjectHandle mesh = added.Value();
        const bool configured = With(mesh, [&](SkeletalMeshComponent& component) noexcept {
            (void)component.componentPhysicsStateChanged.TryAddLambda(
                [](WeakObjectRef<PrimitiveComponent>, ComponentPhysicsStateChange change) noexcept {
                    if (change == ComponentPhysicsStateChange::Created) {
                        ++Received::created;
                    } else {
                        ++Received::destroyed;
                    }
                });
            setup(component);
            return true;
        });
        return configured && ApplyMesh(mesh, physics ? Move(physics) : MakePhysics())
                   ? mesh
                   : ObjectHandle{};
    }

    ObjectHandle Spawn() noexcept {
        return Spawn([](SkeletalMeshComponent&) noexcept {});
    }

    template <class Fn>
    bool With(ObjectHandle mesh, Fn&& fn) noexcept {
        auto called = fixture.world->With<SkeletalMeshComponent>(mesh, fn);
        return called && called.Value();
    }

    // component 값을 읽는다(빌리는 동안만).
    template <class Fn>
    void Inspect(ObjectHandle mesh, Fn&& fn) noexcept {
        CHECK(With(mesh, [&](SkeletalMeshComponent& component) noexcept {
            fn(component);
            return true;
        }));
    }

    PhysicsScene& Scene() noexcept {
        return *fixture.world->GetPhysicsScene();
    }

    BodyKinematics Read(PhysicsBodyHandle body) noexcept {
        auto read = Scene().ReadKinematics(body);
        CHECK(read);
        return read ? read.Value() : BodyKinematics{};
    }

    void Frames(int count) noexcept {
        for (int frame = 0; frame < count; ++frame) {
            CHECK(fixture.world->Tick(FrameSeconds));
        }
    }

    Fixture fixture;
    SkinnedAssets assets;
    WorldSubsystemType subsystems[1];
    SoftObjectRef<SkinnedAsset> hero;
    SoftObjectRef<PhysicsAsset> none;
    bool ready = false;
};

} // namespace

// body는 physics asset 순이고 루트 body는 뼈 순서로 처음 body가 있는 뼈(root — body 1)다. 메시에
// 없는 뼈의 body는 빈 handle이다. body는 뼈 월드 자리에 있고, constraint 하나가 생긴다. 시뮬레이션
// 표지·무게는 9.1절 생성 규칙이다(컴포넌트 simulatePhysics 거짓: Simulated만 시뮬레이션·무게 1).
// 상태가 생기고 지워질 때 통지가 한 번씩 나간다.
TEST(SkeletalPhysics_CreatesBodiesFromPhysicsAsset) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const uint32 sceneBodies = rig.Scene().Stats().bodies;
    const ObjectHandle mesh = rig.Spawn();
    REQUIRE(!mesh.IsNull());
    CHECK(Received::created == 1);
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(component.HasSystemState(SystemStateKind::Physics));
        REQUIRE(component.PhysicsBodies().Size() == TestBodies);
        CHECK(component.RootBodyIndex() == RootBody);
        CHECK(component.PhysicsBodies()[MissingBody].IsNull());
        CHECK(component.PhysicsBodies()[ArmBody] != component.PhysicsBodies()[RootBody]);
        REQUIRE(component.PhysicsConstraints().Size() == 1u);
        CHECK(!component.PhysicsConstraints()[0].IsNull());
        CHECK(component.IsBodySimulating(ArmBody) && component.BodyBlendWeight(ArmBody) == 1.0f);
        CHECK(!component.IsBodySimulating(RootBody) && component.BodyBlendWeight(RootBody) == 0.0f);
        CHECK(!component.IsBodySimulating(HandBody) && component.BodyBlendWeight(HandBody) == 0.0f);
        CHECK(!component.IsBodySimulating(MissingBody));
        CHECK(!component.IsBodySimulating(-1) && component.BodyBlendWeight(99) == 0.0f);
        // 찾기: None은 루트 body, 이름은 physics asset body 번호.
        CHECK(component.GetBodyHandle(Name()) == component.PhysicsBodies()[RootBody]);
        CHECK(component.GetBodyHandle(rig.assets.Intern("arm")) ==
              component.PhysicsBodies()[ArmBody]);
        CHECK(component.BodyIndex(rig.assets.Intern("hand")) == HandBody);
        CHECK(component.BodyIndex(rig.assets.Intern("grip")) ==
              SkeletalMeshComponent::NoPhysicsBody);
        CHECK(component.GetBodyHandle(rig.assets.Intern("grip")).IsNull());
        const BodyKinematics hand = rig.Read(component.PhysicsBodies()[HandBody]);
        CHECK(Near(hand.location.x, BoneSpacing * 2.0) && Near(hand.location.z, 0.0));
    });
    CHECK(rig.Scene().Stats().bodies == sceneBodies + 3u);

    // 물리 상태를 지우면(충돌 끔) body가 모두 사라지고 통지가 나간다.
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetCollisionEnabled(CollisionEnabled::NoCollision));
        CHECK(!component.HasSystemState(SystemStateKind::Physics));
        CHECK(component.PhysicsBodies().IsEmpty() && component.PhysicsConstraints().IsEmpty());
        CHECK(component.RootBodyIndex() == SkeletalMeshComponent::NoPhysicsBody);
    });
    CHECK(Received::destroyed == 1);
    CHECK(rig.Scene().Stats().bodies == sceneBodies);
}

// 컴포넌트가 시뮬레이션하면 Default body도 시뮬레이션한다(무게 0). Simulated·Default body는
// 떨어지고 Kinematic body는 제자리다. 응답 Disabled body는 질의에 맞지 않고, 맞은 body hit는
// item·뼈 이름을 나른다.
TEST(SkeletalPhysics_MotionAndBodyCollision) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.Spawn(
        [](SkeletalMeshComponent& component) noexcept { component.SetSimulatePhysics(true); },
        rig.MakePhysics(BodyCollisionResponse::Disabled, false));
    REQUIRE(!mesh.IsNull());
    PhysicsBodyHandle bodies[TestBodies];
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        REQUIRE(component.PhysicsBodies().Size() == TestBodies);
        CHECK(component.PhysicsConstraints().IsEmpty());
        CHECK(component.IsBodySimulating(RootBody) && component.BodyBlendWeight(RootBody) == 0.0f);
        CHECK(component.IsBodySimulating(ArmBody) && component.BodyBlendWeight(ArmBody) == 1.0f);
        CHECK(!component.IsBodySimulating(HandBody));
        for (usize index = 0; index < TestBodies; ++index) {
            bodies[index] = component.PhysicsBodies()[index];
        }
    });

    const QueryFilter visibility = QueryFilter::ByChannel(CollisionChannel::Visibility);
    HitResult hit;
    CHECK(!LineTraceFirst(*rig.fixture.world, Vec3d(BoneSpacing * 2.0, 0.0, TraceReach),
                          Vec3d(BoneSpacing * 2.0, 0.0, -TraceReach), visibility, {}, hit));
    REQUIRE(LineTraceFirst(*rig.fixture.world, Vec3d(BoneSpacing, 0.0, TraceReach),
                           Vec3d(BoneSpacing, 0.0, -TraceReach), visibility, {}, hit));
    CHECK(hit.component == mesh && hit.item == ArmBody);
    CHECK(hit.boneName == rig.assets.Intern("arm"));

    rig.Frames(FallFrames);
    CHECK(rig.Read(bodies[RootBody]).location.z < -BodyRadius);
    CHECK(rig.Read(bodies[ArmBody]).location.z < -BodyRadius);
    CHECK(Near(rig.Read(bodies[HandBody]).location.z, 0.0));
}

// Static 컴포넌트는 모든 body가 Static이고(시뮬레이션 표지 거짓) constraint를 만들지 않는다.
// follower에는 물리 상태가 없다.
TEST(SkeletalPhysics_StaticComponentAndFollower) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle still = rig.Spawn([](SkeletalMeshComponent& component) noexcept {
        component.SetMobility(ComponentMobility::Static);
        component.SetSimulatePhysics(true);
    });
    REQUIRE(!still.IsNull());
    PhysicsBodyHandle arm;
    rig.Inspect(still, [&](SkeletalMeshComponent& component) noexcept {
        REQUIRE(component.PhysicsBodies().Size() == TestBodies);
        CHECK(component.PhysicsConstraints().IsEmpty());
        for (int32 body = 0; body < static_cast<int32>(TestBodies); ++body) {
            CHECK(!component.IsBodySimulating(body));
        }

        arm = component.PhysicsBodies()[ArmBody];
    });
    rig.Frames(FallFrames);
    CHECK(Near(rig.Read(arm).location.z, 0.0));

    const ObjectHandle leader = rig.Spawn();
    const ObjectHandle follower = rig.Spawn();
    REQUIRE(!leader.IsNull() && !follower.IsNull());
    rig.Inspect(follower, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(component.HasSystemState(SystemStateKind::Physics));
        REQUIRE(component.SetLeaderPoseComponent(leader));
        CHECK(!component.HasSystemState(SystemStateKind::Physics));
        CHECK(component.PhysicsBodies().IsEmpty());
    });
}

// override가 있으면 그 사본만 쓴다(로드 전이면 물리 상태 없음 — 메시 값으로 대신하지 않는다). 다른
// 에셋의 사본은 거부한다. override를 비우면 메시 값으로 돌아간다.
TEST(SkeletalPhysics_PhysicsAssetOverride) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.Spawn();
    REQUIRE(!mesh.IsNull());
    SoftObjectRef<PhysicsAsset> override(rig.fixture.allocator);
    REQUIRE(override.TryAssign(OverrideAsset, {}));
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        REQUIRE(component.SetPhysicsAsset(override));
        CHECK(component.PhysicsAssetOverride() == override);
        CHECK(component.GetPhysicsAsset() == nullptr);
        CHECK(!component.HasSystemState(SystemStateKind::Physics));

        auto single =
            SharedPtr<PhysicsAssetShared>::TryMake(rig.fixture.allocator, rig.fixture.allocator);
        REQUIRE(single);
        auto body = single.Value()->bodies.TryEmplaceBack(rig.fixture.allocator);
        REQUIRE(body);
        body.Value()->boneName = rig.assets.Intern("hand");
        REQUIRE(body.Value()->elements.TryPushBack(BodyShapeElement::Sphere(BodyRadius)));
        REQUIRE(single.Value()->bodyIndices.Insert(body.Value()->boneName, 0));
        SharedPtr<const PhysicsAssetShared> shared(Move(single.Value()));
        CHECK(component.ApplyLoadedPhysicsAsset(OtherOverrideAsset, shared).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(component.ApplyLoadedPhysicsAsset(OverrideAsset, nullptr).Error() ==
              ErrorCode::InvalidArgument);
        REQUIRE(component.ApplyLoadedPhysicsAsset(OverrideAsset, shared));
        CHECK(component.GetPhysicsAsset() == shared.Get());
        CHECK(component.HasSystemState(SystemStateKind::Physics));
        CHECK(component.PhysicsBodies().Size() == 1u && component.RootBodyIndex() == 0);

        // 같은 값은 무동작, forceReInit은 다시 만든다.
        const int created = Received::created;
        REQUIRE(component.SetPhysicsAsset(override));
        CHECK(Received::created == created);
        REQUIRE(component.SetPhysicsAsset(override, true));
        CHECK(Received::created == created + 1);
        CHECK(component.PhysicsBodies().Size() == 1u);

        REQUIRE(component.SetPhysicsAsset(rig.none));
        CHECK(component.GetPhysicsAsset() != nullptr);
        CHECK(component.PhysicsBodies().Size() == TestBodies);
    });
}

// ForEachBodyBelow(UE 규칙): 뼈와 그 자손 body를 body 번호 순으로, includeSelf·skipCustomType에
// 따라. None·includeSelf·!skipCustomType만 모든 body(빈 handle 포함)이고 그 밖의 None·없는 뼈는
// 0이다. 물리 상태가 없으면 0이다.
TEST(SkeletalPhysics_ForEachBodyBelow) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.Spawn();
    REQUIRE(!mesh.IsNull());
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        const Name root = rig.assets.Intern("root");
        const Name arm = rig.assets.Intern("arm");
        int32 order[TestBodies] = {};
        int32 seen = 0;
        const auto record = [&](int32 body, PhysicsBodyHandle handle) noexcept {
            CHECK(handle == component.PhysicsBodies()[static_cast<usize>(body)]);
            if (seen < static_cast<int32>(TestBodies)) {
                order[seen] = body;
            }

            ++seen;
        };
        CHECK(component.ForEachBodyBelow(root, true, false, record) == 3);
        CHECK(seen == 3 && order[0] == ArmBody && order[1] == RootBody && order[2] == HandBody);
        seen = 0;
        CHECK(component.ForEachBodyBelow(root, false, false, record) == 2);
        CHECK(order[0] == ArmBody && order[1] == HandBody);
        seen = 0;
        CHECK(component.ForEachBodyBelow(arm, false, false, record) == 1 && order[0] == HandBody);
        // arm(Simulated)·hand(Kinematic)는 사용자 지정 종류라 건너뛴다.
        CHECK(component.ForEachBodyBelow(arm, true, true, record) == 0);
        seen = 0;
        CHECK(component.ForEachBodyBelow(root, true, true, record) == 1 && order[0] == RootBody);
        seen = 0;
        CHECK(component.ForEachBodyBelow(Name(), true, false, record) ==
              static_cast<int32>(TestBodies));
        CHECK(component.ForEachBodyBelow(Name(), false, false, record) == 0);
        CHECK(component.ForEachBodyBelow(Name(), true, true, record) == 0);
        CHECK(component.ForEachBodyBelow(rig.assets.Intern("grip"), true, false, record) == 0);

        component.WakeAllRigidBodies();
        CHECK(component.SetCollisionEnabled(CollisionEnabled::NoCollision));
        seen = 0;
        CHECK(component.ForEachBodyBelow(root, true, false, record) == 0);
        CHECK(component.ForEachBodyBelow(Name(), true, false, record) == 0);
        CHECK(seen == 0);
    });
}

} // namespace rocks::test::skeletal_mesh_physics_tests_file
