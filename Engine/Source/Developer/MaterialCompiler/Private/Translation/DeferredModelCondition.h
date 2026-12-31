#pragma once

#include <Base/Types.h>

namespace rocks::material::detail {

// 지연 진단이 머티리얼의 셰이딩 모델 집합에 거는 조건이다(Docs/Design/MaterialSystem 6.10절 MS2c4).
// 집합은 표면을 다 번역한 뒤에 정해지므로 노드를 번역할 때 묻지 않고 조건만 남긴다. 비트 번호는
// ShadingModel 값이고, 0인 칸은 조건이 없다.
struct DeferredModelCondition {
    // 이 가운데 하나라도 집합에 있으면 진단하지 않는다.
    uint32 absent = 0;
    // 이 가운데 하나는 집합에 있어야 진단한다.
    uint32 present = 0;

    constexpr bool Holds(uint32 models) const noexcept {
        return (models & absent) == 0 && (present == 0 || (models & present) != 0);
    }
};

} // namespace rocks::material::detail
