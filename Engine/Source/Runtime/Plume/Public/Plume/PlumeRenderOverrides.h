#pragma once

#include <Core/Optional.h>
#include <Meta/Annotations.h>
#include <Plume/PlumeStencilWriteMask.h>

namespace rocks {

// 시스템이 컴포넌트 렌더 설정을 덮는 값이다(UE UNiagaraSystem의 bOverride* + 값 쌍 — 4.10절). 비어
// 있으면 컴포넌트 값을 쓴다.
ROCKS_STRUCT()
struct PlumeRenderOverrides {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() Optional<bool> castShadow;
    ROCKS_PROPERTY() Optional<bool> receivesDecals;
    ROCKS_PROPERTY() Optional<bool> renderCustomDepth;
    ROCKS_PROPERTY() Optional<int32> customDepthStencilValue;
    ROCKS_PROPERTY() Optional<PlumeStencilWriteMask> customDepthStencilWriteMask;
    ROCKS_PROPERTY() Optional<int32> translucencySortPriority;
    ROCKS_PROPERTY() Optional<float> translucencySortDistanceOffset;
};

} // namespace rocks
