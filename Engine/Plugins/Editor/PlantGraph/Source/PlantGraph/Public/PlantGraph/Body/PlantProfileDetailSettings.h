#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Curves/TangentCurve.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 줄기 단면을 거는 법이다(Docs/Design/Foliage 20.2절 — UE FPVMeshBuilderProfileDetailParams).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantProfileDetailSettings {
    ROCKS_GENERATED_BODY()

    // 곡선은 (0, 1)에서 (1, 0)까지의 직선이다. 메모리가 모자라면 키가 빠진다.
    explicit PlantProfileDetailSettings(Allocator& allocator) noexcept;

    bool HasDefaultCurves() const noexcept {
        return falloff.KeyCount() > 1;
    }

    // other의 값을 모두 복사한다. 오류: 할당 실패.
    Result<void> TryCopyFrom(const PlantProfileDetailSettings& other) noexcept;

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantProfileDetailSettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Profile Details",
                   Help = "How much of the profile shows, from the base (0) to the tip (1).")
    TangentCurve falloff;
    ROCKS_PROPERTY(Edit, Category = "Profile Details", Min = 0, Max = 10,
                   Help = "Makes the whole profile wider. Above 1 it flares where Falloff is high.")
    float scale = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Profile Details", DisplayName = "Apply to Branches",
                   Help = "Shapes side branches too, not only the trunk.")
    bool isOnBranches = false;
};

} // namespace rocks::plant
