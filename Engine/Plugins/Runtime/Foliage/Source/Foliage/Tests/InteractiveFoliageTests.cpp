// 닿으면 휘는 식생 액터의 시험이다(Docs/Design/Foliage 14.8절): 메시에 맞추는 캡슐, 지나가는 몸과
// 피해에 휘고 돌아오기, 느끼지 않는 것들, 머티리얼에 넘기는 값, 전용 서버.
#include <Base/Compiler.h>

#include "FoliageDisplayTestSupport.h"

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>
#include <Core/Math/MathUtility.h>
#include <Foliage/Interactive/InteractiveFoliageActor.generated.h>
#include <Foliage/Interactive/InteractiveFoliageActor.h>
#include <Foliage/Interactive/InteractiveFoliageComponent.generated.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/CapsuleComponent.generated.h>
#include <World/Primitives/CapsuleComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/SphereComponent.generated.h>
#include <World/Primitives/SphereComponent.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>

namespace rocks::test::interactive_foliage_file {

namespace {

using foliage_display::FoliageWorldRig;
using foliage_display::PlantAssets;

constexpr uint64 ShrubMesh = 0x7f30;
// 떨기나무의 반지름 70 cm에 사람의 30 cm를 더하면 닿는 거리는 100 cm다.
constexpr float ShrubRadius = 70.0f;
constexpr float ShrubHalfHeight = 80.0f;
constexpr float WalkerRadius = 30.0f;
constexpr float WalkerHalfHeight = 80.0f;
constexpr double FarX = 5000.0;
constexpr int SwingFrames = 12;
// 기본 감쇠로 멎기에 넉넉한 시간이다.
constexpr int CalmFrames = 1500;

bool IsUpright(const Vec4& bend) noexcept {
    return bend == Vec4(0.0f, 0.0f, 1.0f, 0.0f);
}

// 점이 눕는 쪽이다. 위쪽 축을 (x, y, 0)으로 w바퀴 돌린다.
Vec2d Lean(const Vec4& bend) noexcept {
    const double sine = math::Sin(static_cast<double>(bend.w) * 2.0 * math::Pi<double>);
    return Vec2d(bend.y * sine, -bend.x * sine);
}

// 떨기나무 메시와 물리가 있는 World다.
struct ShrubScene {
    explicit ShrubScene(uint64 context, bool isDedicatedServer = false) noexcept
        : assets(context), extra{PhysicsWorldSubsystem::Type()} {
        const ObjectHandle mesh =
            assets.AddMesh(ShrubMesh, [](StaticMesh& value, ObjectHandle) noexcept {
                value.renderData.box.min = Vec3d(-50.0, -50.0, 0.0);
                value.renderData.box.max = Vec3d(50.0, 50.0, 160.0);
                value.renderData.sphereRadius = 100.0;
                return true;
            });
        if (!assets.isReady || mesh.IsNull() || !assets.cooked.Publish()) {
            return;
        }

        auto made = UniquePtr<FoliageWorldRig>::TryMake(allocator, assets, WorldKind::Game,
                                                        Span<const WorldSubsystemType>(extra),
                                                        isDedicatedServer);
        if (made) {
            rig = rocks::Move(made.Value());
            isReady = rig->isReady;
        }
    }

    World& Get() noexcept {
        return *rig->world;
    }

    ObjectHandle AddPlant(const Vec3d& place = Vec3d::Zero(), const Vec3d& scale = Vec3d::One(),
                          bool hasMesh = true) noexcept {
        auto spawned = Get().SpawnActorDeferred<InteractiveFoliageActor>(
            SpawnParams::At(Transform(Quatd::Identity(), place, scale)));
        if (!spawned) {
            return {};
        }

        ObjectHandle mesh;
        Edit(spawned.Value(), [&mesh](InteractiveFoliageActor& plant) noexcept {
            mesh = plant.StaticMeshComponentHandle();
        });
        SoftObjectRef<StaticMesh> reference(allocator);
        CHECK(!hasMesh || reference.TryAssign(asset_test::FixedId(ShrubMesh), StringView()));
        CHECK(Get().With<StaticMeshComponent>(mesh, [&](StaticMeshComponent& value) noexcept {
            return value.SetStaticMesh(reference);
        }));
        return Get().FinishSpawning(spawned.Value()) ? spawned.Value() : ObjectHandle{};
    }

    // 루트가 사람 크기의 캡슐인 액터다.
    ObjectHandle AddWalker(const Vec3d& place, StringView profile = "Pawn") noexcept {
        return AddShape<CapsuleComponent>(place, profile, [](CapsuleComponent& shape) noexcept {
            return shape.SetCapsuleSize(WalkerRadius, WalkerHalfHeight);
        });
    }

