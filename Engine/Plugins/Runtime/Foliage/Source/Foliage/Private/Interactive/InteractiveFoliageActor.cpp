// 닿으면 휘는 식생 액터(Docs/Design/Foliage 14장).
#include <Base/InitializerList.h>
#include <Collision/CollisionTypes.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Foliage/FoliageAllocator.h>
#include <Foliage/Interactive/InteractiveFoliageActor.generated.h>
#include <Foliage/Interactive/InteractiveFoliageActor.h>
#include <Foliage/Interactive/InteractiveFoliageComponent.generated.h>
#include <World/Actor.generated.h>
#include <World/Primitives/CapsuleComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>

#include "../FoliageLog.h"

#include <Core/Diagnostics/Log.h>

namespace rocks {

namespace {

// 메시 경계 구의 반지름에 곱한다(UE SetupCollisionCylinder).
constexpr double CapsuleRadiusShare = 0.7;
// 게임 World에서 깨어나면 FeelOnlyMovers가 응답을 줄인다.
constexpr StringView CapsuleProfile = "OverlapAllDynamic";
constexpr int32 MaxBendDataIndex = 32;

// 수직 원기둥 하나다(cm).
struct FoliageCylinder {
    Vec3d center;
    double radius = 0.0;
    double halfHeight = 0.0;
};

Vec2d HorizontalPart(const Vec3d& value) noexcept {
    return Vec2d(value.x, value.y);
}

// 액터를 대표하는 루트의 둘레다. 루트가 없거나 액터가 사라졌으면 거짓이다.
bool FindToucherCylinder(World& world, ObjectHandle actor, FoliageCylinder& cylinder,
                         Vec2d& velocity) noexcept {
    ObjectHandle root;
    const auto found = world.With<Actor>(actor, [&root, &velocity](const Actor& value) noexcept {
        root = value.RootComponent();
        velocity = HorizontalPart(value.Velocity());
    });
    return found && !root.IsNull() && !world.IsPendingDestroy(actor) &&
           world
               .With<SceneComponent>(root,
                                     [&cylinder](const SceneComponent& component) noexcept {
                                         cylinder.center = component.Bounds().origin;
                                         component.CalcBoundingCylinder(cylinder.radius,
                                                                        cylinder.halfHeight);
                                     })
               .IsOk();
}

// 레벨의 볼륨과 trigger는 WorldStatic이거나 WorldDynamic이다. 그 안에 있는 식생이 내내 휘어 있지
// 않게, 스스로 움직이는 것만 느낀다. 사람이 고른 충돌은 그대로 둔다.
Result<void> FeelOnlyMovers(CapsuleComponent& shape) noexcept {
    if (!EqualsIgnoringAsciiCase(shape.CollisionProfileName(), CapsuleProfile)) {
        return Result<void>::Success();
    }

    if (auto ignored = shape.SetCollisionResponseToAllChannels(CollisionResponse::Ignore);
        !ignored) {
        return ignored;
    }

    for (const CollisionChannel channel :
         {CollisionChannel::Pawn, CollisionChannel::PhysicsBody, CollisionChannel::Vehicle,
          CollisionChannel::Destructible}) {
        if (auto felt = shape.SetCollisionResponseToChannel(channel, CollisionResponse::Overlap);
            !felt) {
            return felt;
        }
    }

    return Result<void>::Success();
}

} // namespace

InteractiveFoliageActor::InteractiveFoliageActor(Allocator& allocator) noexcept
    : StaticMeshActor(allocator), contacts_(FoliageAllocator()), writtenBend_(spring_.Bend()) {
    // 처음 Tick이 닿은 것이 없음을 보고 끈다. 시작 전부터 닿아 있던 것도 놓치지 않는다.
    PrimaryTick().tick = true;
}

Result<void>
InteractiveFoliageActor::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    auto shaped = context.With(&InteractiveFoliageActor::staticMeshComponent,
                               [](StaticMeshComponent& mesh) noexcept {
                                   return mesh.SetCollisionProfileName("NoCollision");
                               });
    if (!shaped) {
        return shaped;
    }

