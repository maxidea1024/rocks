#pragma once

#include <Base/Types.h>

namespace rocks::plant {

// 식물 그래프의 핀이 나르는 값의 형식이다(Docs/Design/Foliage 15.4절). 값은 도메인 핀 타입 표의
// 색인이다. 더할 때는 끝에 더하고 PlantGraphSchema.cpp의 이름 표를 함께 고친다.
enum class PlantPinType : uint8 {
    // 식물이 자랄 자리들이다(PlantSeeds).
    Seeds,
    // 나무의 점과 가지다(PlantSkeleton).
    Skeleton
};

inline constexpr uint32 PlantPinTypeCount = 2;

} // namespace rocks::plant
