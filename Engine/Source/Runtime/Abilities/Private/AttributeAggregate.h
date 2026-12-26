#pragma once

#include "AttributeQuery.h"
#include "EffectContributionSource.h"

#include <Abilities/AttributeOp.h>
#include <Abilities/AttributeStackRule.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks {
struct EffectModifierTemplate;
}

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
        // 태그 조건이 맞아 지금 듣는지다. 수치의 지금 값을 셀 때 본다.
        bool active = true;
        float magnitude = 0.0f;
        // 태그 조건이 있는 변경의 데이터다. source의 effects 안을 가리킨다. 없으면 조건도 없다.
        const EffectModifierTemplate* modifier = nullptr;
        // 변경을 준 효과다. 효과가 준 것이 아니면 null이다. modifier가 있으면 이것도 있다.
        SharedPtr<const EffectContributionSource> source{};
    };

    struct Evaluation {
        float value = 0.0f;
        // Divide의 합이 0이라 1로 본 단계가 있다.
        bool dividedByZero = false;
    };

    explicit AttributeAggregate(Allocator& allocator) noexcept : entries_(allocator) {
    }

    // 변경을 붙인다. before가 붙어 있는 변경의 번호면 그 앞에, 아니면 끝에 넣는다. Override는 먼저
    // 붙은 것을 쓰므로 순서가 값을 정한다. 반환: 떼거나 고칠 때 쓰는 번호(0이 아니다). 오류: 단계가
    // 범위 밖이거나 크기가 유한하지 않으면 InvalidArgument, 할당 실패.
    Result<uint64> Add(const Contribution& contribution, uint64 before = 0) noexcept;

    // 뗐으면 참이다. 남은 것의 순서는 그대로다.
    bool Remove(uint64 id) noexcept;

    // other의 변경으로 바꾼다. 번호도 같다. 오류: 할당 실패. 그때는 그대로다.
    Result<void> TryCopyFrom(const AttributeAggregate& other) noexcept;

    // 크기와 듣는지를 바꾼다. 둘 가운데 하나라도 달라졌으면 참이다. 꺼진 변경의 크기도 다른
    // 효과가 읽는 값에 들 수 있다. 크기는 유한해야 한다.
    bool Update(uint64 id, float magnitude, bool active) noexcept;

    // 듣는지만 바꾼다. 달라졌으면 참이다.
    bool SetActive(uint64 id, bool active) noexcept;

    bool IsEmpty() const noexcept {
        return entries_.IsEmpty();
    }

    // 붙은 순서로 visit(번호, 변경)을 부른다.
    template <class Visit>
    void ForEach(const Visit& visit) const noexcept {
        for (const Entry& entry : entries_) {
            visit(entry.id, entry.contribution);
        }
    }

    // base에 듣는 변경을 모두 더한 값이다. 유한하지 않을 수 있다.
    Evaluation Evaluate(float base, AttributeStackRule rule) const noexcept;

    // id의 변경이 위의 Evaluate가 낸 값에 드는지다. 진단에 쓴다. 꺼져 있거나, rule이 더 센 감소
    // 하나만 세거나, 뒤의 Override가 덮으면 거짓이다. 없는 id도 거짓이다.
    bool IsCounted(uint64 id, float base, AttributeStackRule rule) const noexcept;

    // 다른 효과가 잡은 수치로 읽는 값이다. active 대신 query로 변경의 태그 조건과 태그 필터를 본다.
    Evaluation Evaluate(float base, AttributeStackRule rule,
                        const AttributeQuery& query) const noexcept;

private:
    struct Entry {
        uint64 id = 0;
        Contribution contribution;
    };

    usize IndexOf(uint64 id) const noexcept;
    // counts(변경)가 참인 것만 lastChannel까지 센다.
    template <class Counts>
    Evaluation EvaluateWhere(float base, AttributeStackRule rule, uint8 lastChannel,
                             const Counts& counts) const noexcept;
    // 가장 많이 줄이는 변경의 자리다. 줄이는 것이 없으면 IndexNone이다.
    template <class Counts>
    usize MostNegative(float base, const Counts& counts) const noexcept;
    // 이 변경 하나만 하면 base보다 작아지는지다.
    static bool Lowers(const Contribution& contribution, float base) noexcept;
    static bool Qualifies(const Contribution& contribution, const AttributeQuery& query) noexcept;

    // 붙은 순서다.
    Array<Entry> entries_;
    uint64 nextId_ = 1;
};

// 살아 있는 합산 없이 value에 변경 하나를 바로 한다(즉시 변경). 0(MinDivisor보다 작은 수)으로
// 나누면 value 그대로다.
ROCKS_ABILITIES_API float ApplyAttributeOp(AttributeOp op, float value, float magnitude) noexcept;

// 크기 magnitude를 count번 쌓은 것이다(4.3절). 곱하고 나누는 것은 늘어난 몫에만 곱한다. 예: 1.1을
// 세 번 쌓으면 1.3이다.
ROCKS_ABILITIES_API float StackAttributeMagnitude(AttributeOp op, float magnitude,
                                                  float count) noexcept;

} // namespace rocks::detail
