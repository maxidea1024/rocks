#pragma once

#include <MaterialSchema/MaterialParameterType.h>

namespace rocks::material {

// 값이 에셋인 종류인가다. 쿠킹한 표에서는 머티리얼 참조 테이블의 번호다
// (MaterialParameterInfo::texture). 번호 공간은 종류마다 따로다(Material의 referencedTextures,
// referencedSparseVolumeTextures, referencedVirtualTextures). Font는 노드와 편집기에만 있는
// 종류이고 쿠킹한 표에는 고른 페이지의 Texture로 적는다(Docs/Design/MaterialSystem 6.15절 5항).
//
// 사용 예:
//   if (HasReferenceValue(parameter.type) && parameter.texture != NoMaterialReference) { ... }
constexpr bool HasReferenceValue(MaterialParameterType type) noexcept {
    return type == MaterialParameterType::Texture || type == MaterialParameterType::Font ||
           type == MaterialParameterType::SparseVolumeTexture ||
           type == MaterialParameterType::RuntimeVirtualTexture;
}

} // namespace rocks::material
