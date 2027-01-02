#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Curves/TangentCurve.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 세대 하나의 굵기를 바꾸는 곡선이다(Docs/Design/Foliage 17.4절). 가로는 그 세대에서 가장 가는 값을
// 0, 굵은 값을 1로 놓은 것이고 세로도 같다.
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantRadiusRampSettings {
    ROCKS_GENERATED_BODY()

    // (0, 0)에서 (1, 1)까지의 직선이다. 그대로면 굵기가 바뀌지 않는다. 메모리가 모자라면 키가
    // 빠진다.
    explicit PlantRadiusRampSettings(Allocator& allocator) noexcept;

    bool HasDefaultCurves() const noexcept {
        return curve.KeyCount() > 1;
    }

    // other의 곡선을 복사한다. 오류: 할당 실패.
    Result<void> TryCopyFrom(const PlantRadiusRampSettings& other) noexcept {
        return curve.TryCopyFrom(other.curve);
    }

    ROCKS_PROPERTY(Edit, Category = "Branch Radius",
                   Help = "Radius from the thinnest (0) to the thickest (1) point of the "
                          "generation.")
    TangentCurve curve;
};

} // namespace rocks::plant
