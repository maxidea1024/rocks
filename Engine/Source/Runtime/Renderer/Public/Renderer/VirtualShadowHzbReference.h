#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks::render {

// 막는 물체의 HZB(VirtualShadowBuildHzbCompute)의 CPU 기준 구현이다(Docs/Design/VirtualShadows
// 11.1절). 페이지마다 mip 다섯을 갖고, texel 하나는 자기가 덮는 풀의 texel 가운데 가장 먼(작은)
// 깊이다. 시험에만 쓴다.
//
// 사용 예:
//   VirtualShadowHzbReference hzb(allocator);
//   auto sized = hzb.Resize(poolPages);
//   hzb.Build(page, depths);               // 풀의 페이지 하나, 행부터 128 × 128개
//   const float furthest = hzb.At(page, 4, 1, 2);
class VirtualShadowHzbReference {
public:
    explicit VirtualShadowHzbReference(Allocator& allocator) noexcept : texels_(allocator) {
    }

    // 모든 페이지를 비운다(0). 오류: 할당 실패.
    ROCKS_RENDERER_API Result<void> Resize(uint32 pageCount) noexcept;

    // depths는 VirtualShadowPageTexels²개다.
    ROCKS_RENDERER_API void Build(uint32 page, Span<const float> depths) noexcept;

    // 페이지 안의 자리(x, y)다. mip 0에서 한 변이 VirtualShadowHzbPageTexels이고 mip마다 절반이다.
    ROCKS_RENDERER_API float At(uint32 page, uint32 mip, uint32 x, uint32 y) const noexcept;

private:
    Array<float> texels_;
};

} // namespace rocks::render
