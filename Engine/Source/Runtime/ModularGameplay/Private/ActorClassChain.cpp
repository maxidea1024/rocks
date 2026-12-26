#include "ActorClassChain.h"

#include <Object/NativeClass.h>
#include <Object/TypeRegistry.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>

namespace rocks::detail {

TypeId ActorClassChain::Level(usize index) const noexcept {
    return index < classes.Size() ? classes[index] : ObjectTypeIdOf<Actor>();
}

bool ActorClassChain::Matches(TypeId receiverClass) const noexcept {
    return receiverClass == ObjectTypeIdOf<Actor>() || classes.Contains(receiverClass);
}

Result<SharedPtr<ActorClassChain>> ReadActorClassChain(TypeRegistry& types, Allocator& allocator,
                                                       TypeId actorClass) noexcept {
    using Output = Result<SharedPtr<ActorClassChain>>;
    auto made = SharedPtr<ActorClassChain>::TryMake(allocator, allocator);
    if (!made) {
        return made;
    }

    const TypeId root = ObjectTypeIdOf<Actor>();
    TypeId current = actorClass;
    while (current != TypeId{} && current != root) {
        auto lease = types.Acquire(current);
        if (!lease) {
            return Output::Failure(lease.Error());
        }

        if (auto pushed = made.Value()->classes.TryPushBack(current); !pushed) {
            return Output::Failure(pushed.Error());
        }

        current = lease.Value().Schema().baseType;
    }

    return made;
}

} // namespace rocks::detail
