#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 클립 분석의 기준 자리다(UE EAnalysisSpace와 같은 순서·뜻 — Docs/Design/AnimationBlend 10.4절).
// 번호는 저장 값이라 바꾸지 않는다.
ROCKS_ENUM()
enum class AnimationBlendAnalysisSpace : uint8 {
    // 캐릭터의 원점이다(기본값, UE World).
    Component = 0,
    // 기준 본의 구간 첫 프레임 자리다.
    Fixed = 1,
    // 기준 본의 그 프레임 자리다. 빠르기를 구할 때는 그 자리가 움직이지 않는 것으로 본다.
    Changing = 2,
    // 기준 본의 그 프레임 자리다. 기준이 움직인 만큼도 빠르기에 든다.
    Moving = 3
};

// AnimationBlendAnalysisSpace 값의 수다.
inline constexpr uint32 AnimationBlendAnalysisSpaceCount = 4;

} // namespace rocks
