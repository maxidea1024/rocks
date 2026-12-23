#include <Base/Compiler.h>
#include <Core/Math/VolumeShape.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/LightBake/LightBakeImportanceVolume.generated.h>
#include <World/LightBake/LightBakeImportanceVolume.h>
#include <World/LightBake/LightBakeImportanceVolumeComponent.generated.h>
#include <World/LightBake/LightBakeImportanceVolumeComponent.h>
#include <World/LightBake/LightBakePortal.generated.h>
#include <World/LightBake/LightBakePortal.h>
#include <World/LightBake/LightBakePortalComponent.generated.h>
#include <World/LightBake/LightBakePortalComponent.h>
#include <World/LightBake/LightBakeVolumeShape.h>
#include <World/LightBake/VolumeLightmapDensityVolume.generated.h>
#include <World/LightBake/VolumeLightmapDensityVolume.h>
#include <World/LightBake/VolumeLightmapDensityVolumeComponent.generated.h>
#include <World/LightBake/VolumeLightmapDensityVolumeComponent.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/CapsuleComponent.generated.h>
#include <World/Primitives/CapsuleComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/Primitives/SphereComponent.generated.h>
#include <World/Primitives/SphereComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <math.h>
#include <stdio.h>

// 굽기 볼륨·portal 시험이다(Docs/Design/Ignis 14.8.2·14.8.7절 IG3b): 역할 컴포넌트의 부모 형상,
// 밀도 범위 검증, Actor 기본값(UE 대조), 저장 왕복.
using namespace rocks;
namespace world_light_bake_volume_tests_file {

namespace {

constexpr double Tolerance = 1.0e-6;
// 저장본을 원본 Level이 살아 있는 World에 다시 편입할 때의 레벨 인스턴스 id다.
constexpr Guid ReloadInstance{0x4c42564f00000000ull, 1};

bool Near(double value, double expected) noexcept {
    const bool same = fabs(value - expected) <= Tolerance;
    if (!same) {
        printf("  value %.9g, expected %.9g\n", value, expected);
    }

    return same;
}

bool NearVector(const Vec3d& value, double x, double y, double z) noexcept {
    return Near(value.x, x) && Near(value.y, y) && Near(value.z, z);
}

ErrorCode ErrorOf(const Result<void>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

template <class T>
T* Get(Borrow<T>& borrow) noexcept {
    auto pointer = borrow.Get();
    return pointer ? pointer.Value() : nullptr;
}

class BakeVolumeTestActor final : public Actor {
    ROCKS_NATIVE_TYPE(BakeVolumeTestActor, Actor, 0x6c1f0e93a4b27d58ull, 0xd2805b17c93e4fa1ull)

public:
    explicit BakeVolumeTestActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

struct Fixture {
    Fixture() noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk();
        if (registered) {
            auto token = RegisterNativeClass<BakeVolumeTestActor>(types);
            registered = static_cast<bool>(token);
            if (token) {
                actorToken = token.Value();
            }
        }

        WorldDesc desc;
        desc.name = "LightBakeVolumes";
        desc.context = {0x4c42564full, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = WorldKind::Editor;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~Fixture() {
        world.Reset();
        if (registered) {
            CHECK(types.Unregister(actorToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    // 빈 Actor(처음 부를 때 만든다)에 T를 붙인다.
    template <class T>
    ObjectHandle Add(ObjectHandle& actor) noexcept {
        if (actor.IsNull()) {
            auto spawned = world->SpawnActor<BakeVolumeTestActor>();
            if (!spawned) {
                return {};
            }

            actor = spawned.Value();
        }

        auto added = world->AddComponent<T>(actor);
        return added ? added.Value() : ObjectHandle{};
    }

    // role의 부모 형상 상태다(형상은 shape에 쓴다).
    LightBakeVolumeShapeStatus ShapeOf(ObjectHandle role, VolumeShape& shape) noexcept {
        auto status = world->With<SceneComponent>(role, [&](SceneComponent& value) noexcept {
            return LightBakeVolumeShapeOf(value, shape);
        });
        return status ? status.Value() : LightBakeVolumeShapeStatus::ShapeFailed;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken actorToken;
    bool registered = false;
    UniquePtr<World> world;
};

ObjectHandle AttachedRole(Fixture& fixture, ObjectHandle& actor, ObjectHandle parent) noexcept {
    const ObjectHandle role = fixture.Add<LightBakeImportanceVolumeComponent>(actor);
    if (role.IsNull()) {
        return {};
    }

    auto attached = fixture.world->With<SceneComponent>(
        role, [&](SceneComponent& value) noexcept { return value.AttachTo(parent); });
    return attached ? role : ObjectHandle{};
}

} // namespace

// 14.8.2절: 역할 컴포넌트의 영역은 부모 상자·구·캡슐의 world 형상이다.
TEST(LightBakeVolume_RoleTakesParentShape) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());

    ObjectHandle boxActor;
    const ObjectHandle box = fixture.Add<BoxComponent>(boxActor);
    REQUIRE(!box.IsNull());
    REQUIRE(world.With<BoxComponent>(box, [](BoxComponent& value) noexcept {
        if (auto extent = value.SetBoxExtent(Vec3d(10.0, 20.0, 30.0)); !extent) {
            return extent;
        }

        if (auto scale = value.SetRelativeScale(Vec3d(2.0, 2.0, 2.0)); !scale) {
            return scale;
        }

        return value.SetRelativeLocation(Vec3d(100.0, 0.0, 50.0));
    }));
    const ObjectHandle boxRole = AttachedRole(fixture, boxActor, box);
    REQUIRE(!boxRole.IsNull());
    VolumeShape shape;
    REQUIRE(fixture.ShapeOf(boxRole, shape) == LightBakeVolumeShapeStatus::Ok);
    CHECK(shape.kind == VolumeShapeKind::Box);
    CHECK(NearVector(shape.center, 100.0, 0.0, 50.0));
    CHECK(NearVector(shape.boxHalfExtent, 20.0, 40.0, 60.0));

    ObjectHandle sphereActor;
    const ObjectHandle sphere = fixture.Add<SphereComponent>(sphereActor);
    REQUIRE(!sphere.IsNull());
    REQUIRE(world.With<SphereComponent>(
        sphere, [](SphereComponent& value) noexcept { return value.SetSphereRadius(75.0f); }));
    const ObjectHandle sphereRole = AttachedRole(fixture, sphereActor, sphere);
    REQUIRE(!sphereRole.IsNull());
    REQUIRE(fixture.ShapeOf(sphereRole, shape) == LightBakeVolumeShapeStatus::Ok);
    CHECK(shape.kind == VolumeShapeKind::Sphere);
    CHECK(Near(shape.radius, 75.0));

    ObjectHandle capsuleActor;
    const ObjectHandle capsule = fixture.Add<CapsuleComponent>(capsuleActor);
    REQUIRE(!capsule.IsNull());
    REQUIRE(world.With<CapsuleComponent>(capsule, [](CapsuleComponent& value) noexcept {
        return value.SetCapsuleSize(30.0f, 90.0f);
    }));
    const ObjectHandle capsuleRole = AttachedRole(fixture, capsuleActor, capsule);
    REQUIRE(!capsuleRole.IsNull());
    REQUIRE(fixture.ShapeOf(capsuleRole, shape) == LightBakeVolumeShapeStatus::Ok);
    CHECK(shape.kind == VolumeShapeKind::Capsule);
    CHECK(Near(shape.radius, 30.0) && Near(shape.halfHeight, 90.0));
}

// 14.8.2절: 부모가 없거나 Shape가 아니면 ParentNotShape이고 shape는 그대로다.
TEST(LightBakeVolume_RoleWithoutShapeParent) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());

    ObjectHandle actor;
    const ObjectHandle lone = fixture.Add<LightBakeImportanceVolumeComponent>(actor);
    REQUIRE(!lone.IsNull());
    VolumeShape shape;
    shape.radius = 7.0;
    CHECK(fixture.ShapeOf(lone, shape) == LightBakeVolumeShapeStatus::ParentNotShape);
    CHECK(Near(shape.radius, 7.0));

    const ObjectHandle scene = fixture.Add<SceneComponent>(actor);
    REQUIRE(!scene.IsNull());
    const ObjectHandle role = AttachedRole(fixture, actor, scene);
    REQUIRE(!role.IsNull());
    CHECK(fixture.ShapeOf(role, shape) == LightBakeVolumeShapeStatus::ParentNotShape);
    CHECK(Near(shape.radius, 7.0));
}

// 14.8.2절: 밀도 범위 0 ≤ min ≤ max ≤ 3, 기본 (1, 3)(UE), 위반은 InvalidArgument이고 바꾸지 않는다.
TEST(LightBakeVolume_DensityMipRange) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());

    ObjectHandle actor;
    const ObjectHandle density = fixture.Add<VolumeLightmapDensityVolumeComponent>(actor);
    REQUIRE(!density.IsNull());
    REQUIRE(world.With<VolumeLightmapDensityVolumeComponent>(
        density, [](VolumeLightmapDensityVolumeComponent& value) noexcept {
            CHECK(value.AllowedMipLevelMin() == 1 && value.AllowedMipLevelMax() == 3);
            CHECK(value.SetAllowedMipLevelRange(0, 0).IsOk());
            CHECK(value.AllowedMipLevelMin() == 0 && value.AllowedMipLevelMax() == 0);
            CHECK(value.SetAllowedMipLevelRange(3, 3).IsOk());
            CHECK(value.AllowedMipLevelMin() == 3 && value.AllowedMipLevelMax() == 3);
            CHECK(value.SetAllowedMipLevelRange(0, 3).IsOk());

            const struct {
                int32 min;
                int32 max;
            } rejected[] = {{2, 1}, {0, 4}, {-1, 2}, {4, 4}, {-1, -1}};
            for (const auto& range : rejected) {
                CHECK(ErrorOf(value.SetAllowedMipLevelRange(range.min, range.max)) ==
                      ErrorCode::InvalidArgument);
                CHECK(value.AllowedMipLevelMin() == 0 && value.AllowedMipLevelMax() == 3);
            }
        }));
}

// 14.8.2절: 볼륨 Actor 기본값 — root 상자(반폭 100, 충돌 없음, 게임에서 숨김, Static), 역할
// 컴포넌트는 root에 붙은 Static이고 형상이 곧 root 상자다.
TEST(LightBakeVolume_VolumeActorDefaults) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());

