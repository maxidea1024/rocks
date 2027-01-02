#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Hlod/HlodMaterialReplacement.h>
#include <Hlod/HlodTextureSizing.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

class MaterialBase;

// 머티리얼을 굽는 빌더가 함께 쓰는 설정이다(UE FMaterialProxySettings — Docs/Design/Hlod 4.6.4절).
//
// 스레드: 에셋의 소유 스레드 전용이다.
ROCKS_STRUCT()
struct HlodMaterialSettings {
    ROCKS_GENERATED_BODY()

    explicit HlodMaterialSettings(Allocator& allocator) noexcept
        : overrideMaterial(allocator), replacements(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Material", DisplayName = "Texture Sizing",
                   Help = "How the size of the baked textures is chosen.")
    HlodTextureSizing sizing = HlodTextureSizing::ByDistance;
    ROCKS_PROPERTY(Edit, Category = "Material", DisplayName = "Texels Per Pixel", Min = 0.01,
                   Max = 16, ShowIf = "sizing == HlodTextureSizing::ByDistance",
                   Help = "Texels per screen pixel at the distance where the layer appears.")
    float texelsPerPixel = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Material", DisplayName = "Texture Size", Min = 1, Max = 8192,
                   ShowIf = "sizing == HlodTextureSizing::Fixed",
                   Help = "Edge length in texels. Rounded up to a power of two.")
    int32 fixedSize = 1024;
    ROCKS_PROPERTY(Edit, Category = "Material", DisplayName = "Texels Per Meter", Min = 0.01,
                   ShowIf = "sizing == HlodTextureSizing::TexelDensity")
    float texelsPerMeter = 5.0f;
    // sizing이 Fixed가 아닐 때의 범위다.
    ROCKS_PROPERTY(Edit, Advanced, Category = "Material", DisplayName = "Min Texture Size", Min = 1,
                   Max = 8192, ShowIf = "sizing != HlodTextureSizing::Fixed")
    int32 minSize = 32;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Material", DisplayName = "Max Texture Size", Min = 1,
                   Max = 8192, ShowIf = "sizing != HlodTextureSizing::Fixed")
    int32 maxSize = 2048;
    // UV chart 사이의 간격(texel)이다.
    ROCKS_PROPERTY(Edit, Advanced, Category = "Material", DisplayName = "Gutter", Min = 1, Max = 64,
                   Help = "Empty texels between UV charts.")
    int32 gutter = 4;
    // texel마다 고정된 자리의 표본 수다.
    ROCKS_PROPERTY(Edit, Advanced, Category = "Material", DisplayName = "Samples Per Texel",
                   Min = 1, Max = 64)
    int32 samples = 4;
    ROCKS_PROPERTY(Edit, Category = "Material", DisplayName = "Bake Normal")
    bool bakeNormal = true;
    // ambient occlusion, roughness, metallic, specular다.
    ROCKS_PROPERTY(Edit, Category = "Material", DisplayName = "Bake Surface",
                   Help = "Bakes ambient occlusion, roughness, metallic and specular. When off, "
                          "the values below are used.")
    bool bakeSurface = true;
    ROCKS_PROPERTY(Edit, Category = "Material", DisplayName = "Bake Emissive")
    bool bakeEmissive = true;
    ROCKS_PROPERTY(Edit, Category = "Material", Min = 0, Max = 1, ShowIf = "!bakeSurface")
    float metallic = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Material", Min = 0, Max = 1, ShowIf = "!bakeSurface")
    float roughness = 0.5f;
    ROCKS_PROPERTY(Edit, Category = "Material", Min = 0, Max = 1, ShowIf = "!bakeSurface")
    float specular = 0.5f;
    // 비면 엔진의 HLOD 표면 머티리얼이다. 같은 이름의 파라미터가 있어야 한다(4.6.2절).
    ROCKS_PROPERTY(Edit, Advanced, Category = "Material",
                   Help = "Parent of the baked materials. It needs the same parameters as the "
                          "engine material.")
    SoftObjectRef<MaterialBase> overrideMaterial;
    // source가 서로 달라야 한다.
    ROCKS_PROPERTY(Edit, Advanced, Category = "Material",
                   Help = "Materials that are baked in place of others, for materials the bake "
                          "cannot evaluate.")
    Array<HlodMaterialReplacement> replacements;
};

} // namespace rocks
