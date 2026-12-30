#pragma once

#include <Base/Types.h>

// 표면 저장·분류 열거다(Docs/Design/MaterialSystem 6.11절 LS-G3 — LayeredSurface LS0 배치는 UE
// 5.8과 같다). 번호는 UE 정의와 같다(렌더 타일 분류가 그대로 읽는다).
namespace rocks::material {

// 표면 저장 방식이다(UE Substrate Blendable GBuffer·Adaptive GBuffer — LayeredSurface LSD1).
enum class MaterialSurfaceStorage : uint8 {
    // closure 하나·화소당 20 byte(UE IsSubstrateBlendableGBufferEnabled).
    Blendable = 0,
    // closure 여럿·가변 byte(UE Adaptive GBuffer).
    Adaptive = 1
};

// 표면 머티리얼 종류다(UE SUBSTRATE_MATERIAL_TYPE_* — SubstrateMaterialShared.h:166–178).
enum class SurfaceMaterialType : uint8 {
    SingleSlab = 0,
    MultipleSlabs = 1,
    VolumetricFogCloud = 2,
    Unlit = 3,
    Hair = 4,
    SingleLayerWater = 5,
    Eye = 6,
    LightFunction = 7,
    PostProcess = 8,
    UserInterface = 9,
    Decal = 10,
    Toon = 11,
    MultipleBsdfs = 12
};

// 표면 저장 분류다(UE SUBSTRATE_MATERIAL_TYPE_SIMPLE·SINGLE·COMPLEX·COMPLEX_SPECIAL —
// SubstrateDefinitions.h:99–102, 렌더 타일 종류).
enum class SurfaceComplexity : uint8 {
    Simple = 0,
    Single = 1,
    Complex = 2,
    ComplexSpecial = 3
};

// 표면 BSDF 기능 비트다(UE ESubstrateBsdfFeature — SubstrateMaterialShared.h:29–63).
enum class SurfaceFeature : uint16 {
    Sss = 1u << 0,
    MfpPluggedIn = 1u << 1,
    EdgeColor = 1u << 2,
    Fuzz = 1u << 3,
    SecondRoughnessOrSimpleClearCoat = 1u << 4,
    Anisotropy = 1u << 5,
    Glint = 1u << 6,
    SpecularProfile = 1u << 7,
    Eye = 1u << 8,
    EyeIrisNormalPluggedIn = 1u << 9,
    EyeIrisTangentPluggedIn = 1u << 10,
    Hair = 1u << 11,
    Toon = 1u << 12
};

inline constexpr uint16 SurfaceFeatureBit(SurfaceFeature feature) noexcept {
    return static_cast<uint16>(feature);
}

// UE 분류 mask다(SingleMask·ComplexMask·ComplexSpecialMask).
inline constexpr uint16 SurfaceSingleFeatureMask =
    SurfaceFeatureBit(SurfaceFeature::EdgeColor) | SurfaceFeatureBit(SurfaceFeature::Fuzz) |
    SurfaceFeatureBit(SurfaceFeature::Sss) |
    SurfaceFeatureBit(SurfaceFeature::SecondRoughnessOrSimpleClearCoat) |
    SurfaceFeatureBit(SurfaceFeature::MfpPluggedIn);
inline constexpr uint16 SurfaceComplexFeatureMask =
    SurfaceFeatureBit(SurfaceFeature::Anisotropy) |
    SurfaceFeatureBit(SurfaceFeature::SpecularProfile) | SurfaceFeatureBit(SurfaceFeature::Eye) |
    SurfaceFeatureBit(SurfaceFeature::Hair) | SurfaceFeatureBit(SurfaceFeature::Toon);
inline constexpr uint16 SurfaceComplexSpecialFeatureMask = SurfaceFeatureBit(SurfaceFeature::Glint);
// 정의된 기능 비트 전체다(해석 검사).
inline constexpr uint16 SurfaceFeatureMask = (1u << 13) - 1;

} // namespace rocks::material
