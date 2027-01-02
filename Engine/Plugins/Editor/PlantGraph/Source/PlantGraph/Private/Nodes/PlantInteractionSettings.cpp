#include <Core/Move.h>
#include <PlantGraph/Nodes/PlantInteractionSettings.h>

// Object Interaction 노드 설정의 복사와 검사다(Docs/Design/Foliage 16.9절).
namespace rocks::plant {

Result<void> PlantColliderSettings::TryCopyFrom(const PlantColliderSettings& other) noexcept {
    if (auto copied = mesh.TryAssign(other.mesh); !copied) {
        return copied;
    }

    placement = other.placement;
    mode = other.mode;
    smoothness = other.smoothness;
    smoothnessStrength = other.smoothnessStrength;
    return Result<void>::Success();
}

Result<void> PlantColliderSettings::Validate(const PlantColliderSettings& settings) noexcept {
    constexpr int32 MaxSmoothness = 1000;
    const float strength = settings.smoothnessStrength;
    const bool isValid = settings.placement.IsValid() &&
                         settings.placement.TryInverseTransformPoint(Vec3d()).IsOk() &&
                         settings.smoothness >= 0 && settings.smoothness <= MaxSmoothness &&
                         strength >= 0.0f && strength <= 1.0f;
    return isValid ? settings.mesh.Validate() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> PlantInteractionSettings::TryCopyFrom(const PlantInteractionSettings& other) noexcept {
    Allocator& allocator = colliders.GetAllocator();
    Array<PlantColliderSettings> copies(allocator);
    for (const PlantColliderSettings& collider : other.colliders) {
        PlantColliderSettings copy(allocator);
        if (auto copied = copy.TryCopyFrom(collider); !copied) {
            return copied;
        }

        if (auto added = copies.TryPushBack(Move(copy)); !added) {
            return added;
        }
    }

    colliders = Move(copies);
    return Result<void>::Success();
}

Result<void> PlantInteractionSettings::Validate(const PlantInteractionSettings& settings) noexcept {
    for (const PlantColliderSettings& collider : settings.colliders) {
        if (auto valid = PlantColliderSettings::Validate(collider); !valid) {
            return valid;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::plant
