#include "RandomEntryPicker.h"

namespace rocks::animation_nodes {

uint32 RandomEntryPicker::Pick(const PlayRandomSettings& settings, RandomStream& random) noexcept {
    if (!settings.shuffle) {
        return PickByChance(settings.entries, random);
    }

    const uint32 count = static_cast<uint32>(settings.entries.Size());
    if (next_ >= count) {
        Shuffle(count, random);
    }

    last_ = order_[next_++];
    hasLast_ = true;
    return last_;
}

uint32 RandomEntryPicker::PickByChance(Span<const RandomEntrySettings> entries,
                                       RandomStream& random) noexcept {
    double total = 0.0;
    for (const RandomEntrySettings& entry : entries) {
        total += entry.chance;
    }

    const double target = random.NextFloat01() * total;
    double passed = 0.0;
    uint32 picked = 0;
    for (uint32 index = 0; index < entries.Size(); ++index) {
        // 비율이 0인 것은 고르지 않는다.
        if (!(entries[index].chance > 0.0f)) {
            continue;
        }

        picked = index;
        passed += entries[index].chance;
        if (target < passed) {
            break;
        }
    }

    return picked;
}

void RandomEntryPicker::Shuffle(uint32 count, RandomStream& random) noexcept {
    const auto swap = [this](uint32 left, uint32 right) noexcept {
        const uint8 kept = order_[left];
        order_[left] = order_[right];
        order_[right] = kept;
    };
    for (uint32 index = 0; index < count; ++index) {
        order_[index] = static_cast<uint8>(index);
    }

    for (uint32 index = count; index > 1; --index) {
        swap(index - 1, random.NextUInt32Below(index));
    }

    // 앞 순서의 마지막 것이 바로 다시 나오지 않게 한다.
    if (hasLast_ && count > 1 && order_[0] == last_) {
        swap(0, 1 + random.NextUInt32Below(count - 1));
    }

    next_ = 0;
}

} // namespace rocks::animation_nodes
