#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 잡음 제거를 언제 하는지다(UE GPU Lightmass DenoisingOptions — Docs/Design/Ignis 10.3절).
// None은 하지 않고, OnCompletion은 굽기가 끝난 뒤 한 번, DuringInteractivePreview는 진행 중
// 미리보기에도 한다.
ROCKS_ENUM()
enum class LightBakeDenoiseMode : uint8 {
    None,
    OnCompletion,
    DuringInteractivePreview
};

} // namespace rocks
