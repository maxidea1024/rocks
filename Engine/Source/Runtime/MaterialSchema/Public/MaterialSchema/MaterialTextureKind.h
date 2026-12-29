#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

// 머티리얼 텍스처 slot의 텍스처 종류다(Docs/Design/MaterialSystem 12.8절 MS3d2 — 번역 IR 텍스처
// 종류와 같은 값, 실행 시 로드가 읽는 런타임 형). SparseVolumeTexture slot은 page table·tile A·B·
// 샘플러·packed uniform 블록을 묶고 texture 번호가 Material::referencedSparseVolumeTextures 번호다
// (Docs/Design/Renderer 48.10절 2). RuntimeVirtualTexture slot은 페이지 테이블, 풀의 layer, 상수
// 블록을 묶고 texture 번호가 Material::referencedVirtualTextures 번호다(Docs/Design/VirtualTexture
// 7.2절).
namespace rocks::material {

ROCKS_ENUM()
enum class MaterialTextureKind : uint8 {
    None = 0,
    Texture2D = 1,
    TextureCube = 2,
    Texture2DArray = 3,
    TextureCubeArray = 4,
    Texture3D = 5,
    External = 6,
    SparseVolumeTexture = 7,
    RuntimeVirtualTexture = 8
};

// slot의 texture가 Material::referencedTextures 번호인가다. sparse volume texture와 런타임 가상
// 텍스처의 번호는 다른 표의 것이라, 보통 텍스처의 표를 이 번호로 읽으면 관계없는 텍스처가 나온다.
//
// 사용 예:
//   if (material::ReadsReferencedTextures(slot.kind)) {
//       const AssetId texture = textureAssets[slot.texture];
//   }
constexpr bool ReadsReferencedTextures(MaterialTextureKind kind) noexcept {
    return kind != MaterialTextureKind::SparseVolumeTexture &&
           kind != MaterialTextureKind::RuntimeVirtualTexture;
}

} // namespace rocks::material
