#include <Core/Move.h>
#include <PlantGraph/Nodes/PlantGrowerNodeSettings.h>

// Grower 노드 설정의 복사와 검사다(Docs/Design/Foliage 16.7, 16.8절).
namespace rocks::plant {

Result<void> PlantObstacleSettings::TryCopyFrom(const PlantObstacleSettings& other) noexcept {
    if (auto copied = mesh.TryAssign(other.mesh); !copied) {
        return copied;
    }

    placement = other.placement;
    return Result<void>::Success();
}

Result<void> PlantObstacleSettings::Validate(const PlantObstacleSettings& settings) noexcept {
    if (!settings.placement.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto inside = settings.placement.TryInverseTransformPoint(Vec3d());
    return inside ? settings.mesh.Validate() : Result<void>::Failure(inside.Error());
}

Result<void> PlantGrowerNodeSettings::TryCopyFrom(const PlantGrowerNodeSettings& other) noexcept {
    Allocator& allocator = obstacles.GetAllocator();
    Array<PlantObstacleSettings> copies(allocator);
    for (const PlantObstacleSettings& obstacle : other.obstacles) {
        PlantObstacleSettings copy(allocator);
        if (auto copied = copy.TryCopyFrom(obstacle); !copied) {
            return copied;
        }

        if (auto added = copies.TryPushBack(Move(copy)); !added) {
            return added;
        }
    }

    if (auto copied = grower.TryCopyFrom(other.grower); !copied) {
        return copied;
    }

    if (auto copied = leafMesh.TryAssign(other.leafMesh); !copied) {
        return copied;
    }

    obstacles = Move(copies);
    return Result<void>::Success();
}

Result<void> PlantGrowerNodeSettings::Validate(const PlantGrowerNodeSettings& settings) noexcept {
    for (const PlantObstacleSettings& obstacle : settings.obstacles) {
        if (auto valid = PlantObstacleSettings::Validate(obstacle); !valid) {
            return valid;
        }
    }

    auto valid = settings.leafMesh.Validate();
    return valid ? PlantGrowerSettings::Validate(settings.grower) : Move(valid);
}

} // namespace rocks::plant
