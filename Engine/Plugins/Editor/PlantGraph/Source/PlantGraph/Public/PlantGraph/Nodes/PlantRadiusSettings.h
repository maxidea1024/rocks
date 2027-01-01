#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Curves/TangentCurve.h>
#include <Meta/Annotations.h>
#include <PlantGraph/Nodes/PlantRadiusMode.h>

namespace rocks::plant {

// Recompute Radius 노드의 설정이다(Docs/Design/Foliage 15.4절 — UE
// UPVRecomputePointScaleSettings).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantRadiusSettings {
    ROCKS_GENERATED_BODY()

    // 곡선은 (0, 0)에서 (1, 1)까지의 직선이다. 메모리가 모자라면 키가 빠진다.
    explicit PlantRadiusSettings(Allocator& allocator) noexcept;

    // 만든 바로 뒤에, 기본 곡선을 모두 만들었는지다. 거짓이면 메모리가 모자랐다.
    bool HasDefaultCurves() const noexcept {
        return taperProfile.KeyCount() > 1;
    }

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantRadiusSettings& settings) noexcept;

    // other의 값을 모두 복사한다. 곡선은 이 값의 allocator로 새로 만든다. 오류: 할당 실패.
    Result<void> TryCopyFrom(const PlantRadiusSettings& other) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Recompute Radius",
                   Help = "How the thickness of the branches is decided.")
    PlantRadiusMode mode = PlantRadiusMode::TrunkRadius;
    ROCKS_PROPERTY(Edit, Category = "Recompute Radius", Min = 0, Max = 10000, Units = "Centimeters",
                   EnableIf = "mode == PlantRadiusMode::TrunkRadius",
                   Help = "Radius at the base of the trunk.")
    float trunkRadius = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Recompute Radius", Min = 0, Max = 1000, SliderMax = 10,
                   EnableIf = "mode == PlantRadiusMode::ScaleThickest",
                   Help = "Multiplier of the largest radius of the plant.")
    float radiusScale = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Recompute Radius", Min = 1, Max = 1000, SliderMax = 10,
                   EnableIf = "mode == PlantRadiusMode::SmoothTaper",
                   Help = "How steeply the thickness may drop. Steeper points are smoothed over.")
    float taperTolerance = 3.0f;
    ROCKS_PROPERTY(Edit, Category = "Recompute Radius",
                   EnableIf = "mode != PlantRadiusMode::SmoothTaper",
                   Help = "Thickness along the plant, from the tips at 0 to the base at 1.")
    TangentCurve taperProfile;
};

} // namespace rocks::plant
