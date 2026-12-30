#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 굽기 품질 등급이다(UE ELightingBuildQuality와 이름이 같다 — Docs/Design/Ignis 7.7절). 등급마다
// 표본 수 기본값이 정해지고, LightBakeWorldSettings의 giSamples 등 0이 아닌 값이 등급 값을 덮는다.
ROCKS_ENUM()
enum class LightBakeQuality : uint8 {
    Preview,
    Medium,
    High,
    Production
};

} // namespace rocks