    template <class Shape, class Configure>
    ObjectHandle AddShape(const Vec3d& place, StringView profile, Configure&& configure) noexcept {
        auto actor = Get().SpawnActorDeferred<Actor>();
        if (!actor) {
            return {};
        }

        auto shape = Get().AddComponent<Shape>(actor.Value());
        CHECK(shape && Get().With<Shape>(shape.Value(), [&](Shape& value) noexcept {
            value.SetMobility(ComponentMobility::Movable);
            value.SetGenerateOverlapEvents(true);
            CHECK(configure(value) && value.SetCollisionProfileName(profile));
            return value.SetRelativeLocation(place);
        }));
        CHECK(Get().With<Actor>(actor.Value(), [&shape](Actor& value) noexcept {
            return value.SetRootComponent(shape.Value());
        }));
        return Get().FinishSpawning(actor.Value()) ? actor.Value() : ObjectHandle{};
    }

    void Move(ObjectHandle actor, const Vec3d& place) noexcept {
        ObjectHandle root;
        CHECK(Get().With<Actor>(actor,
                                [&root](Actor& value) noexcept { root = value.RootComponent(); }));
        CHECK(Get().With<SceneComponent>(root, [&place](SceneComponent& value) noexcept {
            return value.SetWorldLocationAndRotation(place, value.WorldQuaternion());
        }));
    }

    void Step(int frames) noexcept {
        for (int frame = 0; frame < frames; ++frame) {
            CHECK(rig->Tick());
        }
    }

    template <class Call>
    void Edit(ObjectHandle plant, Call&& call) noexcept {
        CHECK(Get().With<InteractiveFoliageActor>(plant, call));
    }

    Vec4 Bend(ObjectHandle plant) noexcept {
        Vec4 bend;
        Edit(plant, [&bend](InteractiveFoliageActor& value) noexcept { bend = value.Bend(); });
        return bend;
    }

    bool IsAwake(ObjectHandle plant) noexcept {
        bool isAwake = false;
        Edit(plant,
             [&isAwake](InteractiveFoliageActor& value) noexcept { isAwake = value.IsAwake(); });
        return isAwake;
    }

    // 캡슐의 반지름, 반 높이, 상대 높이다.
    Vec3d Capsule(ObjectHandle plant) noexcept {
        ObjectHandle capsule;
        Edit(plant, [&capsule](InteractiveFoliageActor& value) noexcept {
            capsule = value.CapsuleHandle();
        });
        Vec3d size;
        CHECK(
            Get().With<CapsuleComponent>(capsule, [&size](const CapsuleComponent& shape) noexcept {
                size = Vec3d(shape.UnscaledCapsuleRadius(), shape.UnscaledCapsuleHalfHeight(),
                             shape.RelativeTransform().translation.z);
            }));
        return size;
    }

    // 메시 컴포넌트에 넘긴 값의 index번부터 네 개다.
    Vec4 Written(ObjectHandle plant, usize index) noexcept {
        ObjectHandle mesh;
        Edit(plant, [&mesh](InteractiveFoliageActor& value) noexcept {
            mesh = value.StaticMeshComponentHandle();
        });
        Vec4 written;
        CHECK(Get().With<PrimitiveComponent>(mesh, [&](const PrimitiveComponent& value) noexcept {
            const Span<const float> data = value.CustomPrimitiveData();
            if (index + 4 <= data.Size()) {
                written = Vec4(data[index], data[index + 1], data[index + 2], data[index + 3]);
            }
        }));
        return written;
    }

