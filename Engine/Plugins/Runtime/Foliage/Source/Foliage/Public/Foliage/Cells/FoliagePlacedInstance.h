#pragma once

#include <Base/Types.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>

namespace rocks {

// 보이는 쪽이 읽는 식생 하나다(Docs/Design/Foliage 8.5절). 편집 데이터에서도 쿠킹한 데이터에서도
// 같은 모양이다. 값은 칸 컴포넌트(FoliageCellComponent) 공간의 것이다.
struct FoliagePlacedInstance {
    // double 변환이다. float로 단위 길이인 회전도 double로 보면 어긋나므로 다시 맞춘다. 오류:
    // 회전의 길이가 0 InvalidArgument.
    ROCKS_FOLIAGE_API Result<Transform> ToTransform() const noexcept;

    Vector3<float> position{};
    Quaternion<float> rotation = Quaternion<float>::Identity();
    Vector3<float> scale{1.0f, 1.0f, 1.0f};
    // FoliageVariation::Of의 값이다.
    uint16 variation = 0;
};

} // namespace rocks
