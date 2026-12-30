#include <Collision/BodyCollisionDefaults.h>
#include <Core/Move.h>

namespace rocks {

StringView EffectiveProfileName(const BodyCollisionDefaults& defaults) noexcept {
    return defaults.profileName.IsEmpty() ? StringView(DefaultBodyCollisionProfileName)
                                          : defaults.profileName.View();
}

Result<void> CopyBodyCollisionDefaults(const BodyCollisionDefaults& source,
                                       BodyCollisionDefaults& target) noexcept {
    Allocator& allocator = target.customResponses.GetAllocator();
    String name(target.profileName.GetAllocator());
    if (auto assigned = name.TryAssign(source.profileName.View()); !assigned) {
        return assigned;
    }

    Array<ChannelResponse> responses(allocator);
    if (auto reserved = responses.TryReserve(source.customResponses.Size()); !reserved) {
        return reserved;
    }

    for (const ChannelResponse& response : source.customResponses.View()) {
        ChannelResponse copy(allocator);
        if (auto assigned = copy.channel.TryAssign(response.channel.View()); !assigned) {
            return assigned;
        }

        copy.response = response.response;
        // 용량을 앞에서 잡았으므로 실패하지 않는다.
        (void)responses.TryPushBack(Move(copy));
    }

    target.profileName = Move(name);
    target.collisionEnabled = source.collisionEnabled;
    target.objectType = source.objectType;
    target.customResponses = Move(responses);
    return Result<void>::Success();
}

} // namespace rocks
