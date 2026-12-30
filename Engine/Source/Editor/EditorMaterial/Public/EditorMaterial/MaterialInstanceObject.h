#pragma once

#include <EditorMaterial/MaterialParameterObject.h>
#include <MaterialSchema/MaterialAssetReference.h>
#include <MaterialSchema/MaterialTraitEnums.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <RenderData/MaterialEnums.h>

namespace rocks::editor {

// 인스턴스 창에서 파라미터가 아닌 속성의 값이다(Docs/Design/MaterialEditor 15.5절 — UE
// UMaterialEditorInstanceConstant). 인스턴스는 덮은 값만 가지므로 덮지 않은 속성의 값(부모의 값)을
// 보일 수 없다. 창이 이 객체에 둘을 합쳐 보이고, 고친 값을 인스턴스에 쓴다. 저장하지 않는다.
//
// 속성마다 켜고 끔(이름 앞의 체크)과 값이 짝이다. 선언 순서가 줄의 순서다(UE
// CreateBasePropertyOverrideWidgets).
ROCKS_CLASS()
class MaterialInstanceObject final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit MaterialInstanceObject(Allocator& allocator) noexcept {
        (void)allocator;
    }

    // 꺼진 줄도 보이는가다(거짓이면 덮은 것만 — UE bShowOnlyOverrides).
    ROCKS_PROPERTY() bool showInherited = true;

    // 바탕 머티리얼이 무엇을 쓰는가다. 쓰지 않는 속성의 줄은 숨긴다.
    ROCKS_PROPERTY() bool usesRefraction = false;

    ROCKS_PROPERTY() bool usesSubsurfaceProfile = false;

    ROCKS_PROPERTY() bool usesSpecularProfile = false;

    ROCKS_PROPERTY() bool usesToonProfile = false;

    ROCKS_PROPERTY() bool isPostProcess = false;

    // 함수 인스턴스의 부모 함수 칸을 보이는가다(Docs/Design/MaterialEditor 15.7절). UE처럼 레이어와
    // 레이어 블렌드에만 보이고, 부모가 없으면 무엇이 될지 모르므로 보인다.
    ROCKS_PROPERTY() bool showsFunctionParent = false;

    ROCKS_PROPERTY(Edit, Category = "General") material::MaterialAssetReference parent;

    // 함수 인스턴스의 부모(함수나 함수 인스턴스)다. 머티리얼 인스턴스에서는 쓰지 않는다. 함수
    // 인스턴스에는 General의 나머지가 없어, 그 분류를 숨기고 이 분류를 General로 보인다.
    ROCKS_PROPERTY(Edit, Category = "Function", ShowIf = "showsFunctionParent",
                   DisplayName = "Parent")
    material::MaterialAssetReference functionParent;

    ROCKS_PROPERTY(Edit, Category = "General", InlineToggle)
    bool overridePhysicalMaterial = false;

    ROCKS_PROPERTY(Edit, Category = "General", EnableIf = "overridePhysicalMaterial",
                   DisplayName = "Phys Material")
    material::MaterialAssetReference physicalMaterial;

    ROCKS_PROPERTY(Edit, Category = "General|Light Bake Settings", InlineToggle)
    bool overrideCastShadowAsMasked = false;

    ROCKS_PROPERTY(Edit, Category = "General|Light Bake Settings",
                   EnableIf = "overrideCastShadowAsMasked",
                   ShowIf = "showInherited || overrideCastShadowAsMasked")
    bool castShadowAsMasked = false;

    ROCKS_PROPERTY(Edit, Category = "General|Light Bake Settings", InlineToggle)
    bool overrideEmissiveBoost = false;

    ROCKS_PROPERTY(Edit, Category = "General|Light Bake Settings",
                   EnableIf = "overrideEmissiveBoost",
                   ShowIf = "showInherited || overrideEmissiveBoost")
    float emissiveBoost = 1.0f;

    ROCKS_PROPERTY(Edit, Category = "General|Light Bake Settings", InlineToggle)
    bool overrideDiffuseBoost = false;

