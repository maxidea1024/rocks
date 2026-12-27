#pragma once

#include <Core/Optional.h>
#include <Core/Memory/Allocator.h>
#include <MaterialSchema/MaterialTraitEnums.h>
#include <Core/Containers/Array.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <RenderData/MaterialEnums.h>

// 머티리얼 인스턴스의 기본 속성 override다(Docs/Design/MaterialSystem 19.11절, UE
// FMaterialInstanceBasePropertyOverrides —
// RE/Public/Materials/MaterialInstanceBasePropertyOverrides.h:12–141, UMaterialInstance
// BlendableLocationOverride·BlendablePriorityOverride). UE의 bOverride_* bool과 값 짝을 Optional
// 하나로 둔다. 값이 있으면 덮는다. 변형을 만드는 칸(HasStaticPermutationOverrides)을 덮으면
// static 변형이 생긴다. 실행 중 인스턴스는 덮을 수 없다(4.2절).
namespace rocks::material {

ROCKS_STRUCT()
struct MaterialTraitOverrides {
    ROCKS_GENERATED_BODY()

    explicit MaterialTraitOverrides(Allocator& allocator) noexcept
        : addedVertexInputs(allocator), removedVertexInputs(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides")
    Optional<float> opacityMaskClipValue;
    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides")
    Optional<BlendMode> blendMode;
    // 고전 shading model 값이다. Rocks에서는 SurfaceFromShadingModel의 preset 값
    // override다(10.3절).
    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides")
    Optional<ShadingModelPreset> shadingModel;
    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides",
                   DisplayName = "Dithered LOD Transition")
    Optional<bool> ditheredLodTransition;
    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides")
    Optional<bool> castDynamicShadowAsMasked;
    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides") Optional<bool> twoSided;
    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides",
                   DisplayName = "Is Thin Surface")
    Optional<bool> thinSurface;
    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides")
    Optional<bool> outputTranslucentVelocity;
    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides")
    Optional<bool> hasPixelAnimation;
    // TODO(MPQ-VirtualizedGeometry): 아래 여섯은 가상화 geometry·테셀레이션 pass가 읽는다.
    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides")
    Optional<bool> enableTessellation;
    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides", Min = 0)
    Optional<float> displacementMagnitude;
    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides", Min = 0, Max = 1)
    Optional<float> displacementCenter;
    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides")
    Optional<bool> enableDisplacementFade;
    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides", Min = 0.0001,
                   DisplayName = "Start Fade Size (Pixels)")
    Optional<float> displacementFadeStartSizePixels;
    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides", Min = 0.0001,
                   DisplayName = "End Fade Size (Pixels)")
    Optional<float> displacementFadeEndSizePixels;
    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides", Min = 0,
                   DisplayName = "Max World Position Offset Displacement")
    Optional<float> maxWorldPositionOffset;
    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides")
    Optional<bool> surfaceCacheSharing;
    // 굴절의 깊이 치우침이다(UE RefractionDepthBias). 셰이더에 상수로 들어가므로 변형을 만든다.
    ROCKS_PROPERTY(Edit, Category = "General") Optional<float> refractionDepthBias;

    ROCKS_PROPERTY(Edit, Category = "Post Process Overrides")
    Optional<BlendableLocation> blendableLocation;
    ROCKS_PROPERTY(Edit, Category = "Post Process Overrides")
    Optional<int32> blendablePriority;
    // 사용 대상 override다(UE bOverride_UsageFlags — 플래그별로 덮는다,
    // MaterialInstance.cpp:2676–2680). 결과 = (부모 사용 대상 ∪ added) − removed다(4.6.1절). 두
    // 집합에 같은 이름이 있으면 removed가 이긴다.
    ROCKS_PROPERTY(Edit, Category = "General|Usage Flag Overrides",
                   Help = "Vertex input types added to the ones inherited from the parent.")
    Array<Name> addedVertexInputs;
    ROCKS_PROPERTY(Edit, Category = "General|Usage Flag Overrides",
                   Help = "Vertex input types removed from the ones inherited from the parent.")
    Array<Name> removedVertexInputs;

    // static 변형을 만드는 칸을 덮는가(UE HasOverridenBaseProperties의 11칸과 refractionDepthBias —
    // MaterialInstance.cpp:5170–5191, 9.5절·12.8절 MS3d3). maxWorldPositionOffset·displacement·
    // surfaceCacheSharing·blendable 둘은 값만 덮고 변형을 만들지 않는다. UE는 부모와 값이 다를
    // 때만 세지만 Rocks는 덮으면 센다(12.11절 MS7c — 변형 판정이 인스턴스 자기 데이터만 본다).
    bool HasStaticPermutationOverrides() const noexcept {
        return blendMode.HasValue() || shadingModel.HasValue() || twoSided.HasValue() ||
               thinSurface.HasValue() || ditheredLodTransition.HasValue() ||
               castDynamicShadowAsMasked.HasValue() || outputTranslucentVelocity.HasValue() ||
               hasPixelAnimation.HasValue() || enableTessellation.HasValue() ||
               opacityMaskClipValue.HasValue() || refractionDepthBias.HasValue() ||
               !addedVertexInputs.IsEmpty() || !removedVertexInputs.IsEmpty();
    }

    // 덮는 칸이 하나라도 있는가(값만 덮는 칸 포함 — static 변형 판정은
    // HasStaticPermutationOverrides).
    bool HasOverrides() const noexcept {
        return opacityMaskClipValue.HasValue() || blendMode.HasValue() || shadingModel.HasValue() ||
               ditheredLodTransition.HasValue() || castDynamicShadowAsMasked.HasValue() ||
               twoSided.HasValue() || thinSurface.HasValue() ||
               outputTranslucentVelocity.HasValue() || hasPixelAnimation.HasValue() ||
               enableTessellation.HasValue() || displacementMagnitude.HasValue() ||
               displacementCenter.HasValue() || enableDisplacementFade.HasValue() ||
               displacementFadeStartSizePixels.HasValue() ||
               displacementFadeEndSizePixels.HasValue() || maxWorldPositionOffset.HasValue() ||
               surfaceCacheSharing.HasValue() || refractionDepthBias.HasValue() ||
               blendableLocation.HasValue() || blendablePriority.HasValue() ||
               !addedVertexInputs.IsEmpty() || !removedVertexInputs.IsEmpty();
    }
};

} // namespace rocks::material
