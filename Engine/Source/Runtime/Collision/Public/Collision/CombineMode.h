#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 접촉 마찰·반발의 두 값 결합 방식이다(UE EFrictionCombineMode — PhysicsSettingsEnums.h:14-19,
// PhysicsModule 6.6절·7.1.31절). 물리 설정(장면 기본)과 물리 재질 에셋이 쓴다. 두 재질의 방식이
// 다르면 값이 큰 방식을 쓴다(UE ChooseCombineMode — 순서가 뜻이다).
ROCKS_ENUM()
enum class CombineMode : uint8 {
    Average,
    Min,
    Multiply,
    Max
};

} // namespace rocks
