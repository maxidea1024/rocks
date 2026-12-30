#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 정렬 키 정밀도다(UE ENiagaraRendererSortPrecision — Docs/Design/Plume 10.3절).
ROCKS_ENUM()
enum class PlumeSortPrecision : uint8 {
    // 프로젝트 렌더 기본값(PlumeRenderDefaults::sortPrecision)을 따른다.
    Default = 0,
    // half 정밀도다.
    Low = 1,
    // float 정밀도다.
    High = 2,
};

} // namespace rocks
