#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 카메라 노출 방법이다(UE ECameraExposureMethod — 37.11.1절). Enabled면 렌즈·필름백에서 노출을
// 정한다(조리개 값을 덮는다).
ROCKS_ENUM()
enum class CameraExposureMethod : uint8 {
    DoNotOverride,
    Enabled
};

} // namespace rocks
