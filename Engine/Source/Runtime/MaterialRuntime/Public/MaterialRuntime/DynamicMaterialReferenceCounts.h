#pragma once

#include <Base/Types.h>

namespace rocks::material {

// 동적 머티리얼 인스턴스가 부모에게서 받는 참조 테이블의 크기다. 번호 공간은 종류마다 따로다
// (MaterialReferenceTables). 부모가 인스턴스면 override가 뒤에 붙은 렌더 테이블의 크기를 준다.
//
// 사용 예:
//   material::DynamicMaterialReferenceCounts counts;
//   counts.textures = desc.referencedTextureCount;
//   counts.sparseVolumeTextures = desc.referencedSparseVolumeTextureCount;
//   counts.virtualTextures = static_cast<uint32>(desc.virtualTextures.Size());
struct DynamicMaterialReferenceCounts {
    uint32 textures = 0;
    uint32 sparseVolumeTextures = 0;
    uint32 virtualTextures = 0;
};

} // namespace rocks::material
