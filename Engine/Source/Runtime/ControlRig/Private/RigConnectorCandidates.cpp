#include <ControlRig/RigConnectorCandidates.h>
#include <Core/Assert.h>

namespace rocks {

RigConnectorCandidates::RigConnectorCandidates(Allocator& allocator) noexcept
    : candidates_(allocator), defaults_(allocator) {
}

void RigConnectorCandidates::Begin(Name connector) noexcept {
    connector_ = connector;
    candidates_.Clear();
    defaults_.Clear();
    remainingCount_ = 0;
}

Result<void> RigConnectorCandidates::Add(uint32 element) noexcept {
    ROCKS_ASSERT(candidates_.IsEmpty() || candidates_[candidates_.Size() - 1].element < element);
    Candidate candidate;
    candidate.element = element;
    if (auto added = candidates_.TryPushBack(candidate); !added) {
        return added;
    }

    ++remainingCount_;
    return Result<void>::Success();
}

RigConnectorCandidates::Candidate* RigConnectorCandidates::FindRemaining(uint32 element) noexcept {
    usize first = 0;
    usize end = candidates_.Size();
    while (first < end) {
        const usize middle = first + (end - first) / 2;
        if (candidates_[middle].element < element) {
            first = middle + 1;
        } else {
            end = middle;
        }
    }

    const bool isFound = first < candidates_.Size() && candidates_[first].element == element &&
                         !candidates_[first].isDiscarded;
    return isFound ? &candidates_[first] : nullptr;
}

bool RigConnectorCandidates::Discard(uint32 element, Name message) noexcept {
    Candidate* const found = FindRemaining(element);
    if (found == nullptr) {
        return false;
    }

    if (found->isDefault) {
        found->isDefault = false;
        for (usize index = 0; index < defaults_.Size(); ++index) {
            if (defaults_[index] == element) {
                // 줄이는 것은 실패하지 않는다.
                (void)defaults_.TryRemoveAt(index);
                break;
            }
        }
    }

    found->isDiscarded = true;
    found->message = message;
    --remainingCount_;
    return true;
}

void RigConnectorCandidates::ClearDefaults() noexcept {
    for (const uint32 element : defaults_) {
        FindRemaining(element)->isDefault = false;
    }

    defaults_.Clear();
}

Result<void> RigConnectorCandidates::AddDefault(uint32 element) noexcept {
    Candidate* const found = FindRemaining(element);
    if (found == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (found->isDefault) {
        return Result<void>::Success();
    }

    if (auto added = defaults_.TryPushBack(uint32(element)); !added) {
        return added;
    }

    found->isDefault = true;
    return Result<void>::Success();
}

} // namespace rocks
