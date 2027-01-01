#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>
#include <Core/Text/StringBuilder.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/ObjectName.h>
#include <World/Physics/Encroachment.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <World/WorldLog.h>

// 막힌 자리에 만든 Actor를 다룬다(Docs/Design/PhysicsModule 5.7절).
namespace rocks {

Result<void> World::SettleSpawnedActor(ObjectHandle actor, SpawnCollisionMethod method) noexcept {
    const bool chosen = method != SpawnCollisionMethod::Default;
    ObjectHandle root;
    auto read = With<Actor>(actor, [&](const Actor& value) noexcept {
        root = value.RootComponent();
        if (!chosen) {
            method = value.SpawnCollision();
        }
    });
    if (!read) {
        return read;
    }

    // 맵을 채우는 동안은 만드는 차례에 따라 결과가 달라진다. 클래스의 값은 보지 않는다(UE는
    // bActorsInitialized 앞이다).
    if (populating_ && !chosen) {
        return Result<void>::Success();
    }

    if (root.IsNull() || method == SpawnCollisionMethod::Default ||
        method == SpawnCollisionMethod::AlwaysSpawn) {
        return Result<void>::Success();
    }

    Vec3d location;
    Quatd rotation = Quatd::Identity();
    auto placed = With<SceneComponent>(root, [&](const SceneComponent& scene) noexcept {
        location = scene.WorldLocation();
        rotation = scene.WorldQuaternion();
    });
    if (!placed) {
        return placed;
    }

    if (method == SpawnCollisionMethod::FailIfBlocked) {
        const auto blocked = EncroachesBlockingGeometry(*this, actor, location, rotation);
        if (!blocked) {
            return Result<void>::Failure(blocked.Error());
        }

        if (!blocked.Value()) {
            return Result<void>::Success();
        }
    } else {
        const auto spot = FindTeleportSpot(*this, actor, location, rotation);
        if (!spot) {
            return Result<void>::Failure(spot.Error());
        }

        if (spot.Value().HasValue()) {
            const Vec3d target = spot.Value().Value();
            if (target == location) {
                return Result<void>::Success();
            }

            // 찾은 자리는 비어 있으므로 그대로 옮겨진다.
            auto moved = With<Actor>(
                actor, [&](Actor& value) noexcept { return value.TeleportTo(target, rotation); });
            return moved ? Result<void>::Success() : Result<void>::Failure(moved.Error());
        }

        if (method == SpawnCollisionMethod::AdjustOrSpawn) {
            return Result<void>::Success();
        }
    }

    StringBuilder<> name(allocator_);
    AppendObjectName(*this, actor, name);
    LogContextScope context("World", Name());
    Log::Warning(LogWorld,
                 "{Actor} was not spawned because ({X}, {Y}, {Z}) is blocked by other collision "
                 "({Code})",
                 name.View(), location.x, location.y, location.z, DiagSpawnBlocked);
    return Result<void>::Failure(ErrorCode::NotFound);
}

} // namespace rocks
