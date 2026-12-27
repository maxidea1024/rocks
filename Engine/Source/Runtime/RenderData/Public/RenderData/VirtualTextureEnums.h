#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

// 런타임 가상 텍스처의 열거형이다(Docs/Design/VirtualTexture 2장, 결정 VTD17). 에셋, 머티리얼
// 노드, 렌더러가 함께 쓴다. 저장 형식이라 값을 바꾸지 않는다.
namespace rocks {

// 담는 내용의 종류다(UE ERuntimeVirtualTextureMaterialType과 같은 번호). layer마다의 형식과 채널은
// 2.4절의 표다.
ROCKS_ENUM()
enum class VirtualTextureContent : uint8 {
    BaseColor = 0,
    // 값 넷을 그대로 담는다.
    Mask4 = 1,
    BaseColorNormalRoughness ROCKS_ENUMERATOR(DisplayName = "Base Color, Normal, Roughness") = 2,
    BaseColorNormalSpecular
    ROCKS_ENUMERATOR(DisplayName = "Base Color, Normal, Roughness, Specular") = 3,
    // 색을 YCoCg로 바꿔 담는다. 메모리를 더 쓰고 색의 압축 오차가 작다.
    BaseColorNormalSpecularYCoCg
    ROCKS_ENUMERATOR(DisplayName = "YCoCg Base Color, Normal, Roughness, Specular") = 4,
    BaseColorNormalSpecularMaskYCoCg
    ROCKS_ENUMERATOR(DisplayName = "YCoCg Base Color, Normal, Roughness, Specular, Mask") = 5,
    // 볼륨의 Z 범위 안의 세계 높이다.
    WorldHeight = 6,
    Displacement = 7
};

// 페이지를 만드는 차례다(UE EVTProducerPriority와 같은 번호 — 큰 쪽이 먼저다).
ROCKS_ENUM()
enum class VirtualTexturePriority : uint8 {
    Lowest = 0,
    Lower = 1,
    Low = 2,
    BelowNormal = 3,
    Normal = 4,
    AboveNormal = 5,
    High = 6,
    Highest = 7
};

// 테두리를 뺀 타일 한 변의 texel 수다. 값이 곧 texel 수다.
ROCKS_ENUM()
enum class VirtualTextureTileSize : uint16 {
    Texels64 ROCKS_ENUMERATOR(DisplayName = "64") = 64,
    Texels128 ROCKS_ENUMERATOR(DisplayName = "128") = 128,
    Texels256 ROCKS_ENUMERATOR(DisplayName = "256") = 256,
    Texels512 ROCKS_ENUMERATOR(DisplayName = "512") = 512,
    Texels1024 ROCKS_ENUMERATOR(DisplayName = "1024") = 1024
};

// 타일의 네 변에 더하는 테두리의 texel 수다. 필터가 옆 타일을 읽지 않게 한다. 값이 곧 texel 수다.
ROCKS_ENUM()
enum class VirtualTextureTileBorder : uint8 {
    None ROCKS_ENUMERATOR(DisplayName = "0") = 0,
    Texels2 ROCKS_ENUMERATOR(DisplayName = "2") = 2,
    Texels4 ROCKS_ENUMERATOR(DisplayName = "4") = 4,
    Texels6 ROCKS_ENUMERATOR(DisplayName = "6") = 6,
    Texels8 ROCKS_ENUMERATOR(DisplayName = "8") = 8
};

} // namespace rocks
