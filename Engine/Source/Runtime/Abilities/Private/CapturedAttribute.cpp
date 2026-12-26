#include "CapturedAttribute.h"

#include <Core/Move.h>
#include <Platform/Fatal.h>
#include <Platform/PlatformMath.h>

namespace rocks::detail {

Result<void> CapturedAttribute::Take(const SharedPtr<AttributeNode>& node, bool snapshot,
                                     Allocator& allocator) noexcept {
    live_.Reset();
    frozen_.Reset();
    if (!node || !snapshot) {
        live_ = node;
        return Result<void>::Success();
    }

    Frozen frozen(allocator);
    frozen.base = node->value.baseValue;
    frozen.rule = node->rule;
    if (auto copied = frozen.aggregate.TryCopyFrom(node->aggregate); !copied) {
        return copied;
    }

    frozen_.Emplace(Move(frozen));
    return Result<void>::Success();
}

Result<void> CapturedAttribute::Freeze(float base, float current, Allocator& allocator) noexcept {
    live_.Reset();
    frozen_.Reset();
    if (!platform::PlatformMath::IsFinite(base)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Frozen frozen(allocator);
    frozen.base = base;
    if (auto added = frozen.aggregate.Add({.op = AttributeOp::Add, .magnitude = current - base});
        !added) {
        return Result<void>::Failure(added.Error());
    }

    frozen_.Emplace(Move(frozen));
    return Result<void>::Success();
}

Result<void> CapturedAttribute::Adjust(const AttributeAggregate::Contribution& contribution,
                                       Allocator& allocator) noexcept {
    if (IsMissing()) {
        return Result<void>::Success();
    }

    if (live_) {
        const SharedPtr<AttributeNode> node = live_;
        if (auto frozen = Take(node, true, allocator); !frozen) {
            return frozen;
        }
    }

    auto added = frozen_.Value().aggregate.Add(contribution);
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

float CapturedAttribute::Read(AttributeCaptureValue value, const AttributeQuery& query,
                              const Optional<float>& replacement) const noexcept {
    if (IsMissing()) {
        platform::Fatal("A captured attribute that does not exist was read");
    }

    const float own = live_ ? live_->value.baseValue : frozen_.Value().base;
    const float base = replacement.ValueOr(own);
    if (value == AttributeCaptureValue::Base) {
        return base;
    }

    const AttributeAggregate& aggregate = live_ ? live_->aggregate : frozen_.Value().aggregate;
    const AttributeStackRule rule = live_ ? live_->rule : frozen_.Value().rule;
    // 나눔이 0인 단계는 그 수치를 셀 때 알린다.
    const float evaluated = aggregate.Evaluate(base, rule, query).value;
    return value == AttributeCaptureValue::Bonus ? evaluated - base : evaluated;
}

Result<CapturedAttribute> CapturedAttribute::TryClone(Allocator& allocator) const noexcept {
    CapturedAttribute copy;
    copy.live_ = live_;
    if (frozen_.HasValue()) {
        const Frozen& source = frozen_.Value();
        Frozen frozen(allocator);
        frozen.base = source.base;
        frozen.rule = source.rule;
        if (auto copied = frozen.aggregate.TryCopyFrom(source.aggregate); !copied) {
            return Result<CapturedAttribute>::Failure(copied.Error());
        }

        copy.frozen_.Emplace(Move(frozen));
    }

    return Result<CapturedAttribute>::Success(Move(copy));
}

} // namespace rocks::detail
