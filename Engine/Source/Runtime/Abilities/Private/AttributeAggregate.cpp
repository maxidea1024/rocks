#include "AttributeAggregate.h"

#include <Core/Assert.h>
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

Result<uint64> AttributeAggregate::Add(const Contribution& contribution) noexcept {
    if (contribution.channel >= ChannelCount ||
        !platform::PlatformMath::IsFinite(contribution.magnitude)) {
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto pushed = entries_.TryPushBack(Entry{nextId_, contribution}); !pushed) {
        return Result<uint64>::Failure(pushed.Error());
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

bool AttributeAggregate::Update(uint64 id, float magnitude, bool active) noexcept {
    ROCKS_ASSERT(platform::PlatformMath::IsFinite(magnitude));
    const usize index = IndexOf(id);
    if (index == IndexNone) {
        return false;
    }

    Contribution& contribution = entries_[index].contribution;
    const bool changed =
        contribution.active != active || (active && contribution.magnitude != magnitude);
    contribution.magnitude = magnitude;
    contribution.active = active;
    return changed;
}

usize AttributeAggregate::MostNegative(float base) const noexcept {
    usize found = IndexNone;
    float lowest = 0.0f;
    for (usize index = 0; index < entries_.Size(); ++index) {
        const Contribution& contribution = entries_[index].contribution;
        if (!contribution.active) {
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

bool AttributeAggregate::IsSkipped(const Contribution& contribution, usize index, usize kept,
                                   AttributeStackRule rule, float base) noexcept {
    if (!contribution.active) {
        return true;
    }

    return rule == AttributeStackRule::MostNegativeAndAllPositive && index != kept &&
           ApplyAttributeOp(contribution.op, base, contribution.magnitude) < base;
}

AttributeAggregate::Evaluation
AttributeAggregate::Evaluate(float base, AttributeStackRule rule) const noexcept {
    Evaluation result;
    uint32 used = 0;
    for (const Entry& entry : entries_) {
        used |= entry.contribution.active ? 1u << entry.contribution.channel : 0u;
    }

    const usize kept =
        rule == AttributeStackRule::MostNegativeAndAllPositive ? MostNegative(base) : IndexNone;
    // 변경이 많아도 작은 몫을 잃지 않게 배정도로 모은다.
    double value = base;
    for (uint8 channel = 0; channel < ChannelCount; ++channel) {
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
            if (contribution.channel != channel ||
                IsSkipped(contribution, index, kept, rule, base)) {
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
