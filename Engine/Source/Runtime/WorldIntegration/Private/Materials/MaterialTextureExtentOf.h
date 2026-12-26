// 머티리얼 렌더 캐시 둘(에셋·런타임)이 같이 쓰는 텍스처 크기 계산이다(WorldIntegration 내부).
#pragma once

#include <GraphicsTypes/TextureDimension.h>
#include <RenderData/RenderMaterialDesc.h>
#include <WorldIntegration/Textures/TextureRenderInfo.h>

namespace rocks {

// 머티리얼의 텍스처 크기 노드가 읽을 값이다(RenderTextureExtent의 규칙). GPU 텍스처가 없으면
// (0, 0, 0)이다.
inline render::RenderTextureExtent
MaterialTextureExtentOf(const TextureRenderInfo& info) noexcept {
    if (info.handle.IsNull()) {
        return render::RenderTextureExtent{};
    }

    const bool volume = info.dimension == graphics::TextureDimension::Texture3D;
    const bool array = info.dimension == graphics::TextureDimension::Texture2DArray;
    return {info.width, info.height, volume ? info.depth : array ? info.slices : 1u};
}

} // namespace rocks
