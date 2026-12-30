#include <Abilities/TargetReticle.h>
#include <Base/InitializerList.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks {

TargetReticle::TargetReticle(Allocator& allocator) noexcept : Actor(allocator) {
}

TargetReticle::~TargetReticle() noexcept {
}

void TargetReticle::OnAimChanged() noexcept {
    ReceiveAimChanged();
}

void TargetReticle::ReceiveAimChanged() noexcept {
}

void TargetReticle::Place(const Vec3d& location, const Vec3d& source, ObjectHandle target,
                          bool canChoose) noexcept {
    World& world = GetWorld();
    Vec3d at = location;
    if (snapToActor) {
        const auto place = world.With<Actor>(
            target, [](const Actor& actor) noexcept { return actor.ActorLocation(); });
        at = place ? place.Value() : location;
    }

    (void)world.With<SceneComponent>(RootComponent(), [&](SceneComponent& root) noexcept {
        Quatd rotation = root.WorldQuaternion();
        if (facing != TargetReticleFacing::World) {
            Vec3d way = source - at;
            if (facing == TargetReticleFacing::SourceLevel) {
                way.z = 0.0;
            }

            if (const auto direction = way.TryNormalize()) {
                rotation = Rotator<double>::FromDirection(direction.Value()).ToQuaternion();
            }
        }

        return root.SetWorldLocationAndRotation(at, rotation);
    });
    if (placed_ && target_ == target && canChoose_ == canChoose) {
        return;
    }

    placed_ = true;
    target_ = target;
    canChoose_ = canChoose;
    OnAimChanged();
}

} // namespace rocks
