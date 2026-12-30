#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

// 가상 그림자의 페이지 표와 그 짝 버퍼들의 크기다(Docs/Design/VirtualShadows 3.2·3.3절). 맵은
// 자기의 가장 또렷한 mip부터의 칸만 갖는다. 그래서 멀리 있는 광원은 몇 칸이면 된다.
namespace rocks::render {

// 맵 하나가 버퍼마다 쓰는 칸 수다.
struct VirtualShadowMapCells {
    // 페이지 표(칸마다 uint 하나)다. 64의 배수로 맞춘 값이다.
    uint32 table = 0;
    // 페이지 플래그의 피라미드(칸마다 uint 하나)다. mip마다 자기 크기에서 1 × 1까지 줄인다.
    uint32 flags = 0;
    // 받는 곳 mask의 피라미드(칸마다 uint 둘)다. 방향광만 갖는다.
    uint32 mask = 0;

    ROCKS_RENDERER_API uint64 Bytes() const noexcept;
    bool operator==(const VirtualShadowMapCells&) const noexcept = default;
};

// 방향광의 단계 하나(mip 0만)의 칸 수다.
ROCKS_RENDERER_API VirtualShadowMapCells VirtualShadowClipmapCells() noexcept;

// 지역 광원의 맵 하나가 firstMip(0–7)부터 갖는 칸 수다.
ROCKS_RENDERER_API VirtualShadowMapCells VirtualShadowLocalCells(uint32 firstMip) noexcept;

// firstMip부터 갖는 맵에서 mip의 칸이 시작하는 자리다. 그 mip의 칸은 자리 + y · (128 >> mip) + x다.
// firstMip ≤ mip이어야 한다.
ROCKS_RENDERER_API uint32 VirtualShadowMipOffset(uint32 firstMip, uint32 mip) noexcept;

// 표를 받을 지역 광원 하나다.
struct VirtualShadowTableRequest {
    // 맵 수(spot 1, point와 rect 6)다.
    uint32 mapCount = 0;
    // 가장 또렷한 mip이다. 상한에 맞추려고 커질 수 있다.
    uint32 firstMip = 0;
    // 가장 가까운 카메라까지의 거리(cm)다. 먼 광원부터 낮춘다.
    double distance = 0.0;
};

// 표와 짝 버퍼의 상한(바이트)이다.
inline constexpr uint64 VirtualShadowTableBudgetBytes = uint64{48} << 20;

// 표의 크기가 budgetBytes를 넘으면 먼 광원부터 firstMip을 하나씩 올린다. 한 바퀴를 돌아도 넘으면
// 다시 먼 광원부터 돈다. 모두 마지막 mip이 되면 넘어도 멈춘다. fixedBytes는 방향광이 쓰는 몫이다.
//
// 낮춘 광원의 수를 돌려준다. 메모리가 모자라면 OutOfMemory이고 requests는 그대로다.
//
// 사용 예:
//   auto lowered = FitVirtualShadowTables(requests.View(), clipmapBytes,
//                                         VirtualShadowTableBudgetBytes, allocator);
ROCKS_RENDERER_API Result<uint32> FitVirtualShadowTables(Span<VirtualShadowTableRequest> requests,
                                                         uint64 fixedBytes, uint64 budgetBytes,
                                                         Allocator& allocator) noexcept;

} // namespace rocks::render
