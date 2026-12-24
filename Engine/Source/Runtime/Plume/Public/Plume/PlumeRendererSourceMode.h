#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 렌더러가 무엇을 그리는가다(UE ENiagaraRendererSourceDataMode — Docs/Design/Plume 10.12.2절).
ROCKS_ENUM()
enum class PlumeRendererSourceMode : uint8 {
    // 입자마다 하나를 그린다.
    Particles = 0,
    // 이미터 하나를 이미터 매개변수로 그린다(입자 하나처럼).
    Emitter = 1,
};

} // namespace rocks
