#include "AttributeAggregate.h"

#include <Abilities/EffectModifierTemplate.h>
#include <Core/Assert.h>
#include <Core/Move.h>
#include <Platform/PlatformMath.h>

namespace rocks::detail {

namespace {

bool IsNoDivisor(double value) noexcept {
    return value > -AttributeAggregate::MinDivisor && value < AttributeAggregate::MinDivisor;
}

} // namespace

float ApplyAttributeOp(AttributeOp op, float value, float magnitude) noexcept {
    switch (op) {
    case AttributeOp::Add:
    case AttributeOp::AddFinal:
        return value + magnitude;
    case AttributeOp::Multiply:
    case AttributeOp::MultiplyCompound:
        return value * magnitude;
    case AttributeOp::Divide:
        return IsNoDivisor(magnitude) ? value : value / magnitude;
    case AttributeOp::Override:
        return magnitude;
    }

    return value;
}

float StackAttributeMagnitude(AttributeOp op, float magnitude, float count) noexcept {
    if (count == 1.0f) {
        // 1을 뺐다 더하면 작은 배수가 사라진다.
        return magnitude;
    }

    switch (op) {
    case AttributeOp::Add:
    case AttributeOp::AddFinal:
        return magnitude * count;
    case AttributeOp::Multiply:
    case AttributeOp::Divide:
        return 1.0f + (magnitude - 1.0f) * count;
    case AttributeOp::MultiplyCompound:
        return platform::PlatformMath::Pow(magnitude, count);
    case AttributeOp::Override:
        return magnitude;
    }

    return magnitude;
}

Result<uint64> AttributeAggregate::Add(const Contribution& contribution, uint64 before) noexcept {
    // 굳힌 값은 효과가 끝난 뒤에도 modifier를 읽는다.
    ROCKS_ASSERT(contribution.modifier == nullptr || contribution.source);
    if (contribution.channel >= ChannelCount ||
        !platform::PlatformMath::IsFinite(contribution.magnitude)) {
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    const usize found = IndexOf(before);
    const usize index = found != IndexNone ? found : entries_.Size();
    if (auto inserted = entries_.TryInsert(Entry{nextId_, contribution}, index); !inserted) {
        return Result<uint64>::Failure(inserted.Error());
    }

    return Result<uint64>::Success(nextId_++);
}

usize AttributeAggregate::IndexOf(uint64 id) const noexcept {
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index].id == id) {
            return index;
        }
    }

    return IndexNone;
}

bool AttributeAggregate::Remove(uint64 id) noexcept {
    const usize index = IndexOf(id);
    return index != IndexNone && entries_.TryRemoveAt(index).IsOk();
}

Result<void> AttributeAggregate::TryCopyFrom(const AttributeAggregate& other) noexcept {
    Array<Entry> entries(entries_.GetAllocator());
    if (auto copied = entries.TryAppend(other.entries_.View()); !copied) {
        return copied;
    }

    entries_ = Move(entries);
    nextId_ = other.nextId_;
    return Result<void>::Success();
}

bool AttributeAggregate::Update(uint64 id, float magnitude, bool active) noexcept {
    ROCKS_ASSERT(platform::PlatformMath::IsFinite(magnitude));
    const usize index = IndexOf(id);
    if (index == IndexNone) {
        return false;
    }

    Contribution& contribution = entries_[index].contribution;
    const bool changed = contribution.active != active || contribution.magnitude != magnitude;
    contribution.magnitude = magnitude;
    contribution.active = active;
    return changed;
}

bool AttributeAggregate::SetActive(uint64 id, bool active) noexcept {
    const usize index = IndexOf(id);
    return index != IndexNone && Update(id, entries_[index].contribution.magnitude, active);
}

template <class Counts>
usize AttributeAggregate::MostNegative(float base, const Counts& counts) const noexcept {
    usize found = IndexNone;
    float lowest = 0.0f;
    for (usize index = 0; index < entries_.Size(); ++index) {
        const Contribution& contribution = entries_[index].contribution;
        if (!counts(contribution)) {
            continue;
        }

        const float difference =
            ApplyAttributeOp(contribution.op, base, contribution.magnitude) - base;
        if (difference < lowest) {
            lowest = difference;
            found = index;
        }
    }

    return found;
}

bool AttributeAggregate::Lowers(const Contribution& contribution, float base) noexcept {
    return ApplyAttributeOp(contribution.op, base, contribution.magnitude) < base;
}