    auto importance = world.SpawnActor<LightBakeImportanceVolume>();
    REQUIRE(importance);
    auto density = world.SpawnActor<VolumeLightmapDensityVolume>();
    REQUIRE(density);

    struct Pair {
        ObjectHandle bounds;
        ObjectHandle role;
    };

    auto importancePair = world.With<LightBakeImportanceVolume>(
        importance.Value(), [](LightBakeImportanceVolume& value) noexcept {
            CHECK(value.RootComponent() == value.BoundsHandle());
            return Pair{value.BoundsHandle(), value.VolumeHandle()};
        });
    REQUIRE(importancePair);
    auto densityPair = world.With<VolumeLightmapDensityVolume>(
        density.Value(), [](VolumeLightmapDensityVolume& value) noexcept {
            CHECK(value.RootComponent() == value.BoundsHandle());
            return Pair{value.BoundsHandle(), value.VolumeHandle()};
        });
    REQUIRE(densityPair);

    const Pair pairs[] = {importancePair.Value(), densityPair.Value()};
    for (const Pair& pair : pairs) {
        REQUIRE(!pair.bounds.IsNull() && !pair.role.IsNull());
        REQUIRE(world.With<BoxComponent>(pair.bounds, [](BoxComponent& box) noexcept {
            CHECK(NearVector(box.UnscaledBoxExtent(), 100.0, 100.0, 100.0));
            CHECK(box.CollisionProfileName() == StringView("NoCollision"));
            CHECK(box.IsHiddenInGame());
            CHECK(box.Mobility() == ComponentMobility::Static);
        }));
        REQUIRE(world.With<SceneComponent>(pair.role, [&](SceneComponent& role) noexcept {
            CHECK(role.Parent() == pair.bounds);
            CHECK(role.Mobility() == ComponentMobility::Static);
        }));
        VolumeShape shape;
        REQUIRE(fixture.ShapeOf(pair.role, shape) == LightBakeVolumeShapeStatus::Ok);
        CHECK(shape.kind == VolumeShapeKind::Box);
        CHECK(NearVector(shape.boxHalfExtent, 100.0, 100.0, 100.0));
    }

