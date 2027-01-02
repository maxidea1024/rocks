#pragma once

#include <Base/Types.h>

namespace rocks::plant {

// 미리보기에 화살표로 그리는 눈의 방향이다(Docs/Design/Foliage 21.8절). 성장으로 만든 뼈대에만
// 있다.
enum class PlantPreviewDirection : uint8 {
    None,
    // 끝눈이 자라는 쪽이다.
    Growth,
    // 곁눈이 나는 쪽이다.
    SideBud,
    // 가장 밝은 쪽이다.
    Light,
    // 이끄는 쪽이다.
    Guide
};

inline constexpr uint32 PlantPreviewDirectionCount = 5;

} // namespace rocks::plant