    return context.With(
        &InteractiveFoliageActor::capsule, [](CapsuleComponent& shape) noexcept -> Result<void> {
            if (auto sized = shape.SetCapsuleSize(DefaultCapsuleRadius, DefaultCapsuleHalfHeight);
                !sized) {
                return sized;
            }

            if (auto profile = shape.SetCollisionProfileName(CapsuleProfile); !profile) {
                return profile;
            }

            shape.SetGenerateOverlapEvents(true);
            shape.SetCanEverAffectNavigation(false);
            // 메시를 늦게 읽으면 시작한 뒤에 높이를 맞춘다. Static이면 옮길 수 없다.
            shape.SetMobility(ComponentMobility::Movable);
            return Result<void>::Success();
        });
}

Result<void> InteractiveFoliageActor::ApplyDamageImpulse(const Vec3d& direction,
                                                         float damage) noexcept {
    if (!math::IsFinite(direction.z)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto applied = spring_.ApplyDamage(springSettings, HorizontalPart(direction), damage);
        !applied) {
        return applied;
    }

    if (GetWorld().IsDedicatedServer()) {
        spring_.Rest();
        return Result<void>::Success();
    }

    return SetAwake(true);
}

void InteractiveFoliageActor::FitCapsule(const StaticMeshComponent& mesh) noexcept {
    float radius = DefaultCapsuleRadius;
    float halfHeight = DefaultCapsuleHalfHeight;
    double center = 0.0;
    if (mesh.HasLoadedMeshInfo()) {
        // 바람을 위해 늘린 경계가 아니라 메시 자체의 것이다.
        const ComponentBounds& bounds = mesh.LoadedMeshInfo().sourceBounds;
        radius = static_cast<float>(bounds.sphereRadius * CapsuleRadiusShare);
        halfHeight = static_cast<float>(bounds.boxExtent.z);
        center = bounds.origin.z;
    } else if (!mesh.GetStaticMesh().asset.IsNull()) {
        // 읽는 중이다.
        return;
    }

    const auto fitted = GetWorld().With<CapsuleComponent>(
        capsule.Handle(), [&](CapsuleComponent& shape) noexcept -> Result<void> {
            if (auto sized = shape.SetCapsuleSize(radius, halfHeight); !sized) {
                return sized;
            }

            const Vec3d place(0.0, 0.0, center);
            return shape.RelativeTransform().translation == place
                       ? Result<void>::Success()
                       : shape.SetRelativeLocation(place);
        });
    if (!fitted && !capsule.Handle().IsNull()) {
        Log::Warning(foliage::LogFoliage,
                     "The capsule of interactive foliage was not fitted to its mesh: {Error}",
                     ErrorCodeName(fitted.Error()));
    }
}

Result<void> InteractiveFoliageActor::OnAwake() noexcept {
    if (auto awakened = StaticMeshActor::OnAwake(); !awakened) {
        return awakened;
    }

    // 채널의 응답은 World의 충돌 표가 있어야 바꿀 수 있어 선언 컴포넌트의 기본값으로 둘 수 없다.
    return capsule.Handle().IsNull()
               ? Result<void>::Success()
               : GetWorld().With<CapsuleComponent>(capsule.Handle(), &FeelOnlyMovers);
}

void InteractiveFoliageActor::OnStart() noexcept {
    StaticMeshActor::OnStart();
    if (GetWorld().IsDedicatedServer()) {
        (void)SetAwake(false);
    }
}

void InteractiveFoliageActor::OnBeginOverlap(ObjectHandle otherActor) noexcept {
    StaticMeshActor::OnBeginOverlap(otherActor);
    if (!GetWorld().IsDedicatedServer()) {
        (void)SetAwake(true);
    }
}

