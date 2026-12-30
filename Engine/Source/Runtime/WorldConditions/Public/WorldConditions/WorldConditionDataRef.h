#pragma once

#include <Base/Types.h>
#include <WorldConditions/WorldConditionContextType.h>

namespace rocks {

// 문맥 data 하나의 번호다(UE FWorldConditionContextDataRef). 조건을 만들 때
// WorldConditionBuildContext가 주고 실행 조건이 보관한다. 기본값은 빈 번호다.
struct WorldConditionDataRef {
    static constexpr uint8 InvalidIndex = 0xFF;

    bool IsValid() const noexcept {
        return index != InvalidIndex;
    }

    // 이 값만 읽은 답을 캐시해도 되는지 정할 때 본다. 빈 번호면 뜻이 없다.
    bool IsPersistent() const noexcept {
        return contextType == WorldConditionContextType::Persistent;
    }

    uint8 index = InvalidIndex;
    WorldConditionContextType contextType = WorldConditionContextType::Dynamic;
};

} // namespace rocks
