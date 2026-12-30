#include <NetGame/NetTransform.generated.h>
#include <NetGame/NetTransform.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>

namespace rocks::net {

NetTransform::NetTransform(Allocator& allocator) noexcept : finalPlace(allocator) {
}

NetTransform::~NetTransform() noexcept = default;

void NetTransform::SetPlacement(const NetPlacement& next) noexcept {
    if (!(placement == next)) {
        placement = next;
        ROCKS_NET_DIRTY(placement);
    }
}

void NetTransform::SetVelocity(const Vec3d& next) noexcept {
    if (velocity != next) {
        velocity = next;
        ROCKS_NET_DIRTY(velocity);
    }
}

Result<void> NetTransform::SetFinalPlace(const NetFinalPlace& place) noexcept {
    if (finalPlace.IsEmpty()) {
        if (auto added = finalPlace.TryPushBack(place); !added) {
            return added;
        }
    } else {
        finalPlace[0] = place;
    }

    ROCKS_NET_DIRTY(finalPlace);
    return Result<void>::Success();
}

} // namespace rocks::net
