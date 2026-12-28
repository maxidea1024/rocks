#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <MaterialCompiler/MaterialIrType.h>
#include <RenderData/VirtualTextureEnums.h>

// 런타임 가상 텍스처 읽기 연산의 즉시값이다(Docs/Design/VirtualTexture 7.6절). 번역, 생성 원문,
// CPU 해석기가 같은 배치를 쓴다. layer의 채널 배치는 2.4절의 표다.
//
// 사용 예:
//   const IrVirtualTextureLayers layers =
//       VirtualTextureLayersOf(facts.content, IrVirtualTextureProperty::Normal);
//   if (layers.count == 0) { /* 종류에 없는 속성이다. 빈 값을 쓴다. */ }
namespace rocks::material {

// 가상 텍스처에서 푸는 속성이다(노드의 출력 핀과 같은 순서 — UE GetRVTUnpackProperties).
enum class IrVirtualTextureProperty : uint8 {
    BaseColor = 0,
    Specular = 1,
    Roughness = 2,
    Normal = 3,
    // 세계 Z(cm)다.
    WorldHeight = 4,
    Mask = 5,
    Displacement = 6,
    Mask4 = 7
};

inline constexpr uint32 IrVirtualTexturePropertyCount = 8;

// 종류의 layer 수의 상한이다.
inline constexpr uint32 IrVirtualTextureMaxLayers = 3;

// VirtualTextureLoad의 즉시값 [0]이다. 노드의 RuntimeVirtualTextureAddressMode와 같은 번호다.
inline constexpr uint64 IrVirtualTextureClamp = 0;
inline constexpr uint64 IrVirtualTextureWrap = 1;

// 속성 하나가 읽는 layer다.
struct IrVirtualTextureLayers {
    // 읽는 차례다. count 밖은 쓰지 않는다.
    uint8 layers[2] = {0, 0};
    // 0이면 종류에 없는 속성이다.
    uint8 count = 0;
};

// content에서 property를 푸는 데 필요한 layer다. 목록에 없는 값이면 count가 0이다.
ROCKS_MATERIALCOMPILER_API IrVirtualTextureLayers VirtualTextureLayersOf(
    rocks::VirtualTextureContent content, IrVirtualTextureProperty property) noexcept;

// 속성의 타입이다(색과 법선 Float3, Mask4 Float4, 그 밖 Float).
ROCKS_MATERIALCOMPILER_API IrType
VirtualTexturePropertyType(IrVirtualTextureProperty property) noexcept;

// 비었거나 종류에 없는 속성의 값이다(1.2절 21). 성분 수는 VirtualTexturePropertyType과 같다.
ROCKS_MATERIALCOMPILER_API Span<const float>
VirtualTextureEmptyValue(IrVirtualTextureProperty property) noexcept;

} // namespace rocks::material
