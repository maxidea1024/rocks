#pragma once

#include <Base/Types.h>

// RuntimeVirtualTextureOutput 노드가 내는 값이다(Docs/Design/VirtualTexture 6.3절, UE
// ERuntimeVirtualTextureAttributeType과 같은 번호). 머티리얼 사실 virtualTextureOutputs의 bit
// 번호이고, 저장되므로 값을 바꾸면 MaterialShaderTraitsVersion을 올린다. 불투명도는 섞는 데만 써서
// 번호가 없다.
//
// 사용 예:
//   const uint8 outputs = traits.virtualTextureOutputs;
//   const bool height =
//       (outputs & VirtualTextureOutputBit(MaterialVirtualTextureOutput::WorldHeight)) != 0;
namespace rocks::material {

enum class MaterialVirtualTextureOutput : uint8 {
    BaseColor = 0,
    Normal = 1,
    Roughness = 2,
    Specular = 3,
    Mask = 4,
    Mask4 = 5,
    WorldHeight = 6,
    Displacement = 7,
};

constexpr uint8 VirtualTextureOutputBit(MaterialVirtualTextureOutput output) noexcept {
    return static_cast<uint8>(1u << static_cast<uint8>(output));
}

} // namespace rocks::material
