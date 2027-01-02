#pragma once

#include <Core/Math/Interval.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Material/MaterialBase.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <PlantGraph/Body/PlantMaterialTiling.h>

namespace rocks::plant {

// 한 세대의 머티리얼과 그 그림의 자리다(Docs/Design/Foliage 17.7절 — UE FMaterialSetup).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantMaterialLayer {
    ROCKS_GENERATED_BODY()

    explicit PlantMaterialLayer(Allocator& allocator) noexcept : material(allocator) {
    }

    // other의 값을 모두 복사한다. 오류: 할당 실패.
    Result<void> TryCopyFrom(const PlantMaterialLayer& other) noexcept;

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantMaterialLayer& layer) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Material",
                   Help = "Takes the material and the part of the texture from the strip with the "
                          "same number in the connected Bark Sheet.")
    bool usesBarkSheet = false;
    ROCKS_PROPERTY(Edit, Category = "Material",
                   Help = "Bark of these branches. A Bark Sheet with a material replaces it.")
    SoftObjectRef<MaterialBase> material;
    ROCKS_PROPERTY(Edit, Category = "Material",
                   Help = "Tile repeats the texture to fit the radius. Fit stretches it once "
                          "along each branch.")
    PlantMaterialTiling vMode = PlantMaterialTiling::Tile;
    ROCKS_PROPERTY(Edit, Category = "Material", EnableIf = "vMode == PlantMaterialTiling::Tile",
                   Min = -1000, Max = 1000, SliderMin = 0, SliderMax = 10,
                   Help = "How often the texture repeats along a branch.")
    float vScale = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Material", EnableIf = "vMode == PlantMaterialTiling::Tile",
                   Min = -1000, Max = 1000, SliderMin = -1, SliderMax = 1,
                   Help = "Moves the texture along a branch.")
    float vOffset = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Material", EnableIf = "vMode == PlantMaterialTiling::Tile",
                   Min = 0, Max = 1000, SliderMax = 1,
                   Help = "Moves the texture of each branch by up to this much more.")
    float vOffsetRandom = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Material", Min = -1000, Max = 1000, SliderMin = -1,
                   SliderMax = 1, Help = "Turns the texture around a branch. 1 is a full turn.")
    float uOffset = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Material", Min = 0, Max = 1000, SliderMax = 1,
                   Help = "Turns the texture of each branch by up to this much more.")
    float uOffsetRandom = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Material", ShowIf = "!usesBarkSheet",
                   Help = "Part of the texture, from left to right, that goes around a branch.")
    Interval<float> uRange = Interval<float>(0.0f, 1.0f);
};

} // namespace rocks::plant
