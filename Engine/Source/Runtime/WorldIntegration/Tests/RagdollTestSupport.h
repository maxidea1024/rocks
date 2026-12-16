// 래그돌 시험 fixture다: 물리 장면이 있는 Game World, 뼈 root·arm·hand 시험 메시, body 넷(arm
// Simulated·root Default·hand Kinematic·missing)의 physics asset 사본, SkeletalMeshComponent 생성과
// 물리 상태 생성·파괴 통지 세기. SkeletalMeshPhysicsTests·PhysicalAnimationComponentTests가 쓴다.
#pragma once

#include "SkinnedMeshTestSupport.h"

#include <Physics/PhysicsWorldSubsystem.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.generated.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/Physics/BodyKinematics.h>
#include <World/Physics/PhysicsScene.h>
#include <WorldIntegration/Physics/PhysicsAssetShared.h>

namespace rocks::test::ragdoll_test_support {

using skinned_mesh_component_tests_file::EmptyActor;
using skinned_mesh_component_tests_file::Fixture;
using skinned_mesh_component_tests_file::HeroAsset;
using skinned_mesh_component_tests_file::SettingsFixture;
using skinned_mesh_component_tests_file::SkinnedAssets;

inline constexpr double FrameSeconds = 1.0 / 60.0;
inline constexpr double BodyRadius = 2.0;   // cm(뼈 사이 10 cm보다 작아 서로 닿지 않는다)
inline constexpr double BoneSpacing = 10.0; // cm(시험 메시 뼈 간격)
inline constexpr double PositionTolerance = 0.01;
// 시험 physics asset의 body 순서다: 뼈 순서와 다르게 둬 루트 body가 body 번호 1임을 본다.
inline constexpr int32 ArmBody = 0;
inline constexpr int32 RootBody = 1;
inline constexpr int32 HandBody = 2;
inline constexpr int32 MissingBody = 3;
inline constexpr usize TestBodies = 4;

inline bool Near(double value, double expected) noexcept {
    return math::Abs(value - expected) <= PositionTolerance;
}

struct Received {
    static inline int created = 0;
    static inline int destroyed = 0;
};

// fixture의 World를 물리 장면이 있는 Game World로 바꾼다(SkinnedAssets는 fixture 형식을 그대로
// 쓴다).
// scheduler가 있으면 World worker scheduler(WorldDesc::gcScheduler)로 넘긴다(물리 장면·천 작업이
// 쓴다).
inline bool UsePhysicsWorld(Fixture& fixture, WorldSubsystemType (&subsystems)[1],
                            WorkerScheduler* scheduler = nullptr) noexcept {
    fixture.world.Reset();
    subsystems[0] = PhysicsWorldSubsystem::Type();
    WorldDesc desc;
    desc.name = "SkeletalPhysics";
    desc.context = {0x534b4c5048ull, 1};
    desc.timeStep = {FrameSeconds, 0.25, 8};
    desc.kind = WorldKind::Game;
    desc.subsystems = Span<const WorldSubsystemType>(subsystems, 1);
    desc.gcScheduler = scheduler;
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
    Ragdoll() noexcept
        : settings(fixture), assets(fixture), hero(fixture.allocator), none(fixture.allocator) {
        auto borrowed = assets.Write();
        SkeletalMesh* mesh =
            borrowed ? skinned_mesh_component_tests_file::Get(borrowed.Value()) : nullptr;
        ready = settings.ready && assets.ready && mesh != nullptr &&
                assets.AddBone(*mesh, "hand", 1, Vec3d(BoneSpacing, 0.0, 0.0)) &&
                UsePhysicsWorld(fixture, subsystems) && hero.TryAssign(HeroAsset, {}).IsOk();
    }

    // physics asset 사본을 만든다. handResponse는 hand body 응답, withConstraint면 constraint를
    // 둔다.
    SharedPtr<const PhysicsAssetShared>
    MakePhysics(BodyCollisionResponse handResponse = BodyCollisionResponse::Enabled,
                bool withConstraint = true) noexcept {
        auto made = MakeMutablePhysics(handResponse, withConstraint);
        return made ? SharedPtr<const PhysicsAssetShared>(Move(made))
                    : SharedPtr<const PhysicsAssetShared>{};
    }

    // MakePhysics와 같은 사본을 고칠 수 있게 돌려준다(시험이 프로필 등을 더한 뒤 넘긴다).
    SharedPtr<PhysicsAssetShared>
    MakeMutablePhysics(BodyCollisionResponse handResponse = BodyCollisionResponse::Enabled,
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

        return Move(made.Value());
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
    // 물리 상태 생성이 읽는 CVar의 설정 문맥이다(World보다 먼저 없어진다 — 파괴는 읽지 않는다).
    SettingsFixture settings;
    SkinnedAssets assets;
    WorldSubsystemType subsystems[1];
    SoftObjectRef<SkinnedAsset> hero;
    SoftObjectRef<PhysicsAsset> none;
    bool ready = false;
};

// 래그돌 아래 넓은 Static 바닥 상자다(윗면 높이 top, cm). 시험 World의 profile 표가 비어 있어 충돌
// 값을 직접 넣는다(모든 채널 Block, WorldStatic). 실패면 빈 handle이다.
inline ObjectHandle SpawnStaticFloor(Ragdoll& rig, double top, double halfWidth,
                                     double halfHeight) noexcept {
    auto actor = rig.fixture.world->SpawnActor<EmptyActor>(SpawnParams{});
    if (!actor) {
        return {};
    }

    auto added = rig.fixture.world->AddComponent<BoxComponent>(actor.Value());
    if (!added) {
        return {};
    }

    auto configured =
        rig.fixture.world->With<BoxComponent>(added.Value(), [&](BoxComponent& box) noexcept {
            const bool placed =
                box.SetBoxExtent(Vec3d(halfWidth, halfWidth, halfHeight)).IsOk() &&
                box.SetRelativeLocation(Vec3d(0.0, 0.0, top - halfHeight)).IsOk() &&
                box.SetCollisionEnabled(CollisionEnabled::QueryAndPhysics).IsOk() &&
                box.SetCollisionObjectType(CollisionChannel::WorldStatic).IsOk() &&
                box.SetCollisionResponseToAllChannels(CollisionResponse::Block).IsOk();
            box.SetMobility(ComponentMobility::Static);
            return placed;
        });
    return configured && configured.Value() ? added.Value() : ObjectHandle{};
}

} // namespace rocks::test::ragdoll_test_support
