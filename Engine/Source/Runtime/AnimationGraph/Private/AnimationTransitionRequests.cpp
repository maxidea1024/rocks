#include "AnimationTransitionRequests.h"

#include <AnimationGraph/AnimationTransitionRequestOptions.h>
#include <AnimationGraph/Nodes/AnimationStateMachineProperties.h>
#include <Core/Assert.h>

namespace rocks {

namespace animation_transition_requests {

constexpr uint32 BitsPerWord = 64;

// 읽은 요청의 묶음이 uint64 하나다.
static_assert(AnimationMaxTransitionRequests <= BitsPerWord);

constexpr uint64 Bit(uint32 index) noexcept {
    return uint64(1) << (index % BitsPerWord);
}

} // namespace animation_transition_requests

Result<void> AnimationTransitionRequests::Create(uint32 capacity, uint32 transitionCount) noexcept {
    ROCKS_ASSERT(capacity <= AnimationMaxTransitionRequests);
    constexpr uint32 BitsPerWord = animation_transition_requests::BitsPerWord;
    capacity_ = capacity;
    words_ = (transitionCount + BitsPerWord - 1) / BitsPerWord;
    if (auto reserved = requests_.TryReserve(capacity_); !reserved) {
        return reserved;
    }

    return usedBy_.TryResize(usize(capacity_) * words_);
}

void AnimationTransitionRequests::Clear() noexcept {
    requests_.Clear();
    asked_ = 0;
    dropped_ = false;
    restarted_ = false;
}

void AnimationTransitionRequests::BeginUpdate(double worldSeconds, bool keepsRequests) noexcept {
    if (restarted_ && !keepsRequests) {
        Clear();
    }

    restarted_ = false;
    RemoveExpired(worldSeconds);
}

template <typename Predicate>
void AnimationTransitionRequests::RemoveWhere(const Predicate& removes) noexcept {
    uint32 kept = 0;
    const uint32 count = static_cast<uint32>(requests_.Size());
    for (uint32 index = 0; index < count; ++index) {
        if (removes(index)) {
            continue;
        }

        if (kept != index) {
            requests_[kept] = requests_[index];
            for (uint32 word = 0; word < words_; ++word) {
                usedBy_[usize(kept) * words_ + word] = usedBy_[usize(index) * words_ + word];
            }
        }

        ++kept;
    }

    while (requests_.Size() > kept) {
        (void)requests_.TryPopBack();
    }
}

void AnimationTransitionRequests::Add(Name name, const AnimationTransitionRequestOptions& options,
                                      double worldSeconds) noexcept {
    if (capacity_ == 0) {
        return;
    }

    // 가장 새것이 먼저 끝났을 수 있으므로 남은 것을 먼저 찾는다. 끝났지만 아직 지우지 않은 것
    // 때문에 새 요청을 버리지 않는다.
    const uint32 count = static_cast<uint32>(requests_.Size());
    uint32 newest = FindNewest(name, worldSeconds, true);
    if (options.overwrite == AnimationTransitionOverwrite::Ignore && newest != count) {
        return;
    }

    if (options.overwrite == AnimationTransitionOverwrite::Overwrite) {
        newest = newest != count ? newest : FindNewest(name, worldSeconds, false);
        RemoveWhere([newest](uint32 index) noexcept { return index == newest; });
    }

    if (requests_.Size() == capacity_) {
        RemoveExpired(worldSeconds);
    }

    if (requests_.Size() == capacity_) {
        RemoveWhere([](uint32 index) noexcept { return index == 0; });
        dropped_ = true;
    }

    Request request;
    request.name = name;
    request.expires = worldSeconds + static_cast<double>(options.lifetime);
    request.queue = options.queue;
    const usize added = requests_.Size();
    // Create가 자리를 잡아 실패하지 않는다.
    (void)requests_.TryPushBack(request);
    for (uint32 word = 0; word < words_; ++word) {
        usedBy_[added * words_ + word] = 0;
    }
}

void AnimationTransitionRequests::Remove(Name name) noexcept {
    RemoveWhere([this, name](uint32 index) noexcept {
        return name.IsNone() || requests_[index].name == name;
    });
}

void AnimationTransitionRequests::RemoveExpired(double worldSeconds) noexcept {
    RemoveWhere([this, worldSeconds](uint32 index) noexcept {
        return requests_[index].expires <= worldSeconds;
    });
}

uint32 AnimationTransitionRequests::FindNewest(Name name, double worldSeconds,
                                               bool onlyLive) const noexcept {
    const uint32 count = static_cast<uint32>(requests_.Size());
    for (uint32 index = count; index-- > 0;) {
        const Request& request = requests_[index];
        if (request.name == name && (!onlyLive || request.expires > worldSeconds)) {
            return index;
        }
    }

    return count;
}

// --- 조건 ---

bool AnimationTransitionRequests::IsUsedBy(uint32 request, uint32 transition) const noexcept {
    constexpr uint32 BitsPerWord = animation_transition_requests::BitsPerWord;
    return (usedBy_[usize(request) * words_ + transition / BitsPerWord] &
            animation_transition_requests::Bit(transition)) != 0;
}

bool AnimationTransitionRequests::Ask(Name name) noexcept {
    for (uint32 index = static_cast<uint32>(requests_.Size()); index-- > 0;) {
        if (requests_[index].name == name && !IsUsedBy(index, transition_)) {
            asked_ |= animation_transition_requests::Bit(index);
            return true;
        }
    }

    return false;
}

void AnimationTransitionRequests::Use(uint64 asked, uint32 transition) noexcept {
    constexpr uint32 BitsPerWord = animation_transition_requests::BitsPerWord;
    for (uint32 index = 0; index < requests_.Size(); ++index) {
        if ((asked & animation_transition_requests::Bit(index)) == 0) {
            continue;
        }

        requests_[index].used = true;
        usedBy_[usize(index) * words_ + transition / BitsPerWord] |=
            animation_transition_requests::Bit(transition);
    }
}

void AnimationTransitionRequests::RemoveUsed() noexcept {
    RemoveWhere([this](uint32 index) noexcept {
        const Request& request = requests_[index];
        return request.used && request.queue == AnimationTransitionQueue::Shared;
    });
}

} // namespace rocks
