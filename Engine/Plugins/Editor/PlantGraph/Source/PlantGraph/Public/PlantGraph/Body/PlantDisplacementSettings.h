#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <PlantGraph/Body/PlantDisplacementSource.h>
#include <Texture/Texture.h>

namespace rocks::plant {

// 높이 그림으로 줄기를 미는 설정이다(Docs/Design/Foliage 20.3절 — UE
// FPVMeshBuilderDisplacementParams).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantDisplacementSettings {
    ROCKS_GENERATED_BODY()

    explicit PlantDisplacementSettings(Allocator& allocator) noexcept : texture(allocator) {
    }

    // texture를 읽어야 하는지다.
    bool NeedsTexture() const noexcept {
        return source == PlantDisplacementSource::Texture && !texture.IsNull() && strength != 0.0f;
    }

    // Mesh Builder에 시트를 이어야 하는지다.
    bool NeedsBarkSheet() const noexcept {
        return source == PlantDisplacementSource::BarkSheet && strength != 0.0f;
    }

    // other의 값을 모두 복사한다. 오류: 할당 실패.
    Result<void> TryCopyFrom(const PlantDisplacementSettings& other) noexcept;

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantDisplacementSettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Displacement",
                   Help = "Where the heights come from. Bark Sheet uses the displacement texture "
                          "of the strip that a branch shows.")
    PlantDisplacementSource source = PlantDisplacementSource::Texture;
    ROCKS_PROPERTY(Edit, Category = "Displacement",
                   ShowIf = "source == PlantDisplacementSource::Texture",
                   Help = "Height map that pushes the bark in and out. Use the one that belongs to "
                          "the material, so that the shape follows its pattern. Only the first "
                          "channel counts.")
    SoftObjectRef<Texture2D> texture;
    ROCKS_PROPERTY(
        Edit, Category = "Displacement", Min = -100, Max = 100, SliderMin = 0, SliderMax = 10,
        Units = "Centimeters",
        Help = "How far a height of 1 pushes the thickest part. Thinner parts move less.")
    float strength = 0.5f;
    ROCKS_PROPERTY(Edit, Category = "Displacement", Min = -10, Max = 10, SliderMin = 0,
                   SliderMax = 1,
                   Help = "Height that stays in place. Higher values push out, lower ones pull in.")
    float midpoint = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Displacement", Advanced, DisplayName = "UV Scale", Min = -100,
                   Max = 100, SliderMin = 0, SliderMax = 10,
                   ShowIf = "source == PlantDisplacementSource::Texture",
                   Help = "Repeats of the height map. 1 matches the material.")
    Vec2 uvScale = Vec2(1.0f, 1.0f);
    ROCKS_PROPERTY(Edit, Category = "Displacement", Min = 1, Max = 100, SliderMax = 10,
                   Help = "Last generation that is displaced. 1 is the trunk only.")
    int32 lastGeneration = 1;
};

} // namespace rocks::plant
