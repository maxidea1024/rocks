#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 이미터 경계 계산 방식이다(UE ENiagaraEmitterCalculateBoundMode).
ROCKS_ENUM()
enum class PlumeBoundsMode : uint8 {
    // 입자 위치로 매 프레임 계산한다(CPU만 — GPU에서 고르면 컴파일 오류).
    Dynamic = 0,
    // fixedBounds를 쓴다.
    Fixed = 1,
    // 스크립트가 경계 속성을 쓴다.
    Programmable = 2,
};

} // namespace rocks
