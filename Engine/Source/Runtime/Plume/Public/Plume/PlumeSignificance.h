#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 규모 판정의 중요도 계산 방식이다(UE UNiagaraSignificanceHandler 둘, 11.3절).
ROCKS_ENUM()
enum class PlumeSignificance : uint8 {
    // 중요도를 계산하지 않는다(UE 기본 — SignificanceHandler가 없음).
    None = 0,
    // 가까울수록 중요하다.
    Distance = 1,
    // 새것일수록 중요하다.
    Age = 2,
};

} // namespace rocks
