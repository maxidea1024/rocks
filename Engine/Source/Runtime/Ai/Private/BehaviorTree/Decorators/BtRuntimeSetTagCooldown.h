#pragma once

#include <Ai/BehaviorTree/Runtime/BtRuntimeDecorator.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyBool.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyFloat.h>
#include <Core/Text/String.h>
#include <Tags/Tag.h>

namespace rocks {

// BtDecoratorSetTagCooldown 실행 노드다(UE UBTDecorator_SetTagCooldown — Docs/Design/AiRuntime
// 8.19절). 비활성 알림이 태그 cooldown을 늘리거나 정한다. 조건은 늘 참이다.
class BtRuntimeSetTagCooldown final : public BtRuntimeDecorator {
public:
    BtRuntimeSetTagCooldown(const tags::Tag& tag, const ValueOrBlackboardKeyFloat& duration,
                            const ValueOrBlackboardKeyBool& addToExisting,
                            String description) noexcept;

    void OnNodeDeactivation(BtSearchData& search, BtNodeResult result) const noexcept override;

    // `{태그}: set to {duration} s after execution`이다(UE — 기반 글자 없음).
    Result<void> StaticDescription(String& out) const noexcept override;

private:
    tags::Tag tag_;
    ValueOrBlackboardKeyFloat duration_;
    ValueOrBlackboardKeyBool addToExisting_;
    String description_;
};

} // namespace rocks
