#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

// Texture 범주 노드 속성의 열거다(Docs/Design/MaterialSystem 19.13.2절). 값 번호와 뜻은
// UE 5.8 열거와 같고 이름은 UE 접두를 뗀 나머지다. UE의 숨은 값과 _MAX 표지는 두지 않는다. 저장
// 형식이라 바꾸지 않는다.
namespace rocks::material {

// ExposedTextureProperty 값이다(UE EMaterialExposedTextureProperty —
// RE/Public/Materials/MaterialExpressionTextureProperty.h).
ROCKS_ENUM()
enum class ExposedTextureProperty : uint8 {
    TextureSize = 0,
    TexelSize = 1
};

// PathTracingBufferTextureId 값이다(UE EPathTracingBufferTextureId —
// RE/Public/Materials/MaterialExpressionPathTracingBufferTexture.h).
ROCKS_ENUM()
enum class PathTracingBufferTextureId : uint8 {
    Radiance ROCKS_ENUMERATOR(DisplayName = "Radiance (Path Tracing)") = 0,
    DenoisedRadiance ROCKS_ENUMERATOR(DisplayName = "Denoised radiance (Path Tracing)") = 1,
    Albedo ROCKS_ENUMERATOR(DisplayName = "Albedo (Path Tracing)") = 2,
    Normal ROCKS_ENUMERATOR(DisplayName = "Normal (Path Tracing)") = 3,
    Variance ROCKS_ENUMERATOR(DisplayName = "Variance (Path Tracing)") = 4
};

// SamplerSourceMode 값이다(UE ESamplerSourceMode — RE/Classes/Engine/EngineTypes.h).
ROCKS_ENUM()
enum class SamplerSourceMode : uint8 {
    FromTextureAsset ROCKS_ENUMERATOR(DisplayName = "From texture asset") = 0,
    WrapWorldGroupSettings ROCKS_ENUMERATOR(DisplayName = "Shared: Wrap") = 1,
    ClampWorldGroupSettings ROCKS_ENUMERATOR(DisplayName = "Shared: Clamp") = 2
};

// SamplerType 값이다(UE EMaterialSamplerType — RE/Classes/Engine/EngineTypes.h).
ROCKS_ENUM()
enum class SamplerType : uint8 {
    Color = 0,
    Grayscale = 1,
    Alpha = 2,
    Normal = 3,
    Masks = 4,
    DistanceFieldFont = 5,
    LinearColor = 6,
    LinearGrayscale = 7,
    Data = 8,
    External = 9,
    VirtualColor = 10,
    VirtualGrayscale = 11,
    VirtualAlpha = 12,
    VirtualNormal = 13,
    VirtualMasks ROCKS_ENUMERATOR(DisplayName = "Virtual Mask") = 14,
    VirtualLinearColor = 15,
    VirtualLinearGrayscale = 16
};

// SceneAttributeInputMode 값이다(UE EMaterialSceneAttributeInputMode —
// RE/Public/Materials/MaterialExpressionSceneColor.h).
ROCKS_ENUM()
enum class SceneAttributeInputMode : uint8 {
    Coordinates = 0,
    OffsetFraction = 1
};

// SceneTextureId 값이다(UE ESceneTextureId — RE/Public/MaterialSceneTextureId.h).
ROCKS_ENUM()
enum class SceneTextureId : uint8 {
    SceneColor ROCKS_ENUMERATOR(DisplayName = "SceneColor") = 0,
    SceneDepth ROCKS_ENUMERATOR(DisplayName = "SceneDepth") = 1,
    DiffuseColor ROCKS_ENUMERATOR(DisplayName = "DiffuseColor") = 2,
    SpecularColor ROCKS_ENUMERATOR(DisplayName = "SpecularColor") = 3,
    SubsurfaceColor ROCKS_ENUMERATOR(DisplayName = "SubsurfaceColor") = 4,
    BaseColor ROCKS_ENUMERATOR(DisplayName = "BaseColor (for lighting)") = 5,
    Specular ROCKS_ENUMERATOR(DisplayName = "Specular (for lighting)") = 6,
    Metallic = 7,
    WorldNormal ROCKS_ENUMERATOR(DisplayName = "WorldNormal") = 8,
    SeparateTranslucency ROCKS_ENUMERATOR(DisplayName = "SeparateTranslucency") = 9,
    Opacity = 10,
    Roughness = 11,
    MaterialAO ROCKS_ENUMERATOR(DisplayName = "MaterialAO") = 12,
    CustomDepth ROCKS_ENUMERATOR(DisplayName = "CustomDepth") = 13,
    PostProcessInput0 ROCKS_ENUMERATOR(DisplayName = "PostProcessInput0") = 14,
    PostProcessInput1 ROCKS_ENUMERATOR(DisplayName = "PostProcessInput1") = 15,
    PostProcessInput2 ROCKS_ENUMERATOR(DisplayName = "PostProcessInput2") = 16,
    PostProcessInput3 ROCKS_ENUMERATOR(DisplayName = "PostProcessInput3") = 17,
    PostProcessInput4 ROCKS_ENUMERATOR(DisplayName = "PostProcessInput4") = 18,
    PostProcessInput5 ROCKS_ENUMERATOR(DisplayName = "PostProcessInput5") = 19,
    PostProcessInput6 ROCKS_ENUMERATOR(DisplayName = "PostProcessInput6") = 20,
    DecalMask = 21,
    ShadingModelColor = 22,
    ShadingModelID = 23,
    AmbientOcclusion = 24,
    CustomStencil ROCKS_ENUMERATOR(DisplayName = "CustomStencil") = 25,
    StoredBaseColor ROCKS_ENUMERATOR(DisplayName = "BaseColor (as stored in GBuffer)") = 26,
    StoredSpecular ROCKS_ENUMERATOR(DisplayName = "Specular (as stored in GBuffer)") = 27,
    Velocity = 28,
    WorldTangent ROCKS_ENUMERATOR(DisplayName = "WorldTangent") = 29,
    Anisotropy = 30,
    IsFirstPerson ROCKS_ENUMERATOR(DisplayName = "IsFirstPerson") = 31
};

// TextureCollectionMemberType 값이다(UE ETextureCollectionMemberType —
// RE/Public/Materials/MaterialExpressionTextureObjectFromCollection.h).
ROCKS_ENUM()
enum class TextureCollectionMemberType : uint8 {
    Texture2D = 0,
    TextureCube = 1,
    Texture2DArray ROCKS_ENUMERATOR(DisplayName = "Texture 2D Array") = 2,
    TextureCubeArray = 3,
    Texture3D = 4
};

// TextureColorChannel 값이다(UE ETextureColorChannel —
// RE/Public/Materials/MaterialExpressionAntialiasedTextureMask.h).
ROCKS_ENUM()
enum class TextureColorChannel : uint8 {
    Red = 0,
    Green = 1,
    Blue = 2,
    Alpha = 3
};

// TextureGatherMode 값이다(UE ETextureGatherMode —
// RE/Public/Materials/MaterialExpressionTextureSample.h).
ROCKS_ENUM()
enum class TextureGatherMode : uint8 {
    None = 0,
    Red = 1,
    Green = 2,
    Blue = 3,
    Alpha = 4
};

// TextureMipValueMode 값이다(UE ETextureMipValueMode — RE/Classes/Engine/EngineTypes.h).
ROCKS_ENUM()
enum class TextureMipValueMode : uint8 {
    None ROCKS_ENUMERATOR(DisplayName = "None (use computed mip level)") = 0,
    MipLevel ROCKS_ENUMERATOR(DisplayName = "MipLevel (absolute, 0 is full resolution)") = 1,
    MipBias ROCKS_ENUMERATOR(DisplayName = "MipBias (relative to the computed mip level)") = 2,
    Derivative
    ROCKS_ENUMERATOR(DisplayName = "Derivative (explicit derivative to compute mip level)") = 3
};

} // namespace rocks::material
