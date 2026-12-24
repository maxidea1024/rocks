#include <Abilities/AbilityEventData.h>
#include <Core/Move.h>

namespace rocks {

namespace {

Result<void> CopyTags(const Optional<tags::TagIdSet>& source, Optional<tags::TagIdSet>& out,
                      Allocator& allocator) noexcept {
    if (!source.HasValue()) {
        return Result<void>::Success();
    }

    return out.Emplace(source.Value().Dictionary(), allocator).TryCopyFrom(source.Value());
}

} // namespace

Result<AbilityEventData> AbilityEventData::TryClone(Allocator& allocator) const noexcept {
    using Cloned = Result<AbilityEventData>;
    auto copied = context.TryClone(allocator);
    if (!copied) {
        return Cloned::Failure(copied.Error());
    }

    AbilityEventData copy;
    copy.tag = tag;
    copy.magnitude = magnitude;
    copy.instigator = instigator;
    copy.target = target;
    copy.object = object;
    copy.object2 = object2;
    copy.context = Move(copied.Value());
    if (auto done = CopyTags(instigatorTags, copy.instigatorTags, allocator); !done) {
        return Cloned::Failure(done.Error());
    }

    if (auto done = CopyTags(targetTags, copy.targetTags, allocator); !done) {
        return Cloned::Failure(done.Error());
    }

    if (targetData.HasValue()) {
        auto targets = targetData.Value().TryClone();
        if (!targets) {
            return Cloned::Failure(targets.Error());
        }

        copy.targetData = Move(targets.Value());
    }

    return Cloned::Success(Move(copy));
}

} // namespace rocks
