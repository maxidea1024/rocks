#pragma once

#include <Base/Types.h>

namespace rocks {

// 머티리얼이 텍스처 하나를 메시 UV의 몇 배로 읽는지다(Docs/Design/TextureStreaming 5.7.6절 5)).
// 장면이 메시의 UV 밀도를 이것으로 나누어 화면에 필요한 텍스처의 크기를 구한다.
struct MaterialTextureScale {
    // MaterialRenderInfo::textureAssets 칸 번호다.
    uint32 texture = 0;
    // 메시 UV 채널이다. 메시가 재지 않은 채널일 수 있다.
    uint8 uvChannel = 0;
    // 좌표가 메시 UV를 따라 가장 느리게 변하는 방향의 빠르기다. 0이면 알 수 없으므로 모든 mip이
    // 필요하다.
    double scale = 0.0;

    friend bool operator==(const MaterialTextureScale&,
                           const MaterialTextureScale&) noexcept = default;
};

} // namespace rocks