    ROCKS_PROPERTY(Edit, Category = "General|Light Bake Settings",
                   EnableIf = "overrideDiffuseBoost",
                   ShowIf = "showInherited || overrideDiffuseBoost")
    float diffuseBoost = 1.0f;

    ROCKS_PROPERTY(Edit, Category = "General|Light Bake Settings", InlineToggle)
    bool overrideExportResolutionScale = false;

    ROCKS_PROPERTY(Edit, Category = "General|Light Bake Settings",
                   EnableIf = "overrideExportResolutionScale",
                   ShowIf = "showInherited || overrideExportResolutionScale")
    float exportResolutionScale = 1.0f;

    ROCKS_PROPERTY(Edit, Category = "General", InlineToggle)
    bool overrideRefractionDepthBias = false;

    ROCKS_PROPERTY(Edit, Category = "General", EnableIf = "overrideRefractionDepthBias",
                   ShowIf = "usesRefraction && (showInherited || overrideRefractionDepthBias)",
                   DisplayName = "Refraction Depth Bias")
    float refractionDepthBias = 0.0f;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides", InlineToggle)
    bool overrideSubsurfaceProfile = false;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides",
                   EnableIf = "overrideSubsurfaceProfile",
                   ShowIf = "usesSubsurfaceProfile && (showInherited || overrideSubsurfaceProfile)",
                   DisplayName = "Subsurface Profile")
    material::MaterialAssetReference subsurfaceProfile;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides", InlineToggle)
    bool overrideSpecularProfile = false;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides",
                   EnableIf = "overrideSpecularProfile",
                   ShowIf = "usesSpecularProfile && (showInherited || overrideSpecularProfile)",
                   DisplayName = "Specular Profile")
    material::MaterialAssetReference specularProfile;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides", InlineToggle)
    bool overrideToonProfile = false;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides",
                   EnableIf = "overrideToonProfile",
                   ShowIf = "usesToonProfile && (showInherited || overrideToonProfile)",
                   DisplayName = "Toon Profile")
    material::MaterialAssetReference toonProfile;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides", InlineToggle)
    bool overrideOpacityMaskClipValue = false;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides",
                   EnableIf = "overrideOpacityMaskClipValue",
                   ShowIf = "showInherited || overrideOpacityMaskClipValue")
    float opacityMaskClipValue = 0.0f;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides", InlineToggle)
    bool overrideBlendMode = false;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides",
                   EnableIf = "overrideBlendMode", ShowIf = "showInherited || overrideBlendMode")
    BlendMode blendMode = BlendMode::Opaque;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides", InlineToggle)
    bool overrideShadingModel = false;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides",
                   EnableIf = "overrideShadingModel",
                   ShowIf = "showInherited || overrideShadingModel")
    material::ShadingModelPreset shadingModel = material::ShadingModelPreset::DefaultLit;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides", InlineToggle)
    bool overrideTwoSided = false;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides",
                   EnableIf = "overrideTwoSided", ShowIf = "showInherited || overrideTwoSided")
    bool twoSided = false;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides", InlineToggle)
    bool overrideThinSurface = false;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides",
                   EnableIf = "overrideThinSurface",
                   ShowIf = "showInherited || overrideThinSurface", DisplayName = "Is Thin Surface")
    bool thinSurface = false;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides", InlineToggle)
    bool overrideDitheredLodTransition = false;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides",
                   EnableIf = "overrideDitheredLodTransition",
                   ShowIf = "showInherited || overrideDitheredLodTransition",
                   DisplayName = "Dithered LOD Transition")
    bool ditheredLodTransition = false;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides", InlineToggle)
    bool overrideOutputTranslucentVelocity = false;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides",
                   EnableIf = "overrideOutputTranslucentVelocity",
                   ShowIf = "showInherited || overrideOutputTranslucentVelocity",
                   DisplayName = "Output Depth and Velocity")
    bool outputTranslucentVelocity = false;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides", InlineToggle)
    bool overrideHasPixelAnimation = false;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides",
                   EnableIf = "overrideHasPixelAnimation",
                   ShowIf = "showInherited || overrideHasPixelAnimation")
    bool hasPixelAnimation = false;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides", InlineToggle)
    bool overrideEnableTessellation = false;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides",
                   EnableIf = "overrideEnableTessellation",
                   ShowIf = "showInherited || overrideEnableTessellation")
    bool enableTessellation = false;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides", InlineToggle)
    bool overrideDisplacementMagnitude = false;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides",
                   EnableIf = "overrideDisplacementMagnitude",
                   ShowIf = "showInherited || overrideDisplacementMagnitude", Min = 0)
    float displacementMagnitude = 0.0f;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides", InlineToggle)
    bool overrideDisplacementCenter = false;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides",
                   EnableIf = "overrideDisplacementCenter",
                   ShowIf = "showInherited || overrideDisplacementCenter", Min = 0, Max = 1)
    float displacementCenter = 0.0f;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides", InlineToggle)
    bool overrideEnableDisplacementFade = false;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides",
                   EnableIf = "overrideEnableDisplacementFade",
                   ShowIf = "showInherited || overrideEnableDisplacementFade")
    bool enableDisplacementFade = false;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides", InlineToggle)
    bool overrideDisplacementFadeStartSizePixels = false;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides",
                   EnableIf = "overrideDisplacementFadeStartSizePixels",
                   ShowIf = "showInherited || overrideDisplacementFadeStartSizePixels",
                   DisplayName = "Start Fade Size (Pixels)", Min = 0.0001)
    float displacementFadeStartSizePixels = 0.0f;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides", InlineToggle)
    bool overrideDisplacementFadeEndSizePixels = false;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides",
                   EnableIf = "overrideDisplacementFadeEndSizePixels",
                   ShowIf = "showInherited || overrideDisplacementFadeEndSizePixels",
                   DisplayName = "End Fade Size (Pixels)", Min = 0.0001)
    float displacementFadeEndSizePixels = 0.0f;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides", InlineToggle)
    bool overrideMaxWorldPositionOffset = false;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides",
                   EnableIf = "overrideMaxWorldPositionOffset",
                   ShowIf = "showInherited || overrideMaxWorldPositionOffset",
                   DisplayName = "Max World Position Offset Displacement", Min = 0)
    float maxWorldPositionOffset = 0.0f;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides", InlineToggle)
    bool overrideCastDynamicShadowAsMasked = false;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides",
                   EnableIf = "overrideCastDynamicShadowAsMasked",
                   ShowIf = "showInherited || overrideCastDynamicShadowAsMasked")
    bool castDynamicShadowAsMasked = false;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides", InlineToggle)
    bool overrideSurfaceCacheSharing = false;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides",
                   EnableIf = "overrideSurfaceCacheSharing",
                   ShowIf = "showInherited || overrideSurfaceCacheSharing")
    bool surfaceCacheSharing = false;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides", InlineToggle)
    bool overridePolyteMaterial = false;

    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides",
                   EnableIf = "overridePolyteMaterial",
                   ShowIf = "showInherited || overridePolyteMaterial",
                   DisplayName = "Polyte Override Material")
    material::MaterialAssetReference polyteMaterial;

    // 이 인스턴스의 미리보기 메시다. 비면 부모의 것을 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Previewing", DisplayName = "Preview Mesh")
    material::MaterialAssetReference previewMesh;

    ROCKS_PROPERTY(Edit, Category = "Post Process Overrides", InlineToggle)
    bool overrideBlendableLocation = false;

    ROCKS_PROPERTY(Edit, Category = "Post Process Overrides",
                   EnableIf = "overrideBlendableLocation",
                   ShowIf = "isPostProcess && (showInherited || overrideBlendableLocation)")
    material::BlendableLocation blendableLocation =
        material::BlendableLocation::SceneColorAfterTonemapping;

    ROCKS_PROPERTY(Edit, Category = "Post Process Overrides", InlineToggle)
    bool overrideBlendablePriority = false;

    ROCKS_PROPERTY(Edit, Category = "Post Process Overrides",
                   EnableIf = "overrideBlendablePriority",
                   ShowIf = "isPostProcess && (showInherited || overrideBlendablePriority)")
    int32 blendablePriority = 0;
};

} // namespace rocks::editor
