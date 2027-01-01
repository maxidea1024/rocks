#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Curves/TangentCurve.h>
#include <Meta/Annotations.h>
#include <PlantGraph/Distribution/PlantOrientationBasis.h>
#include <PlantGraph/Distribution/PlantOrientationTarget.h>

namespace rocks::plant {

// 놓은 것을 한 번 돌리는 법이다(Docs/Design/Foliage 17.14절 — UE FPVAimVectorSettings와
// FPVFaceVectorSettings).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantOrientationEntry {
    ROCKS_GENERATED_BODY()

    // 곡선은 (0, 0)에서 (1, 1)까지의 직선이다. 메모리가 모자라면 키가 빠진다.
    explicit PlantOrientationEntry(Allocator& allocator) noexcept;

    bool HasDefaultCurves() const noexcept {
        return blendCurve.KeyCount() > 1;
    }

    // other의 값을 모두 복사한다. 오류: 할당 실패.
    Result<void> TryCopyFrom(const PlantOrientationEntry& other) noexcept;

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantOrientationEntry& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Orientation",
                   Help = "Also turns the instance at the tip of a branch.")
    bool affectsTip = false;
    ROCKS_PROPERTY(
        Edit, Category = "Orientation",
        Help = "Blends from Start to Target. Otherwise it blends from the direction so far.")
    bool isDual = false;
    ROCKS_PROPERTY(Edit, Category = "Orientation", EnableIf = "isDual",
                   Help = "Direction where the curve is 0.")
    PlantOrientationTarget start;
    ROCKS_PROPERTY(Edit, Category = "Orientation", Help = "Direction where the curve is 1.")
    PlantOrientationTarget target;
    ROCKS_PROPERTY(Edit, Category = "Orientation", Help = "What the curve below goes along.")
    PlantOrientationBasis blendBasis = PlantOrientationBasis::PlantGradient;
    ROCKS_PROPERTY(Edit, Category = "Orientation", Help = "How far to turn toward Target.")
    TangentCurve blendCurve;
};

} // namespace rocks::plant
