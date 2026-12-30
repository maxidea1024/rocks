#pragma once

#include <Meta/Annotations.h>

namespace rocks {

// 컴포넌트 하나가 애니메이션 예산에서 받을 대우다(Docs/Design/AnimationBudget 2.1절 — UE
// SetComponentSignificance의 인자).
ROCKS_STRUCT(ScriptType)
struct AnimationBudgetPriority {
    ROCKS_GENERATED_BODY()

    // 중요도다. 큰 것부터 시간을 받는다. 단위는 없고 서로 견주기만 한다. 유한한 값이어야 한다.
    ROCKS_PROPERTY(ScriptWritable) float significance = 0.0f;

    // 언제나 매 프레임 pose를 계산한다. 플레이어가 조종하는 캐릭터에 쓴다. 이런 것이 많으면 예산을
    // 넘는다. 일도 줄이지 않는다.
    ROCKS_PROPERTY(ScriptWritable) bool neverSkip = false;

    // 화면 밖에서도 pose를 계산할 후보가 된다. 중요도가 0보다 큰 것 가운데 정한 수만 계산한다.
    ROCKS_PROPERTY(ScriptWritable) bool updateOffScreen = false;

    // 시간이 모자랄 때 일을 줄이라는 알림을 받아도 된다. 거짓이어도 예산을 아주 크게 넘으면 받는다.
    ROCKS_PROPERTY(ScriptWritable) bool allowReducedWork = true;

    // 예산이 모자라도 보간하는 칸을 남긴다. 이 컴포넌트가 보간된다는 약속은 아니다. 이런 것의
    // 수만큼 칸을 남기고 중요한 차례로 채운다.
    ROCKS_PROPERTY(ScriptWritable) bool prefersInterpolation = true;

    bool operator==(const AnimationBudgetPriority&) const noexcept = default;
};

} // namespace rocks
