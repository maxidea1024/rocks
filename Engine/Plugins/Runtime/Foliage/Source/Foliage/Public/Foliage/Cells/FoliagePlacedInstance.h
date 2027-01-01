#pragma once

#include <Base/Types.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// 보이는 쪽이 읽는 식생 하나다(Docs/Design/Foliage 8.5절). 편집 데이터에서도 쿠킹한 데이터에서도
// 같은 모양이다. 값은 칸 컴포넌트(FoliageCellComponent) 공간의 것이다.
struct FoliagePlacedInstance {
    Vector3<float> position{};
    Quaternion<float> rotation = Quaternion<float>::Identity();
    Vector3<float> scale{1.0f, 1.0f, 1.0f};
    // FoliageVariation::Of의 값이다.
    uint16 variation = 0;
};

} // namespace rocks
