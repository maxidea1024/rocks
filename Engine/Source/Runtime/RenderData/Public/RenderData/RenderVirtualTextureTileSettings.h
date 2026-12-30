#pragma once

#include <Base/Types.h>
#include <RenderData/RenderVirtualTextureVolumeDesc.h>

namespace rocks::render {

// 런타임 가상 텍스처의 설정(render.virtual_texture.*) 가운데 타일 수를 정하는 것이다. 렌더러가
// 가상 텍스처를 만들 때와 게임 lane이 페이지에 필요한 텍스처의 크기를 구할 때 같은 값을
// 쓴다(Docs/Design/TextureStreaming 5.10.6절).
struct RenderVirtualTextureTileSettings {
    // 거짓이면 가상 텍스처를 만들지 않는다.
    bool enabled = true;
    // 볼륨의 scalabilityGroup마다 긴 축의 타일 수(log2)에 더하는 값이다.
    int32 tileCountBias[VirtualTextureScalabilityGroupCount] = {};

    // 볼륨에 더할 값이다. 그룹이 없으면 0이다.
    int32 TileCountBias(uint8 scalabilityGroup) const noexcept {
        return scalabilityGroup < VirtualTextureScalabilityGroupCount
                   ? tileCountBias[scalabilityGroup]
                   : 0;
    }

    bool operator==(const RenderVirtualTextureTileSettings&) const noexcept = default;
};

} // namespace rocks::render
