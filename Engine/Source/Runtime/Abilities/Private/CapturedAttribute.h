#pragma once

#include "AttributeAggregate.h"
#include "AttributeNode.h"
#include "AttributeQuery.h"

#include <Abilities/AttributeCaptureValue.h>
#include <Abilities/AttributeStackRule.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>

namespace rocks::detail {

// 효과가 잡은 수치 하나다(UE FGameplayEffectAttributeCaptureSpec — Docs/Design/Abilities 4.5절).
// 셋 가운데 하나다: 잡지 못함, 굳은 값, 살아 있는 값. 살아 있는 값은 수치의 주인이 사라지면 그때의
// 값으로 남는다.
class ROCKS_ABILITIES_API CapturedAttribute {
public:
    // 값이 있는 수치 node를 잡는다. 앞에 잡은 것은 버린다. snapshot이면 지금의 변경까지 베껴
    // 굳힌다. node가 null이면 주인에게 그 수치가 없는 것이다. 오류: 할당 실패. 그때는 잡지 못한
    // 채다.
    Result<void> Take(const SharedPtr<AttributeNode>& node, bool snapshot,
                      Allocator& allocator) noexcept;

    // 저장해 둔 값으로 굳힌다(10.2절). 앞에 잡은 것은 버린다. 변경은 하나로 합쳐져 있으므로 태그로
    // 거르거나 단계를 정해 읽어도 current다. 오류: 유한하지 않으면 InvalidArgument, 할당 실패.
    // 그때는 잡지 못한 채다.
    Result<void> Freeze(float base, float current, Allocator& allocator) noexcept;

    // 주인에게 그 수치가 없었다.
    bool IsMissing() const noexcept {
        return !live_ && !frozen_.HasValue();
    }

    // 살아 있는 값의 자리다. 굳은 값이면 null이다.
    AttributeNode* Live() const noexcept {
        return live_.Get();
    }

    // 잡은 값을 읽는다. base가 있으면 바탕값 대신 그것에서 더한다. IsMissing이면 부르지
    // 않는다(Fatal). 유한하지 않을 수 있다.
    float Read(AttributeCaptureValue value, const AttributeQuery& query,
               const Optional<float>& base = {}) const noexcept;

    // 지금의 값으로 굳히고 변경 하나를 더한다. 수치의 주인은 바뀌지 않는다. IsMissing이면 아무 일도
    // 하지 않는다. 오류: AttributeAggregate::Add와 같다. 그때도 굳은 채일 수 있다.
    Result<void> Adjust(const AttributeAggregate::Contribution& contribution,
                        Allocator& allocator) noexcept;

    Result<CapturedAttribute> TryClone(Allocator& allocator) const noexcept;

private:
    struct Frozen {
        explicit Frozen(Allocator& allocator) noexcept : aggregate(allocator) {
        }

        AttributeAggregate aggregate;
        float base = 0.0f;
        AttributeStackRule rule = AttributeStackRule::All;
    };

    SharedPtr<AttributeNode> live_;
    Optional<Frozen> frozen_;
};

} // namespace rocks::detail
