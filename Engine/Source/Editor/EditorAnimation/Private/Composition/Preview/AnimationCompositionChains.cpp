#include "AnimationCompositionChains.h"

#include <Core/Move.h>

namespace rocks::editor {

Result<void> AnimationCompositionChains::Build(
    Span<const AnimationCompositionTimelineSection> sections) noexcept {
    Allocator& allocator = sections_.GetAllocator();
    Array<uint32> found(allocator);
    Array<Chain> chains(allocator);
    // 섹션마다 마지막으로 든 사슬의 번호에 1을 더한 것이다. 0이면 아직 없다.
    Array<uint32> seenBy(allocator);
    if (auto sized = seenBy.TryResize(sections.Size()); !sized) {
        return sized;
    }

    const uint32 total = static_cast<uint32>(sections.Size());
    for (uint32 head = 0; head < total; ++head) {
        if (seenBy[head] != 0) {
            continue;
        }

        const uint32 mark = static_cast<uint32>(chains.Size()) + 1;
        Chain chain;
        chain.first = static_cast<uint32>(found.Size());
        uint32 section = head;
        while (section < total && seenBy[section] != mark) {
            seenBy[section] = mark;
            if (auto added = found.TryPushBack(section); !added) {
                return added;
            }

            section = sections[section].next;
        }

        chain.count = static_cast<uint32>(found.Size()) - chain.first;
        chain.loopsTo = section < total ? section : AnimationCompositionNoSection;
        if (auto added = chains.TryPushBack(chain); !added) {
            return added;
        }
    }

    sections_ = Move(found);
    chains_ = Move(chains);
    return Result<void>::Success();
}

Span<const uint32> AnimationCompositionChains::Sections(uint32 chain) const noexcept {
    const Chain& found = chains_[chain];
    return Span<const uint32>(sections_.Data() + found.first, found.count);
}

bool AnimationCompositionChains::Contains(uint32 chain, uint32 section) const noexcept {
    for (const uint32 each : Sections(chain)) {
        if (each == section) {
            return true;
        }
    }

    return false;
}

bool AnimationCompositionChains::IsLooped(uint32 chain, uint32 section) const noexcept {
    const uint32 loopsTo = LoopsTo(chain);
    bool isInside = false;
    for (const uint32 each : Sections(chain)) {
        isInside = isInside || each == loopsTo;
        if (each == section) {
            return isInside;
        }
    }

    return false;
}

uint32 AnimationCompositionChains::FindFirst(uint32 section) const noexcept {
    for (uint32 chain = 0; chain < Count(); ++chain) {
        if (Contains(chain, section)) {
            return chain;
        }
    }

    return NoChain;
}

uint32 AnimationCompositionChains::FindHead(uint32 section) const noexcept {
    for (uint32 chain = 0; chain < Count(); ++chain) {
        if (Sections(chain)[0] == section) {
            return chain;
        }
    }

    return NoChain;
}

} // namespace rocks::editor
