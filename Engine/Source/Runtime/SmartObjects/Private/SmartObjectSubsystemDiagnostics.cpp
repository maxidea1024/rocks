#include "SmartObjectWorldState.h"

#include <Core/Algorithms.h>
#include <SmartObjects/SmartObjectSubsystem.h>
#include <SmartObjects/SmartObjectsTags.h>
#include <Tags/TagDictionary.h>

// 편집기와 디버거가 읽는 값이다(Docs/Design/GameplayDebugger 4.4절).
namespace rocks {

Result<void> SmartObjectSubsystem::AppendObjects(Array<SmartObjectHandle>& out) const noexcept {
    if (!state_) {
        return Result<void>::Success();
    }

    const usize first = out.Size();
    if (auto reserved = out.TryEnsureCapacity(first + state_->objects.Size()); !reserved) {
        return reserved;
    }

    for (auto item = state_->objects.begin(); item != state_->objects.end(); ++item) {
        if (!(*item).destroying) {
            // 자리를 잡아 두었다.
            (void)out.TryPushBack(ToSmartObjectHandle(item.Handle()));
        }
    }

    const Span<SmartObjectHandle> added(out.Data() + first, out.Size() - first);
    algo::Sort(added, [this](SmartObjectHandle left, SmartObjectHandle right) noexcept {
        return FindAny(left)->serial < FindAny(right)->serial;
    });
    return Result<void>::Success();
}

Result<void> SmartObjectSubsystem::AppendDisabledReasons(SmartObjectHandle object,
                                                         Array<tags::Tag>& out) const noexcept {
    const SmartObjectRuntime* const found = FindAny(object);
    if (found == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (auto reserved = out.TryEnsureCapacity(out.Size() + state_->reasonCount); !reserved) {
        return reserved;
    }

    const tags::TagDictionary& dictionary = *state_->dictionary;
    for (uint32 bit = 0; bit < state_->reasonCount; ++bit) {
        if ((found->disabledReasons & (1u << bit)) == 0) {
            continue;
        }

        tags::Tag reason = state_->reasons[bit];
        if (bit == SmartObjectGameplayReasonBit &&
            dictionary.Contains(SmartObjectGameplayReason.Id())) {
            reason.id = dictionary.IdOf(SmartObjectGameplayReason.Id());
        }

        (void)out.TryPushBack(reason);
    }

    return Result<void>::Success();
}

usize SmartObjectSubsystem::CollectionEntryCount() const noexcept {
    usize count = 0;
    if (state_) {
        for (const SmartObjectRuntime& object : state_->objects) {
            count += object.destroying || object.collection.IsNull() ? 0 : 1;
        }
    }

    return count;
}

usize SmartObjectSubsystem::RegisteredComponentCount() const noexcept {
    usize count = 0;
    if (state_) {
        for (const SmartObjectRuntime& object : state_->objects) {
            count += object.destroying || object.component.IsNull() ? 0 : 1;
        }
    }

    return count;
}

const tags::TagIdSet* SmartObjectSubsystem::ObjectTags(SmartObjectHandle object) const noexcept {
    const SmartObjectRuntime* const found = FindAny(object);
    return found != nullptr ? &found->tags : nullptr;
}

} // namespace rocks