void InteractiveFoliageActor::OnTick(const TickContext& context) noexcept {
    StaticMeshActor::OnTick(context);
    Vec2d force;
    const bool isTouched = GatherTouches(force);
    spring_.Advance(springSettings, force, context.deltaSeconds);
    // 겹친 것이 있으면 아직 힘이 없어도 깨어 있는다. 겹침이 시작할 때만 깨우기 때문이다.
    if (!isTouched && spring_.IsResting()) {
        spring_.Rest();
        (void)SetAwake(false);
    }

    WriteBend();
}

bool InteractiveFoliageActor::GatherTouches(Vec2d& force) noexcept {
    World& world = GetWorld();
    FoliageCylinder plant;
    Array<ObjectHandle> parts(FoliageAllocator());
    (void)world.With<CapsuleComponent>(
        capsule.Handle(), [&plant, &parts](const CapsuleComponent& shape) noexcept {
            // 충돌 형상과 같은 규칙이다. 뒤집은 배율에서도 반지름은 양수다.
            const Vec3d scale = shape.WorldScale3D();
            plant.center = shape.Bounds().origin;
            plant.radius = static_cast<double>(shape.UnscaledCapsuleRadius()) *
                           math::Max(math::Abs(scale.x), math::Abs(scale.y));
            plant.halfHeight = shape.Bounds().boxExtent.z;
            (void)parts.TryAppend(shape.OverlappingComponents());
        });
    Array<Contact> contacts(FoliageAllocator());
    for (const ObjectHandle& part : parts) {
        ObjectHandle actor;
        if (!world.With<PrimitiveComponent>(
                part,
                [&actor](const PrimitiveComponent& value) noexcept { actor = value.GetOwner(); })) {
            continue;
        }

        bool isKnown = false;
        for (const Contact& contact : contacts) {
            isKnown = isKnown || contact.actor == actor;
        }

        FoliageCylinder toucher;
        Vec2d velocity;
        if (isKnown || !FindToucherCylinder(world, actor, toucher, velocity)) {
            continue;
        }

        // 겹침은 액터의 어느 컴포넌트든 시작한다. 몸이 닿아야 민다.
        const Vec3d between = toucher.center - plant.center;
        const Vec2d offset = HorizontalPart(between);
        toucher.radius = math::Abs(toucher.radius);
        if (offset.Length() >= plant.radius + toucher.radius ||
            math::Abs(between.z) >= plant.halfHeight + math::Abs(toucher.halfHeight)) {
            continue;
        }

        Contact contact{actor, FoliageSpring::TouchDirection(offset, velocity)};
        for (const Contact& before : contacts_) {
            if (before.actor == actor) {
                contact.direction = before.direction;
            }
        }

        force += FoliageSpring::TouchForce(springSettings, contact.direction, plant.radius, offset,
                                           toucher.radius);
        (void)contacts.TryPushBack(contact);
    }

    contacts_ = Move(contacts);
    return !parts.IsEmpty();
}

Result<void> InteractiveFoliageActor::SetAwake(bool awake) noexcept {
    if (awake == isAwake_) {
        return Result<void>::Success();
    }

    auto changed = SetTickEnabled(awake);
    if (changed) {
        isAwake_ = awake;
    }

    return changed;
}

void InteractiveFoliageActor::WriteBend() noexcept {
    const Vec4 bend = spring_.Bend();
    if (bend == writtenBend_) {
        return;
    }

    const float values[] = {bend.x, bend.y, bend.z, bend.w};
    const usize index =
        static_cast<usize>(math::Clamp(customPrimitiveDataIndex, 0, MaxBendDataIndex));
    const auto written = GetWorld().With<PrimitiveComponent>(
        StaticMeshComponentHandle(), [&values, index](PrimitiveComponent& mesh) noexcept {
            return mesh.SetCustomPrimitiveData(index, Span<const float>(values));
        });
    if (written) {
        writtenBend_ = bend;
    }
}

} // namespace rocks
