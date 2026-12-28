#pragma once

#include <Base/Types.h>
#include <Core/Math/Shapes.h>
#include <Core/Memory/SharedPtr.h>
#include <RenderData/RenderIds.h>
#include <RenderData/VirtualTexturePreloadSource.h>

namespace rocks::render {

// 렌더러가 받은 미리 부르기 하나다(Docs/Design/VirtualTexture 8.4절). 버리면 NotFound로 실패한다.
struct VirtualTexturePreloadRequest {
    RenderVirtualTextureId texture;
    // 세계 상자다.
    Box<double> world;
    uint32 level = 0;
    // null이 아니다.
    SharedPtr<VirtualTexturePreloadSource> source;
};

} // namespace rocks::render