    REQUIRE(world.With<VolumeLightmapDensityVolumeComponent>(
        densityPair.Value().role, [](VolumeLightmapDensityVolumeComponent& value) noexcept {
            CHECK(value.AllowedMipLevelMin() == 1 && value.AllowedMipLevelMax() == 3);
        }));
}

// 14.8.2절: portal Actor root는 상대 축척 (10, 100, 100)의 Static portal이다(UE
// PortalComponent.cpp:20). 굽기 portal 변환은 그 world 변환이다.
TEST(LightBakeVolume_PortalDefaults) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());

    auto portal = world.SpawnActor<LightBakePortal>();
    REQUIRE(portal);
    auto handle = world.With<LightBakePortal>(portal.Value(), [](LightBakePortal& value) noexcept {
        CHECK(value.RootComponent() == value.PortalHandle());
        return value.PortalHandle();
    });
    REQUIRE(handle && !handle.Value().IsNull());
    REQUIRE(world.With<LightBakePortalComponent>(
        handle.Value(), [](LightBakePortalComponent& value) noexcept {
            CHECK(value.Mobility() == ComponentMobility::Static);
            CHECK(Near(LightBakePortalComponent::UnitHalfExtent, 1.0));
            CHECK(NearVector(value.WorldScale3D(), 10.0, 100.0, 100.0));
            auto transform = value.TryWorldTransform();
            CHECK(transform && NearVector(transform.Value().scale, 10.0, 100.0, 100.0));
        }));
}

