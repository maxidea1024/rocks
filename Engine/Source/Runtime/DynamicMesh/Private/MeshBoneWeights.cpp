// 정점의 본 가중치를 맞추고 섞는다(Docs/Design/DynamicMesh 5.5.3절).
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <DynamicMesh/MeshBoneWeights.h>

namespace rocks {
namespace {

struct Share {
    uint32 bone = 0;
    double value = 0.0;
};

// 큰 것부터, 같으면 번호가 작은 본부터 MaxCount개를 둔다.
class TopShares {
public:
    void Add(const Share& share) noexcept {
        uint32 at = count_;
        while (at > 0 && Precedes(share, items_[at - 1])) {
            --at;
        }

        if (at == MeshBoneWeights::MaxCount) {
            return;
        }

        count_ += count_ < MeshBoneWeights::MaxCount ? 1 : 0;
        for (uint32 index = count_ - 1; index > at; --index) {
            items_[index] = items_[index - 1];
        }

        items_[at] = share;
    }

    uint32 Count() const noexcept {
        return count_;
    }

    const Share& operator[](uint32 index) const noexcept {
        return items_[index];
    }

private:
    static bool Precedes(const Share& left, const Share& right) noexcept {
        return left.value > right.value || (left.value == right.value && left.bone < right.bone);
    }

    Share items_[MeshBoneWeights::MaxCount];
    uint32 count_ = 0;
};

// at(index)가 주는 몫 count개를 본마다 더해 큰 것을 고른다.
template <typename At>
TopShares Gather(usize count, const At& at) noexcept {
    TopShares top;
    for (usize index = 0; index < count; ++index) {
        Share share = at(index);
        bool seen = !(share.value > 0.0);
        for (usize other = 0; !seen && other < index; ++other) {
            const Share earlier = at(other);
            seen = earlier.bone == share.bone && earlier.value > 0.0;
        }

        if (seen) {
            continue;
        }

        for (usize other = index + 1; other < count; ++other) {
            const Share later = at(other);
            share.value += later.bone == share.bone && later.value > 0.0 ? later.value : 0.0;
        }

        top.Add(share);
    }

    return top;
}

// 합이 Total인 정수로 나눈다. 내림하고 남은 것은 잘린 몫이 큰 본부터 하나씩 준다.
void Quantize(const TopShares& shares, MeshBoneWeight* items) noexcept {
    double total = 0.0;
    for (uint32 index = 0; index < shares.Count(); ++index) {
        total += shares[index].value;
    }

    if (!(total > 0.0) || !math::IsFinite(total)) {
        return;
    }

    uint32 weights[MeshBoneWeights::MaxCount] = {};
    double cut[MeshBoneWeights::MaxCount] = {};
    uint32 left = MeshBoneWeights::Total;
    for (uint32 index = 0; index < shares.Count(); ++index) {
        const double exact = shares[index].value / total * MeshBoneWeights::Total;
        weights[index] = static_cast<uint32>(exact);
        weights[index] = weights[index] < left ? weights[index] : left;
        cut[index] = exact - weights[index];
        left -= weights[index];
    }

    for (; left > 0; --left) {
        uint32 most = 0;
        for (uint32 index = 1; index < shares.Count(); ++index) {
            most = cut[index] > cut[most] ? index : most;
        }

        ++weights[most];
        cut[most] -= 1.0;
    }

    // 반올림으로 차례가 바뀌거나 0이 될 수 있다.
    TopShares ordered;
    for (uint32 index = 0; index < shares.Count(); ++index) {
        if (weights[index] > 0) {
            ordered.Add({shares[index].bone, static_cast<double>(weights[index])});
        }
    }

    for (uint32 index = 0; index < ordered.Count(); ++index) {
        items[index] = {static_cast<uint16>(ordered[index].bone),
                        static_cast<uint16>(ordered[index].value)};
    }
}

} // namespace

MeshBoneWeights MeshBoneWeights::From(Span<const MeshBoneWeight> items) noexcept {
    MeshBoneWeights result;
    Quantize(Gather(items.Size(),
                    [&](usize index) noexcept {
                        return Share{items[index].bone, static_cast<double>(items[index].weight)};
                    }),
             result.items_);
    return result;
}

MeshBoneWeights MeshBoneWeights::Blend(Span<const MeshBoneWeights> sets,
                                       Span<const double> factors) noexcept {
    ROCKS_ASSERT(sets.Size() == factors.Size());
    // 섞을 것이 하나면 반올림을 거치지 않는다.
    const MeshBoneWeights* only = nullptr;
    uint32 used = 0;
    for (usize set = 0; set < sets.Size(); ++set) {
        if (factors[set] > 0.0 && !sets[set].IsEmpty()) {
            only = &sets[set];
            ++used;
        }
    }

    if (used < 2) {
        return only != nullptr ? *only : MeshBoneWeights();
    }

    MeshBoneWeights result;
    Quantize(Gather(sets.Size() * MaxCount,
                    [&](usize index) noexcept {
                        const MeshBoneWeight& item =
                            sets[index / MaxCount].items_[index % MaxCount];
                        return Share{item.bone, item.weight * factors[index / MaxCount]};
                    }),
             result.items_);
    return result;
}

uint32 MeshBoneWeights::Count() const noexcept {
    uint32 count = 0;
    while (count < MaxCount && items_[count].weight != 0) {
        ++count;
    }

    return count;
}

uint32 MeshBoneWeights::WeightOf(uint32 bone) const noexcept {
    for (const MeshBoneWeight& item : items_) {
        if (item.weight != 0 && item.bone == bone) {
            return item.weight;
        }
    }

    return 0;
}

} // namespace rocks
