#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>

namespace rocks::render {

class PostCanvasText;
struct VirtualTexturePoolStatistics;
struct VirtualTextureStatistics;

// 적는 풀의 최대 수다.
inline constexpr usize VirtualTextureStatisticsMaxPools = 8;

// 런타임 가상 텍스처의 통계를 화면에 적을 때 쓰는 값이다(Docs/Design/VirtualTexture 9.1.5절).
struct VirtualTextureStatisticsReport {
    // 설정(render.virtual_texture.enabled)과 장치가 허락하는가, 셰이더를 열었는가다. 하나라도
    // 거짓이면 처음 거짓인 것만 적는다.
    bool isEnabled = true;
    bool isSupported = true;
    bool hasShaders = true;
    // 이 장면의 가상 텍스처 수다.
    uint32 textures = 0;
    // 이 장면의 마지막 Update의 수다. null이면 0으로 적는다.
    const VirtualTextureStatistics* statistics = nullptr;
    // 덜 그린 채 보이는 페이지다.
    uint32 unfinishedPages = 0;
    // 없는 페이지가 나오지 않은 채 이어진 프레임과, 자리 잡았다고 보는 데 필요한 수다.
    uint32 cleanFrames = 0;
    uint32 cleanFramesNeeded = 1;
    bool isSettled = false;
    // 모든 장면이 함께 쓰는 풀이다. 앞의 VirtualTextureStatisticsMaxPools개면 된다. poolCount는
    // 모두의 수다.
    Span<const VirtualTexturePoolStatistics> pools;
    usize poolCount = 0;
};

// report를 크기가 size인 화면의 오른쪽 위에 적고 더한 줄 수를 돌려준다. 주의할 줄(만들지 못한
// 페이지, 풀이 모자라 흐려진 것)은 주황이다. 화면이 좁으면 왼쪽 끝에 붙인다. 적지 않은 풀이 있으면
// 그 수를 적는다.
//
// 사용 예:
//   PostCanvasText text;
//   (void)AddVirtualTextureStatisticsText(text, view.renderSize, report);
//   post.overlayText = &text;
ROCKS_RENDERER_API uint32 AddVirtualTextureStatisticsText(
    PostCanvasText& canvas, IntVec2 size, const VirtualTextureStatisticsReport& report) noexcept;

} // namespace rocks::render
