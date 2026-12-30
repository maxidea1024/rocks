#include "ProceduralMeshCopy.h"

#include <World/Primitives/PrimitiveComponent.h>

namespace rocks::detail {

Result<void> CollisionCopy::Read(const PrimitiveComponent& from) noexcept {
    auto resolved = from.ResolveOwnCollision();
    if (!resolved) {
        return Result<void>::Failure(resolved.Error());
    }

    values_ = resolved.Value();
    // 표의 이름을 가리키는 view다. 이름은 profile_에 옮긴다.
    values_.profileName = {};
    return profile_.TryAssign(from.CollisionProfileName());
}

Result<void> CollisionCopy::Write(PrimitiveComponent& to) const noexcept {
    if (profile_.View() != CustomCollisionProfileName) {
        if (auto set = to.SetCollisionProfileName(profile_.View()); !set) {
            return set;
        }
    }

    auto resolved = to.ResolveOwnCollision();
    if (!resolved) {
        return Result<void>::Failure(resolved.Error());
    }

    // 아래 setter는 이름을 Custom으로 바꾸므로 값이 다를 때만 부른다.
    const ResolvedCollision current = resolved.Value();
    if (current.objectType != values_.objectType) {
        if (auto set = to.SetCollisionObjectType(values_.objectType); !set) {
            return set;
        }
    }
    if (current.collisionEnabled != values_.collisionEnabled) {
        if (auto set = to.SetCollisionEnabled(values_.collisionEnabled); !set) {
            return set;
        }
    }

    for (uint32 index = 0; index < CollisionChannelCount; ++index) {
        const auto channel = static_cast<CollisionChannel>(index);
        const CollisionResponse response = values_.responses.Get(channel);
        if (current.responses.Get(channel) == response) {
            continue;
        }
        if (auto set = to.SetCollisionResponseToChannel(channel, response); !set) {
            return set;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::detail
