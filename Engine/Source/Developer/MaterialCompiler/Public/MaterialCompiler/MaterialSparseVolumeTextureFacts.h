#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Texture/TextureEnums.h>

// 번역 입력의 sparse volume texture(SVT) 에셋 사실 하나다(Docs/Design/MaterialSystem 6.14절 6항).
// 쿠킹·에디터가 SparseVolumeTexture 에셋에서 채운다. 번역은 참조 해석과 주소 모드 상수에 쓰고,
// 번역 너겟 키가 이 사실을 담는다(주소 모드가 바뀌면 생성 원문이 바뀐다).
//
// 사용 예:
//   MaterialSparseVolumeTextureFacts facts;
//   facts.asset = smokeId;
//   facts.address[0] = TextureAddress::Clamp;
//   input.sparseVolumeTextures = Span<const MaterialSparseVolumeTextureFacts>(&facts, 1);
namespace rocks::material {

// 주소 모드 칸 수(X·Y·Z)다.
inline constexpr usize MaterialSparseVolumeAddressAxes = 3;

struct MaterialSparseVolumeTextureFacts {
    // SVT 에셋의 AssetId Guid다.
    Guid asset;
    // X·Y·Z 주소 모드다(Border는 번역이 오류로 거부한다).
    TextureAddress address[MaterialSparseVolumeAddressAxes] = {
        TextureAddress::Wrap, TextureAddress::Wrap, TextureAddress::Wrap};
};

} // namespace rocks::material
