#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Curves/TangentCurve.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 줄기 메시의 점과 고리의 수를 정하는 설정이다(Docs/Design/Foliage 17.3, 17.6절 — UE
// FPVMeshDetails). 길이는 cm다.
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantMeshDetailSettings {
    ROCKS_GENERATED_BODY()

    // 곡선은 모두 (0, 1)에서 (1, 0)까지의 직선이다. 메모리가 모자라면 키가 빠진다.
    explicit PlantMeshDetailSettings(Allocator& allocator) noexcept;

    bool HasDefaultCurves() const noexcept {
        return hullCurve.KeyCount() > 1 && trunkCurve.KeyCount() > 1 &&
               groundCurve.KeyCount() > 1 && radiusCurve.KeyCount() > 1;
    }

    // other의 값을 모두 복사한다. 오류: 할당 실패.
    Result<void> TryCopyFrom(const PlantMeshDetailSettings& other) noexcept;

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantMeshDetailSettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Mesh Details", Min = 1, Max = 100, SliderMax = 30,
                   Help = "How finely branches are divided along their length.")
    int32 skeletonResolution = 10;
    ROCKS_PROPERTY(Edit, Category = "Mesh Details", Min = 0, Max = 0.1,
                   Help = "Removes rings from thin branches.")
    float pointRemoval = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Mesh Details", Min = 0, Max = 1,
                   Help = "Removes rings that hardly change the shape.")
    float segmentReduction = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Mesh Details", Min = 3, Max = 1024, SliderMax = 64,
                   Help = "Sides of the thinnest branches.")
    int32 minDivisions = 6;
    ROCKS_PROPERTY(Edit, Category = "Mesh Details", Min = 3, Max = 1024, SliderMax = 64,
                   Help = "Sides of the thickest branches.")
    int32 maxDivisions = 12;
    ROCKS_PROPERTY(Edit, Category = "Mesh Details", Help = "Closes the tips of branches.")
    bool addEndCaps = true;
    ROCKS_PROPERTY(Edit, Category = "Mesh Details", Advanced, Min = 1, Max = 15,
                   Help = "How many times Segment Reduction goes over each branch.")
    int32 reductionAccuracy = 5;
    ROCKS_PROPERTY(Edit, Category = "Mesh Details", Advanced, Min = 0, Max = 5000,
                   Units = "Centimeters", Help = "Longest stretch from which rings are removed.")
    float longestSegment = 1000.0f;
    ROCKS_PROPERTY(Edit, Category = "Mesh Details", Advanced, Min = 0, Max = 5000, SliderMax = 100,
                   Units = "Centimeters", Help = "Removes rings closer together than this.")
    float shortestSegment = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Retention", Advanced, Min = 0, Max = 5,
                   Help = "How strongly the values below keep rings from being removed.")
    float retentionImpact = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Retention", Advanced, Min = 0, Max = 1,
                   Help = "Keeps detail on the outside of the crown.")
    float hullRetention = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Retention", Advanced,
                   Help = "Detail from the outside (0) to the inside (1).")
    TangentCurve hullCurve;
    ROCKS_PROPERTY(Edit, Category = "Retention", Advanced, Min = 0, Max = 1,
                   Help = "Keeps detail near the trunk.")
    float trunkRetention = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Retention", Advanced,
                   Help = "Detail from the trunk (0) to the farthest point (1).")
    TangentCurve trunkCurve;
    ROCKS_PROPERTY(Edit, Category = "Retention", Advanced, Min = 0, Max = 1,
                   Help = "Keeps detail near the ground.")
    float groundRetention = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Retention", Advanced,
                   Help = "Detail from the ground (0) to the top (1).")
    TangentCurve groundCurve;
    ROCKS_PROPERTY(Edit, Category = "Retention", Advanced, Min = 0, Max = 1,
                   Help = "Keeps detail on thick branches.")
    float radiusRetention = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Retention", Advanced,
                   Help = "Detail from the thickest (0) to the thinnest point (1). It also sets "
                          "how the number of sides falls.")
    TangentCurve radiusCurve;
};

} // namespace rocks::plant
