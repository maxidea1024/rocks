#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Curves/TangentCurve.h>
#include <Meta/Annotations.h>
#include <PlantGraph/Nodes/PlantGradientBlend.h>

namespace rocks::plant {

// Rotate Branches 노드의 설정이다(Docs/Design/Foliage 15.4절 — UE FPVRotateBranchesParams).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantRotateBranchesSettings {
    ROCKS_GENERATED_BODY()

    // 곡선은 (0, 0)에서 (1, 1)까지의 직선이다. 메모리가 모자라면 키가 빠진다.
    explicit PlantRotateBranchesSettings(Allocator& allocator) noexcept;

    // 만든 바로 뒤에, 기본 곡선을 모두 만들었는지다. 거짓이면 메모리가 모자랐다.
    bool HasDefaultCurves() const noexcept {
        return plantGradient.KeyCount() > 1 && branchGradient.KeyCount() > 1;
    }

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantRotateBranchesSettings& settings) noexcept;

    // other의 값을 모두 복사한다. 곡선은 이 값의 allocator로 새로 만든다. 오류: 할당 실패.
    Result<void> TryCopyFrom(const PlantRotateBranchesSettings& other) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Rotate Branches", Min = -180, Max = 180, Units = "Degrees",
                   Help = "Angle each branch turns around its parent.")
    float rotation = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Rotate Branches", Min = 1, Max = 1000, SliderMax = 20,
                   Help = "First generation that turns. 1 is the trunk, which never turns.")
    int32 startGeneration = 1;
    ROCKS_PROPERTY(Edit, Category = "Rotate Branches", Min = 0, Max = 1000, SliderMax = 20,
                   Help = "Number of generations that turn. 0 turns all of them.")
    int32 generationCount = 0;
    ROCKS_PROPERTY(Edit, Category = "Rotate Branches",
                   Help = "Multiplier along the plant, from the root at 0 to the tips at 1.")
    TangentCurve plantGradient;
    ROCKS_PROPERTY(Edit, Category = "Rotate Branches",
                   Help = "Multiplier along the parent branch, from its base at 0 to its tip at 1.")
    TangentCurve branchGradient;
    ROCKS_PROPERTY(Edit, Category = "Rotate Branches",
                   Help = "How the two multipliers are combined.")
    PlantGradientBlend gradientBlend = PlantGradientBlend::Lerp;
    ROCKS_PROPERTY(Edit, Category = "Rotate Branches", Min = 0, Max = 1,
                   EnableIf = "gradientBlend == PlantGradientBlend::Lerp",
                   Help = "0 uses the multiplier along the plant, 1 the one along the branch.")
    float branchGradientBias = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Rotate Branches",
                   Help = "Turn every other branch of a parent the opposite way.")
    bool alternate = true;
    ROCKS_PROPERTY(Edit, Category = "Rotate Branches", Min = 0, Max = 1,
                   Help = "Random turn added to each branch. 1 adds up to half a turn.")
    float randomness = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Rotate Branches",
                   Help = "The same seed value always turns the same way.")
    int32 randomSeed = 0;
};

} // namespace rocks::plant