bool AttributeAggregate::Qualifies(const Contribution& contribution,
                                   const AttributeQuery& query) noexcept {
    if (contribution.modifier != nullptr &&
        !(contribution.modifier->sourceTags.Matches(query.sourceTags) &&
          contribution.modifier->targetTags.Matches(query.targetTags))) {
        return false;
    }

    // 효과가 주지 않은 변경은 태그가 없으므로 필터에 맞지 않는다.
    const auto passes = [&](const tags::TagIdSet* filter,
                            tags::TagIdSet EffectContributionSource::* owned) noexcept {
        return filter == nullptr || filter->IsEmpty() ||
               (contribution.source && ((*contribution.source).*owned).HasAll(*filter));
    };
    return passes(query.sourceFilter, &EffectContributionSource::sourceTags) &&
           passes(query.targetFilter, &EffectContributionSource::targetTags);
}

AttributeAggregate::Evaluation
AttributeAggregate::Evaluate(float base, AttributeStackRule rule) const noexcept {
    return EvaluateWhere(
        base, rule, ChannelCount - 1,
        [](const Contribution& contribution) noexcept { return contribution.active; });
}

AttributeAggregate::Evaluation
AttributeAggregate::Evaluate(float base, AttributeStackRule rule,
                             const AttributeQuery& query) const noexcept {
    return EvaluateWhere(base, rule, query.lastChannel,
                         [&query](const Contribution& contribution) noexcept {
                             return Qualifies(contribution, query);
                         });
}

bool AttributeAggregate::IsCounted(uint64 id, float base, AttributeStackRule rule) const noexcept {
    const auto isActive = [](const Contribution& contribution) noexcept {
        return contribution.active;
    };
    const bool keepsOne = rule == AttributeStackRule::MostNegativeAndAllPositive;
    const usize kept = keepsOne ? MostNegative(base, isActive) : IndexNone;
    const auto counts = [&](usize index) noexcept {
        const Contribution& contribution = entries_[index].contribution;
        return isActive(contribution) &&
               (!keepsOne || index == kept || !Lowers(contribution, base));
    };
    const usize index = IndexOf(id);
    if (index == IndexNone || !counts(index)) {
        return false;
    }

    const Contribution& own = entries_[index].contribution;
    for (usize other = 0; other < entries_.Size(); ++other) {
        const Contribution& replacement = entries_[other].contribution;
        if (replacement.op != AttributeOp::Override || !counts(other)) {
            continue;
        }

        // 한 단계에서는 처음 Override가 나머지를 모두 덮고, 뒤 단계의 것은 앞 단계를 덮는다.
        const bool comesFirst = own.op != AttributeOp::Override || other < index;
        if (replacement.channel > own.channel ||
            (replacement.channel == own.channel && comesFirst)) {
            return false;
        }
    }

    return true;
}

template <class Counts>
AttributeAggregate::Evaluation
AttributeAggregate::EvaluateWhere(float base, AttributeStackRule rule, uint8 lastChannel,
                                  const Counts& counts) const noexcept {
    Evaluation result;
    uint32 used = 0;
    for (const Entry& entry : entries_) {
        used |= 1u << entry.contribution.channel;
    }

    const bool keepsOne = rule == AttributeStackRule::MostNegativeAndAllPositive;
    const usize kept = keepsOne ? MostNegative(base, counts) : IndexNone;
    // 변경이 많아도 작은 몫을 잃지 않게 배정도로 모은다.
    double value = base;
    for (uint8 channel = 0; channel < ChannelCount && channel <= lastChannel; ++channel) {
        if ((used & (1u << channel)) == 0) {
            continue;
        }

        double add = 0.0;
        double multiply = 1.0;
        double divide = 1.0;
        double compound = 1.0;
        double addFinal = 0.0;
        const Contribution* replacement = nullptr;
        for (usize index = 0; index < entries_.Size(); ++index) {
            const Contribution& contribution = entries_[index].contribution;
            if (contribution.channel != channel || !counts(contribution)) {
                continue;
            }

            if (keepsOne && index != kept && Lowers(contribution, base)) {
                continue;
            }

            const double magnitude = contribution.magnitude;
            switch (contribution.op) {
            case AttributeOp::Add:
                add += magnitude;
                break;
            case AttributeOp::Multiply:
                multiply += magnitude - 1.0;
                break;
            case AttributeOp::Divide:
                divide += magnitude - 1.0;
                break;
            case AttributeOp::MultiplyCompound:
                compound *= magnitude;
                break;
            case AttributeOp::AddFinal:
                addFinal += magnitude;
                break;
            case AttributeOp::Override:
                replacement = replacement != nullptr ? replacement : &contribution;
                break;
            }
        }

        if (replacement != nullptr) {
            value = replacement->magnitude;
            continue;
        }

        if (IsNoDivisor(divide)) {
            result.dividedByZero = true;
            divide = 1.0;
        }

        value = (value + add) * multiply / divide * compound + addFinal;
    }

    result.value = static_cast<float>(value);
    return result;
}

} // namespace rocks::detail
