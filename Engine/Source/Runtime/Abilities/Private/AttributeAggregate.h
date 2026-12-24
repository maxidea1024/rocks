#pragma once

#include <Abilities/AttributeOp.h>
#include <Abilities/AttributeStackRule.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks::detail {

// 수치 하나에 붙은 살아 있는 변경을 모아 센다(UE FAggregator — Docs/Design/Abilities 2.4절).
//
// 사용 예:
//   AttributeAggregate speed(allocator);
//   auto slow = speed.Add({.op = AttributeOp::Multiply, .magnitude = 0.7f});
//   speed.Evaluate(600.0f, AttributeStackRule::All).value;   // 420
//   speed.Remove(slow.Value());
class ROCKS_ABILITIES_API AttributeAggregate {
public:
    // 단계 수다(UE EGameplayModEvaluationChannel).
    static constexpr uint8 ChannelCount = 10;

    // 이보다 0에 가까운 수로는 나누지 않는다. 0.1과 0.9처럼 실수로 정확히 적지 못하는 몫의 합이
    // 0이 되지 않고 조금 남기 때문이다.
    static constexpr double MinDivisor = 1.0e-6;

    struct Contribution {
        AttributeOp op = AttributeOp::Add;
        // 앞 단계의 결과가 다음 단계의 바탕값이다. ChannelCount보다 작다.
        uint8 channel = 0;
        // 태그 조건이 맞아 지금 듣는지다.
        bool active = true;
        float magnitude = 0.0f;
    };

    struct Evaluation {
        float value = 0.0f;
        // Divide의 합이 0이라 1로 본 단계가 있다.
        bool dividedByZero = false;
    };

    explicit AttributeAggregate(Allocator& allocator) noexcept : entries_(allocator) {
    }

    // 변경을 붙인다. 반환: 떼거나 고칠 때 쓰는 번호(0이 아니다). 오류: 단계가 범위 밖이거나 크기가
    // 유한하지 않으면 InvalidArgument, 할당 실패.
    Result<uint64> Add(const Contribution& contribution) noexcept;

    // 뗐으면 참이다. 남은 것의 순서는 그대로다.
    bool Remove(uint64 id) noexcept;

    // 크기와 듣는지를 바꾼다. 셈에 쓰는 값이 달라졌으면 참이다. 크기는 유한해야 한다.
    bool Update(uint64 id, float magnitude, bool active) noexcept;

    bool IsEmpty() const noexcept {
        return entries_.IsEmpty();
    }

    // base에 듣는 변경을 모두 더한 값이다. 유한하지 않을 수 있다.
    Evaluation Evaluate(float base, AttributeStackRule rule) const noexcept;

private:
    struct Entry {
        uint64 id = 0;
        Contribution contribution;
    };

    usize IndexOf(uint64 id) const noexcept;
    // rule이 세지 않는 변경인지다. kept는 남길 감소의 자리다.
    static bool IsSkipped(const Contribution& contribution, usize index, usize kept,
                          AttributeStackRule rule, float base) noexcept;
    usize MostNegative(float base) const noexcept;

    // 붙은 순서다.
    Array<Entry> entries_;
    uint64 nextId_ = 1;
};

// 살아 있는 합산 없이 value에 변경 하나를 바로 한다(즉시 변경). 0(MinDivisor보다 작은 수)으로
// 나누면 value 그대로다.
ROCKS_ABILITIES_API float ApplyAttributeOp(AttributeOp op, float value, float magnitude) noexcept;

} // namespace rocks::detail
