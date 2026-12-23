#pragma once

#include <Base/Types.h>
#include <IgnisCore/Backend/BakeShadowState.h>

namespace rocks::ignis {

// 정적 그림자 단위 안의 광원 하나다.
struct BakeShadowLight {
    friend constexpr bool operator==(const BakeShadowLight&,
                                     const BakeShadowLight&) noexcept = default;

    // BakeScene::lights 번호다.
    uint32 light = 0;
    // 값을 쓴 채널(0–3)이다. Irrelevant면 배정된 채널일 뿐 값은 없다.
    uint32 channel = 0;
    BakeShadowState state = BakeShadowState::Irrelevant;
};

} // namespace rocks::ignis
