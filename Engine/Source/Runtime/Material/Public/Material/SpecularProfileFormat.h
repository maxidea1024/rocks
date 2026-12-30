#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// specular profile이 색을 찾는 두 각도다(Docs/Design/LayeredSurface 12.3절, UE
// ESpecularProfileFormat). 각도는 모두 코사인(0–1)이다.
ROCKS_ENUM()
enum class SpecularProfileFormat : uint8 {
    // 보는 방향과 법선(NoV), 빛 방향과 법선(NoL)이다.
    ViewLight = 0,
    // 보는 방향과 half 벡터(VoH), 법선과 half 벡터(NoH)다. 하이라이트 가운데에서 멀어지는 색이다.
    HalfVector = 1
};

} // namespace rocks
