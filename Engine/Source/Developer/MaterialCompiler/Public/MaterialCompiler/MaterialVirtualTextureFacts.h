#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <RenderData/VirtualTextureEnums.h>

// 번역 입력의 런타임 가상 텍스처 에셋 사실 하나다(Docs/Design/VirtualTexture 7.6절). 쿠킹과
// 에디터가 RuntimeVirtualTexture 에셋에서 채운다. 번역 너겟 키가 이 사실을 담는다. 타일의 크기와
// 수는 실행 중 상수로 오므로 없다.
//
// 사용 예:
//   MaterialVirtualTextureFacts facts;
//   facts.asset = groundId;
//   facts.content = VirtualTextureContent::BaseColorNormalSpecular;
//   input.virtualTextures = Span<const MaterialVirtualTextureFacts>(&facts, 1);
namespace rocks::material {

struct MaterialVirtualTextureFacts {
    // 에셋의 AssetId Guid다.
    Guid asset;
    // layer의 수와 채널 배치를 정한다.
    VirtualTextureContent content = VirtualTextureContent::BaseColor;
    // adaptive 페이지 테이블이다. 셰이더가 다른 함수로 읽는다.
    bool isAdaptive = false;
};

} // namespace rocks::material
