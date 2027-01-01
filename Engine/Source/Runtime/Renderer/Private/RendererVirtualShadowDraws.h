#pragma once

#include "RendererMeshDraw.h"

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/VirtualShadowMeshGpu.h>
#include <Renderer/VirtualShadowMeshInputs.h>
#include <Shared/VirtualShadowLayout.h>
#include <Shared/VirtualShadowMeshLayout.h>

namespace rocks {
class FrameArena;
}

// 가상 그림자에 그릴 보통 메시의 묶음을 그리기로 바꾼다(Docs/Design/VirtualShadows 5.5절).
// RendererGpu가 그림자 atlas와 같은 길로 묶음을 기록하고, 여기서 창 크기마다의 간접 그리기로 편다.
namespace rocks::render {

// 창 크기의 수다. 자리 번호는 묶음 번호 × 이 수 + 창 크기다.
inline constexpr uint32 VirtualShadowWindowSizeCount =
    virtual_shadow_layout::VirtualShadowMeshWindowSizes;

// 창 크기 size(작은 것부터)의 한 변(texel)이다.
constexpr uint32 VirtualShadowWindowTexels(uint32 size) noexcept {
    const uint32 pages = size == 0   ? virtual_shadow_layout::VirtualShadowSmallWindowPages
                         : size == 1 ? virtual_shadow_layout::VirtualShadowMiddleWindowPages
                                     : virtual_shadow_layout::VirtualShadowLargeWindowPages;
    return pages * virtual_shadow_layout::VirtualShadowPageTexels;
}

// first부터 pass가 같은 묶음이 이어지는 수다. first는 묶음의 수보다 작아야 한다.
ROCKS_RENDERER_API usize SamePassCount(Span<const InstanceBatch> batches, usize first) noexcept;

// 묶음마다의 틀을 out(묶음과 같은 수)에 적는다. draws는 기록한 그리기이고 DrawBatch::source가 묶음
// 번호다. 그리기가 없는 묶음은 인덱스 수가 0이라 GPU가 항목을 만들지 않는다.
ROCKS_RENDERER_API void MakeVirtualShadowTemplates(Span<const DrawBatch> draws,
                                                   Span<const InstanceBatch> batches,
                                                   Span<VirtualShadowMeshTemplate> out) noexcept;

// 그리기를 창 크기마다의 간접 그리기로 편다. viewport를 덜 바꾸도록 창 크기가 바깥 차례다. 결과는
// arena의 것이다. 오류: 할당 실패.
ROCKS_RENDERER_API Result<Span<const DrawBatch>>
ExpandVirtualShadowDraws(FrameArena& arena, Span<const DrawBatch> draws,
                         const VirtualShadowMeshList& list) noexcept;

} // namespace rocks::render
