#pragma once

#include <Base/Types.h>
#include <Core/Math/Shapes.h>
#include <Core/Memory/SharedPtr.h>
#include <RenderData/RenderIds.h>
#include <RenderData/VirtualTexturePreloadSource.h>

namespace rocks::render {

// 가상 텍스처를 다시 그리는 차례다(UE EVTInvalidatePriority).
enum class VirtualTextureInvalidatePriority : uint8 {
    Normal,
    // 보통인 것보다 먼저 그린다. 넓은 범위에 쓰면 뜻이 없다.
    High
};

inline constexpr uint32 VirtualTextureInvalidatePriorityCount = 2;

// 볼륨의 가상 텍스처에서 world에 닿는 페이지를 다시 그린다(Docs/Design/VirtualTexture 8.3절).
struct RenderVirtualTextureInvalidate {
    RenderVirtualTextureVolumeId volume;
    // 세계 상자다. everything이면 읽지 않는다.
    Box<double> world;
    bool everything = false;
    VirtualTextureInvalidatePriority priority = VirtualTextureInvalidatePriority::Normal;
};

// 볼륨의 가상 텍스처에서 world를 덮는 level의 페이지를 미리 만든다(8.4절).
struct RenderVirtualTexturePreload {
    RenderVirtualTextureVolumeId volume;
    Box<double> world;
    uint32 level = 0;
    // null이 아니다. 렌더러가 결과를 적는다.
    SharedPtr<VirtualTexturePreloadSource> source;
};

} // namespace rocks::render
