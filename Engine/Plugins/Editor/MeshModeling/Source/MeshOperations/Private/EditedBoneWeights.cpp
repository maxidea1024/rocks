#include <Core/Math/MathUtility.h>
#include <MeshOperations/EditedBoneWeights.h>

namespace rocks {

EditedBoneWeights EditedBoneWeights::From(const MeshBoneWeights& weights) noexcept {
    EditedBoneWeights made;
    for (const MeshBoneWeight& item : weights.Items()) {
        made.items_[made.count_++] = {item.bone, static_cast<float>(item.weight) /
                                                     static_cast<float>(MeshBoneWeights::Total)};
    }

    if (made.count_ == 0) {
        made.items_[made.count_++] = {0, 1.0f};
    }

    return made;
}

EditedBoneWeights EditedBoneWeights::FromItems(Span<const EditedBoneWeight> items) noexcept {
    EditedBoneWeights made;
    for (const EditedBoneWeight& item : items) {
        if (made.count_ < MaxCount) {
            made.items_[made.count_++] = item;
            continue;
        }

        uint32 smallest = 0;
        for (uint32 index = 1; index < MaxCount; ++index) {
            if (made.items_[index].weight < made.items_[smallest].weight) {
                smallest = index;
            }
        }

        if (item.weight > made.items_[smallest].weight) {
            made.items_[smallest] = item;
        }
    }

    float total = 0.0f;
    for (const EditedBoneWeight& item : made.Items()) {
        total += item.weight;
    }

    if (!(total > 0.0f)) {
        return From({});
    }

    for (uint32 index = 0; index < made.count_; ++index) {
        made.items_[index].weight /= total;
    }

    return made;
}

MeshBoneWeights EditedBoneWeights::ToMesh() const noexcept {
    MeshBoneWeight quantized[MaxCount];
    for (uint32 index = 0; index < count_; ++index) {
        quantized[index] = {static_cast<uint16>(items_[index].bone),
                            static_cast<uint16>(math::Clamp(items_[index].weight, 0.0f, 1.0f) *
                                                    static_cast<float>(MeshBoneWeights::Total) +
                                                0.5f)};
    }

    return MeshBoneWeights::From(Span<const MeshBoneWeight>(quantized, count_));
}

float EditedBoneWeights::WeightOf(uint32 bone) const noexcept {
    for (const EditedBoneWeight& item : Items()) {
        if (item.bone == bone) {
            return item.weight;
        }
    }

    return 0.0f;
}

uint32 EditedBoneWeights::SlotOf(uint32 bone, uint32 kept) noexcept {
    for (uint32 index = 0; index < count_; ++index) {
        if (items_[index].bone == bone) {
            return index;
        }
    }

    uint32 slot = count_;
    if (count_ < MaxCount) {
        ++count_;
    } else {
        slot = items_[0].bone == kept ? 1 : 0;
        for (uint32 index = 0; index < count_; ++index) {
            if (items_[index].bone != kept && items_[index].weight < items_[slot].weight) {
                slot = index;
            }
        }
    }

    items_[slot] = {bone, 0.0f};
    return slot;
}

void EditedBoneWeights::SetWeight(uint32 bone, float value, uint32 remainder) noexcept {
    value = math::Clamp(value, 0.0f, 1.0f);
    const uint32 slot = SlotOf(bone, bone);
    float others = 0.0f;
    for (uint32 index = 0; index < count_; ++index) {
        others += index == slot ? 0.0f : items_[index].weight;
    }

    if (count_ == 1 && value < 1.0f) {
        if (remainder == bone) {
            value = 1.0f;
        } else {
            (void)SlotOf(remainder, bone);
        }
    }

    const float rest = 1.0f - value;
    const float even = count_ > 1 ? rest / static_cast<float>(count_ - 1) : 0.0f;
    for (uint32 index = 0; index < count_; ++index) {
        if (index != slot) {
            items_[index].weight =
                others > SmallestTotal ? items_[index].weight * (rest / others) : even;
        }
    }

    items_[slot].weight = value;
}

bool operator==(const EditedBoneWeights& left, const EditedBoneWeights& right) noexcept {
    if (left.count_ != right.count_) {
        return false;
    }

    for (uint32 index = 0; index < left.count_; ++index) {
        if (left.items_[index] != right.items_[index]) {
            return false;
        }
    }

    return true;
}

} // namespace rocks
