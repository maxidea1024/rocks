// 가중 alias 표(Docs/Design/Plume/09-DataPorts/09.20.8-Pu8g3SampleTables.ko.md — UE
// FWeightedRandomSampler, WeightedRandomSampler.cpp).
#include <Core/Math/WeightedAliasTable.h>

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

namespace rocks::math {

namespace {

constexpr usize WeightedAliasMaxCount = static_cast<usize>(NumericLimits<int32>::Max());

} // namespace

WeightedAliasTable::WeightedAliasTable(Allocator& allocator) noexcept
    : probabilities_(allocator), aliases_(allocator) {
}

Result<void> WeightedAliasTable::Build(Span<const float> weights) noexcept {
    if (weights.Size() > WeightedAliasMaxCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 1. 합은 index 차례 float 덧셈이다(UE GetWeights 구현들과 같은 차례).
    float total = 0.0f;
    for (const float weight : weights) {
        if (!IsFinite(weight) || weight < 0.0f) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        total += weight;
    }

    // 유한한 가중치도 합이 넘칠 수 있다(UE는 scale 0으로 균등이 된다 — 조용한 대체라 거절).
    if (!IsFinite(total)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize count = weights.Size();
    Allocator& allocator = probabilities_.GetAllocator();
    Array<float> scaled(allocator);
    Array<float> probabilities(allocator);
    Array<int32> aliases(allocator);
    // 두 스택은 원소 수만큼 미리 잡고 top으로 쌓는다(UE Small·Large).
    Array<int32> small(allocator);
    Array<int32> large(allocator);
    if (auto made = scaled.TryAppend(weights); !made) {
        return made;
    }

    for (Array<int32>* stack : {&small, &large}) {
        if (auto made = stack->TryResize(count); !made) {
            return made;
        }
    }

    if (auto made = probabilities.TryResize(count); !made) {
        return made;
    }

    if (auto made = aliases.TryResize(count); !made) {
        return made;
    }

    // 2. 가중치를 평균 1로 맞추고 끝에서부터 1 미만은 Small, 아니면 Large에 쌓는다.
    usize smallTop = 0;
    usize largeTop = 0;
    // 합이 subnormal이면 count / total이 float에서 무한이 되어 UE 식은 무한·NaN을 쌓는다(UE 결함).
    // 그때만 double로 나눈다 — 각 값은 count 이하라 float로 돌아와도 유한하고, 보통 합의 bit는
    // UE와 같다.
    const float scale = total != 0.0f ? static_cast<float>(count) / total : 0.0f;
    const bool wideScale = !IsFinite(scale);
    for (usize index = count; index-- > 0;) {
        if (wideScale) {
            scaled[index] =
                static_cast<float>(static_cast<double>(scaled[index]) * static_cast<double>(count) /
                                   static_cast<double>(total));
        } else {
            scaled[index] *= scale;
        }

        if (scaled[index] < 1.0f) {
            small[smallTop++] = static_cast<int32>(index);
        } else {
            large[largeTop++] = static_cast<int32>(index);
        }
    }

    // 3. Small 칸 하나를 Large 원소로 채우고 Large에서 그만큼 뺀다.
    while (smallTop > 0 && largeTop > 0) {
        const int32 smallIndex = small[--smallTop];
        const int32 largeIndex = large[--largeTop];
        probabilities[smallIndex] = scaled[smallIndex];
        aliases[smallIndex] = largeIndex;
        scaled[largeIndex] = (scaled[largeIndex] + scaled[smallIndex]) - 1.0f;
        if (scaled[largeIndex] < 1.0f) {
            small[smallTop++] = largeIndex;
        } else {
            large[largeTop++] = largeIndex;
        }
    }

    // 4. 남은 원소는 자기 칸을 다 쓴다(Large는 1, Small은 float 오차로 남은 것).
    for (usize index = 0; index < largeTop; ++index) {
        probabilities[large[index]] = 1.0f;
        aliases[large[index]] = large[index];
    }

    for (usize index = 0; index < smallTop; ++index) {
        probabilities[small[index]] = 1.0f;
        aliases[small[index]] = small[index];
    }

    probabilities_ = Move(probabilities);
    aliases_ = Move(aliases);
    totalWeight_ = total;
    return Result<void>::Success();
}

int32 PickWeightedAlias(Span<const float> probabilities, Span<const int32> aliases, float r0,
                        float r1) noexcept {
    const auto count = static_cast<int32>(probabilities.Size());
    if (count == 0) {
        return -1;
    }

    // UE는 (int32)(r0 × n)을 [0, n − 1]로 자른다. 범위 밖·NaN의 정수 변환은 정의되지 않으므로
    // float 범위에서 먼저 자른다(결과는 범위 안 값에서 UE와 같다).
    const float slot = r0 * static_cast<float>(count);
    int32 index = 0;
    if (slot >= static_cast<float>(count)) {
        index = count - 1;
    } else if (slot > 0.0f) {
        index = Min(static_cast<int32>(slot), count - 1);
    }

    return r1 < probabilities[index] ? index : aliases[index];
}

int32 WeightedAliasTable::Pick(float r0, float r1) const noexcept {
    return PickWeightedAlias(probabilities_.View(), aliases_.View(), r0, r1);
}

Result<void> WeightedAliasTable::Assign(Span<const float> probabilities, Span<const int32> aliases,
                                        float totalWeight) noexcept {
    if (probabilities.Size() != aliases.Size() || aliases.Size() > WeightedAliasMaxCount ||
        !IsFinite(totalWeight) || totalWeight < 0.0f) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    for (const float probability : probabilities) {
        if (!(probability >= 0.0f && probability <= 1.0f)) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }
    }

    const auto count = static_cast<int32>(aliases.Size());
    for (const int32 alias : aliases) {
        if (alias < 0 || alias >= count) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }
    }

    Allocator& allocator = probabilities_.GetAllocator();
    Array<float> storedProbabilities(allocator);
    Array<int32> storedAliases(allocator);
    if (auto made = storedProbabilities.TryAppend(probabilities); !made) {
        return made;
    }

    if (auto made = storedAliases.TryAppend(aliases); !made) {
        return made;
    }

    probabilities_ = Move(storedProbabilities);
    aliases_ = Move(storedAliases);
    totalWeight_ = totalWeight;
    return Result<void>::Success();
}

} // namespace rocks::math
