#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

// Virtual Texture 범주 노드 속성의 열거다(Docs/Design/MaterialSystem 19.13.2절). 값 번호와 뜻은
// UE 5.8 열거와 같고 이름은 UE 접두를 뗀 나머지다. UE의 숨은 값과 _MAX 표지는 두지 않는다. 저장
// 형식이라 바꾸지 않는다.
namespace rocks::material {

// RuntimeVirtualTextureAddressMode 값이다(UE ERuntimeVirtualTextureTextureAddressMode —
// RE/Public/Materials/MaterialExpressionRuntimeVirtualTextureSample.h).
ROCKS_ENUM()
enum class RuntimeVirtualTextureAddressMode : uint8 {
    Clamp = 0,
    Wrap = 1
};

// RuntimeVirtualTextureMaterialType 값이다(UE ERuntimeVirtualTextureMaterialType —
// RE/Public/VT/RuntimeVirtualTextureEnum.h).
ROCKS_ENUM()
enum class RuntimeVirtualTextureMaterialType : uint8 {
    BaseColor = 0,
    Mask4 ROCKS_ENUMERATOR(DisplayName = "Mask4") = 1,
    BaseColorNormalRoughness ROCKS_ENUMERATOR(DisplayName = "Base Color, Normal, Roughness") = 2,
    BaseColorNormalSpecular
    ROCKS_ENUMERATOR(DisplayName = "Base Color, Normal, Roughness, Specular") = 3,
    BaseColorNormalSpecularYCoCg
    ROCKS_ENUMERATOR(DisplayName = "YCoCg Base Color, Normal, Roughness, Specular") = 4,
    BaseColorNormalSpecularMaskYCoCg
    ROCKS_ENUMERATOR(DisplayName = "YCoCg Base Color, Normal, Roughness, Specular, Mask") = 5,
    WorldHeight = 6,
    Displacement = 7
};

// RuntimeVirtualTextureMipValueMode 값이다(UE ERuntimeVirtualTextureMipValueMode —
// RE/Public/Materials/MaterialExpressionRuntimeVirtualTextureSample.h).
ROCKS_ENUM()
enum class RuntimeVirtualTextureMipValueMode : uint8 {
    None ROCKS_ENUMERATOR(DisplayName = "Default") = 0,
    MipLevel = 1,
    MipBias = 2,
    DerivativeUV ROCKS_ENUMERATOR(DisplayName = "Derivatives (UV Space)") = 4,
    DerivativeWorld ROCKS_ENUMERATOR(DisplayName = "Derivatives (World Space)") = 5
};

} // namespace rocks::material