    SystemAllocator allocator;
    PlantAssets assets;
    WorldSubsystemType extra[1];
    UniquePtr<FoliageWorldRig> rig;
    bool isReady = false;
};

} // namespace

TEST(Foliage_InteractiveCapsuleFitsTheMesh) {
    ShrubScene scene(0x7f31);
    REQUIRE(scene.isReady);
    const ObjectHandle plant = scene.AddPlant();
    const ObjectHandle bare = scene.AddPlant(Vec3d(FarX, 0.0, 0.0), Vec3d::One(), false);
    REQUIRE(!plant.IsNull() && !bare.IsNull());
    const Vec3d fallback(InteractiveFoliageActor::DefaultCapsuleRadius,
                         InteractiveFoliageActor::DefaultCapsuleHalfHeight, 0.0);
    CHECK(scene.Capsule(plant) == fallback);
    REQUIRE(scene.rig->Settle());
    CHECK(scene.Capsule(plant) == Vec3d(ShrubRadius, ShrubHalfHeight, ShrubHalfHeight));
    CHECK(scene.Capsule(bare) == fallback);
    scene.Step(2);
    CHECK(!scene.IsAwake(plant) && !scene.IsAwake(bare));
}

TEST(Foliage_InteractiveBendsAwayFromAWalkerAndReturns) {
    ShrubScene scene(0x7f32);
    REQUIRE(scene.isReady);
    const ObjectHandle plant = scene.AddPlant();
    const ObjectHandle walker = scene.AddWalker(Vec3d(-FarX, 0.0, 80.0));
    REQUIRE(!plant.IsNull() && !walker.IsNull() && scene.rig->Settle());
    scene.Step(2);
    REQUIRE(!scene.IsAwake(plant) && IsUpright(scene.Bend(plant)));

    scene.Move(walker, Vec3d(-60.0, 0.0, 80.0));
    scene.Step(SwingFrames);
    const Vec4 bend = scene.Bend(plant);
    CHECK(scene.IsAwake(plant) && bend.w < 0.0f && Lean(bend).x > 0.0);
    CHECK(math::Abs(Lean(bend).y) < 1.0e-6 && scene.Written(plant, 0) == bend);

    scene.Move(walker, Vec3d(FarX, 0.0, 80.0));
    scene.Step(CalmFrames);
    CHECK(!scene.IsAwake(plant) && IsUpright(scene.Bend(plant)));
    CHECK(IsUpright(scene.Written(plant, 0)));
}

// 뒤집고 키운 식생도 넓어진 만큼 느낀다. 배율이 1이면 닿지 않는 거리다.
TEST(Foliage_InteractiveScaledPlantFeelsItsWidth) {
    ShrubScene scene(0x7f33);
    REQUIRE(scene.isReady);
    const ObjectHandle plant = scene.AddPlant(Vec3d::Zero(), Vec3d(-2.0, 2.0, 2.0));
    const ObjectHandle walker = scene.AddWalker(Vec3d(0.0, 130.0, 80.0));
    REQUIRE(!plant.IsNull() && !walker.IsNull() && scene.rig->Settle());
    scene.Step(SwingFrames);
    CHECK(scene.Bend(plant).w < 0.0f && Lean(scene.Bend(plant)).y < 0.0);
}

// 레벨의 볼륨과 trigger, 이웃한 식생에는 깨지도 휘지도 않는다.
TEST(Foliage_InteractiveIgnoresVolumesAndOtherPlants) {
    ShrubScene scene(0x7f34);
    REQUIRE(scene.isReady);
    const ObjectHandle plant = scene.AddPlant();
    const ObjectHandle neighbour = scene.AddPlant(Vec3d(50.0, 0.0, 0.0));
    for (const StringView profile : {StringView("Trigger"), StringView("OverlapAll"),
                                     StringView("OverlapAllDynamic"), StringView("BlockAll")}) {
        CHECK(!scene
                   .AddShape<BoxComponent>(Vec3d(20.0, 0.0, 50.0), profile,
                                           [](BoxComponent& box) noexcept {
                                               return box.SetBoxExtent(Vec3d(300.0, 300.0, 300.0));
                                           })
                   .IsNull());
    }

    REQUIRE(!plant.IsNull() && !neighbour.IsNull() && scene.rig->Settle());
    scene.Step(SwingFrames);
    CHECK(!scene.IsAwake(plant) && !scene.IsAwake(neighbour));
    CHECK(IsUpright(scene.Bend(plant)) && IsUpright(scene.Bend(neighbour)));
}

// 몸이 멀리 있는 액터의 감지 구가 닿아도 휘지 않는다. 겹치는 동안 깨어 있다가 몸이 오면 휜다.
TEST(Foliage_InteractiveWaitsForTheBodyBehindASensor) {
    ShrubScene scene(0x7f35);
    REQUIRE(scene.isReady);
    const ObjectHandle plant = scene.AddPlant();
    const ObjectHandle walker = scene.AddWalker(Vec3d(-400.0, 0.0, 80.0));
    REQUIRE(!plant.IsNull() && !walker.IsNull());
    auto sensor = scene.Get().AddComponent<SphereComponent>(walker);
    REQUIRE(sensor);
    ObjectHandle root;
    REQUIRE(scene.Get().With<Actor>(
        walker, [&root](Actor& value) noexcept { root = value.RootComponent(); }));
    REQUIRE(scene.Get().With<SphereComponent>(
        sensor.Value(), [&root](SphereComponent& sphere) noexcept -> Result<void> {
            sphere.SetGenerateOverlapEvents(true);
            sphere.SetMobility(ComponentMobility::Movable);
            CHECK(sphere.SetSphereRadius(600.0f) && sphere.SetCollisionProfileName("OverlapAll"));
            CHECK(sphere.SetCollisionObjectType(CollisionChannel::Pawn));
            return sphere.AttachTo(root);
        }));
    REQUIRE(scene.rig->Settle());
    scene.Step(SwingFrames);
    CHECK(scene.IsAwake(plant) && IsUpright(scene.Bend(plant)));
    scene.Move(walker, Vec3d(-60.0, 0.0, 80.0));
    scene.Step(SwingFrames);
    CHECK(scene.Bend(plant).w < 0.0f);
}

TEST(Foliage_InteractiveLetsGoOfADestroyedWalker) {
    ShrubScene scene(0x7f36);
    REQUIRE(scene.isReady);
    const ObjectHandle plant = scene.AddPlant();
    const ObjectHandle walker = scene.AddWalker(Vec3d(0.0, 60.0, 80.0));
    REQUIRE(!plant.IsNull() && !walker.IsNull() && scene.rig->Settle());
    scene.Step(SwingFrames);
    CHECK(scene.Bend(plant).w < 0.0f);
    REQUIRE(scene.Get().DestroyActor(walker));
    scene.Step(CalmFrames);
    CHECK(!scene.IsAwake(plant) && IsUpright(scene.Bend(plant)));
}

TEST(Foliage_InteractiveDamageBendsAlongTheShot) {
    ShrubScene scene(0x7f37);
    REQUIRE(scene.isReady);
    const ObjectHandle plant = scene.AddPlant();
    REQUIRE(!plant.IsNull() && scene.rig->Settle());
    scene.Step(2);
    REQUIRE(!scene.IsAwake(plant));
    const float nan = platform::PlatformMath::QuietNaN<float>();
    scene.Edit(plant, [nan](InteractiveFoliageActor& value) noexcept {
        CHECK(value.ApplyDamageImpulse(Vec3d(1.0, 0.0, 0.0), -1.0f).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(value.ApplyDamageImpulse(Vec3d(1.0, 0.0, 0.0), nan).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(value.ApplyDamageImpulse(Vec3d(0.0, 0.0, nan), 1.0f).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(!value.IsAwake());
        CHECK(value.ApplyDamageImpulse(Vec3d(0.0, 3.0, -4.0), 20.0f));
        CHECK(value.IsAwake());
    });
    scene.Step(4);
    CHECK(scene.Bend(plant).w < 0.0f && Lean(scene.Bend(plant)).y > 0.0);
    scene.Step(CalmFrames);
    CHECK(!scene.IsAwake(plant) && IsUpright(scene.Bend(plant)));
}

// 값은 정한 칸부터 쓴다. 범위를 넘은 번호는 마지막 네 칸이다.
TEST(Foliage_InteractiveWritesTheChosenDataIndex) {
    ShrubScene scene(0x7f38);
    REQUIRE(scene.isReady);
    const ObjectHandle plant = scene.AddPlant();
    const ObjectHandle past = scene.AddPlant(Vec3d(FarX, 0.0, 0.0));
    REQUIRE(!plant.IsNull() && !past.IsNull());
    scene.Edit(plant, [](InteractiveFoliageActor& value) noexcept {
        value.customPrimitiveDataIndex = 8;
        CHECK(value.ApplyDamageImpulse(Vec3d(1.0, 0.0, 0.0), 20.0f));
    });
    scene.Edit(past, [](InteractiveFoliageActor& value) noexcept {
        value.customPrimitiveDataIndex = 99;
        CHECK(value.ApplyDamageImpulse(Vec3d(1.0, 0.0, 0.0), 20.0f));
    });
    REQUIRE(scene.rig->Settle());
    scene.Step(4);
    CHECK(scene.Bend(plant).w < 0.0f && scene.Written(plant, 8) == scene.Bend(plant));
    CHECK(scene.Written(plant, 0) == Vec4());
    CHECK(scene.Bend(past).w < 0.0f && scene.Written(past, 32) == scene.Bend(past));
}

TEST(Foliage_InteractiveSleepsOnADedicatedServer) {
    ShrubScene scene(0x7f39, true);
    REQUIRE(scene.isReady);
    const ObjectHandle plant = scene.AddPlant();
    const ObjectHandle walker = scene.AddWalker(Vec3d(-60.0, 0.0, 80.0));
    REQUIRE(!plant.IsNull() && !walker.IsNull() && scene.rig->Settle());
    scene.Step(2);
    scene.Edit(plant, [](InteractiveFoliageActor& value) noexcept {
        CHECK(value.ApplyDamageImpulse(Vec3d(1.0, 0.0, 0.0), 20.0f));
    });
    scene.Step(SwingFrames);
    CHECK(!scene.IsAwake(plant) && IsUpright(scene.Bend(plant)));
}

} // namespace rocks::test::interactive_foliage_file
#endif