// 14.8.7절: 밀도 범위는 Level 저장 왕복에서 남는다. 역할 컴포넌트 부착도 남는다.
TEST(LightBakeVolume_DensitySaveRoundTrip) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto level = world.CreateLevel("Volumes");
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();
    auto density = world.SpawnActor<VolumeLightmapDensityVolume>(params);
    REQUIRE(density);
    auto role = world.With<VolumeLightmapDensityVolume>(
        density.Value(),
        [](VolumeLightmapDensityVolume& value) noexcept { return value.VolumeHandle(); });
    REQUIRE(role);
    REQUIRE(world.With<VolumeLightmapDensityVolumeComponent>(
        role.Value(), [](VolumeLightmapDensityVolumeComponent& value) noexcept {
            return value.SetAllowedMipLevelRange(0, 2);
        }));

    Array<uint8> saved(fixture.allocator);
    {
        auto bytes =
            SaveObjectGraph(fixture.allocator, world.Objects(), world.Access(), level.Value());
        REQUIRE(bytes);
        saved = Move(bytes.Value());
    }

    // 부착 부모(native)는 저장 필드 attachParent로 남고 레벨 편입이 다시 만든다(SceneComponent
    // 주석). 그래서 바깥 생성 허가로 World에 읽어 편입한 뒤 본다. 원본 Level이 살아 있으므로 레벨
    // 인스턴스로 편입한다(Entity ID가 겹치지 않게 — Docs/Design/WorldEditing.ko.md 2.3절).
    auto permit = world.BeginExternalCreation();
    REQUIRE(permit);
    ObjectGraphLoadOptions loadOptions;
    loadOptions.worldOnlyCreationKey = permit.Value().CreationKey();
    auto loaded = LoadObjectGraph(fixture.allocator, world.Objects(), fixture.types, world.Access(),
                                  saved.View(), loadOptions);
    REQUIRE(loaded);
    const ObjectHandle loadedLevel = loaded.Value().Handle();
    LevelAdoptOptions adoptOptions;
    adoptOptions.levelInstanceGuid = ReloadInstance;
    auto adopted = world.AdoptLevel(Move(loaded.Value()), Move(adoptOptions));
    permit.Value().Release();
    REQUIRE(adopted);
    CHECK(adopted.Value().droppedEntries == 0);

    auto actorCount =
        world.With<Level>(loadedLevel, [](Level& value) noexcept { return value.Actors().Size(); });
    REQUIRE(actorCount);
    ObjectHandle loadedVolume;
    for (usize index = 0; index < actorCount.Value(); ++index) {
        auto actor = world.With<Level>(
            loadedLevel, [index](Level& value) noexcept { return value.Actors()[index]; });
        REQUIRE(actor);
        // 형이 다르면 With가 실패한다(밀도 볼륨 Actor만 찾는다).
        if (world.With<VolumeLightmapDensityVolume>(
                actor.Value(), [](VolumeLightmapDensityVolume&) noexcept { return true; })) {
            loadedVolume = actor.Value();
        }
    }

    REQUIRE(!loadedVolume.IsNull() && loadedVolume != density.Value());
    auto loadedRole = world.With<VolumeLightmapDensityVolume>(
        loadedVolume,
        [](VolumeLightmapDensityVolume& value) noexcept { return value.VolumeHandle(); });
    REQUIRE(loadedRole && !loadedRole.Value().IsNull());
    auto bounds = world.With<VolumeLightmapDensityVolume>(
        loadedVolume,
        [](VolumeLightmapDensityVolume& value) noexcept { return value.BoundsHandle(); });
    REQUIRE(bounds && !bounds.Value().IsNull());
    auto range = world.With<VolumeLightmapDensityVolumeComponent>(
        loadedRole.Value(), [](VolumeLightmapDensityVolumeComponent& value) noexcept {
            return value.AllowedMipLevelMin() == 0 && value.AllowedMipLevelMax() == 2;
        });
    CHECK(range && range.Value());
    auto attached = world.With<VolumeLightmapDensityVolumeComponent>(
        loadedRole.Value(), [&](VolumeLightmapDensityVolumeComponent& value) noexcept {
            return value.Parent() == bounds.Value();
        });
    CHECK(attached && attached.Value());
}

} // namespace world_light_bake_volume_tests_file
