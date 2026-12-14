#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 기록이 담는 속성 범위다(UE ENiagaraSimCacheAttributeCaptureMode, 13.1절).
ROCKS_ENUM()
enum class PlumeRecordingCaptureMode : uint8 {
    // 데이터셋 속성 전부(UE 기본 — 재시작·디버그용).
    All = 0,
    // 렌더러가 쓰는 속성만(크기 축소).
    RenderingOnly = 1,
    // explicitAttributes에 적은 속성만.
    ExplicitAttributes = 2,
};

} // namespace rocks
