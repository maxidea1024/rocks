#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Renderer/VirtualShadowScreen.h>

namespace rocks::render {

class VirtualShadowMapList;
struct VirtualShadowInvalidation;

// 페이지 관리 한 번의 번호들이다(Docs/Design/VirtualShadows 3.5절 "화면이 여럿일 때"). 화면마다 한
// 번 실행하고 실행마다 번호가 하나씩 는다. 페이지의 나이를 이 번호로 센다.
struct VirtualShadowRunNumbers {
    uint32 run = 0;
    // 이 프레임과 지난 프레임의 첫 실행이다. run == frameFirst면 이 프레임의 첫 실행이다.
    uint32 frameFirst = 0;
    uint32 previousFrameFirst = 0;
    // 이 번호보다 전에 마지막으로 요청된 페이지는 놓는다.
    uint32 expired = 0;
};

// 실행 번호를 센다.
//
// 사용 예:
//   runs.BeginFrame(viewCount, maxPageAge);
//   for (화면마다) { const VirtualShadowRunNumbers numbers = runs.Next(); ... }
class VirtualShadowRunCounter {
public:
    // maxPageAge는 요청되지 않은 페이지를 남기는 프레임 수다.
    ROCKS_RENDERER_API void BeginFrame(uint32 viewCount, uint32 maxPageAge) noexcept;
    ROCKS_RENDERER_API VirtualShadowRunNumbers Next() noexcept;

private:
    uint32 last_ = 0;
    uint32 frameFirst_ = 0;
    uint32 previousFrameFirst_ = 0;
    uint32 keptRuns_ = 0;
};

// CPU가 정한 요청 하나다. 맵 하나의 mip 하나에서 페이지 사각형(끝을 포함)이다. mask로 거르는 맵이면
// 거친 페이지는 받는 곳 mask의 칸을 모두 켜고, 화소가 읽는 페이지는 읽을 칸을
// VirtualShadowCellMark로 따로 켠다.
struct VirtualShadowPageMark {
    uint32 map = 0;
    uint32 mip = 0;
    // 화소가 직접 읽는 페이지인가다. 거짓이면 거친 페이지다.
    bool detail = false;
    uint32 firstX = 0;
    uint32 firstY = 0;
    uint32 lastX = 0;
    uint32 lastY = 0;

    bool operator==(const VirtualShadowPageMark&) const noexcept = default;
};

// 페이지를 요청하지 않고 받는 곳 mask의 칸만 켜는 표시다(10.10절). GBuffer에 없는 표면(반투명)이
// 읽을 자리에 쓴다. 방향광 맵 하나에서 칸(16 texel, 맵 한 변에 1024개) 사각형(끝을 포함)이다.
// mask를 쓰지 않는 맵이면 아무 일도 하지 않는다.
struct VirtualShadowCellMark {
    uint32 map = 0;
    uint32 firstX = 0;
    uint32 firstY = 0;
    uint32 lastX = 0;
    uint32 lastY = 0;

    bool operator==(const VirtualShadowCellMark&) const noexcept = default;
};

// 페이지 관리 한 번의 입력이다. maps는 Finish한 목록이고 부르는 동안 살아 있어야 한다.
struct VirtualShadowPageRun {
    const VirtualShadowMapList* maps = nullptr;
    // 이 화면의 번호다. marks는 이 화면의 방향광과 지역 광원의 맵만 가리킨다.
    uint32 view = 0;
    Span<const VirtualShadowPageMark> marks;
    VirtualShadowRunNumbers numbers;
    uint32 frame = 0;
    // 프레임의 첫 실행만 본다. camera는 첫 화면의 카메라다(상자를 이 점에서 잰 float로 올린다).
    Span<const VirtualShadowInvalidation> invalidations = {};
    Vec3d camera = {};
    // 지난 페이지를 모두 다시 그린다(VirtualShadowPagesInputs::redrawAll). 프레임의 첫 실행만 본다.
    bool redrawAll = false;
    // 더 자세한 Polyte를 기다리는 페이지를 다시
    // 그리는가(VirtualShadowSettings::invalidateOnLodDelta)와, 지금까지 올라온 Polyte page의
    // 번호다(VirtualShadowPagesInputs::polyteRevision). 프레임의 첫 실행만 본다.
    bool invalidateOnLodDelta = false;
    uint32 polyteRevision = 0;
    // 받는 곳 mask의 칸이다. 이 화면의 방향광 맵만 가리킨다.
    Span<const VirtualShadowCellMark> cells = {};
    // 맵 자료를 만든 화면이다. 없는 페이지의 mask를 성긴 맵으로 옮길 때 넓히는 폭을 정한다.
    VirtualShadowScreen screen = {};
    // HZB의 텍스처를 막 만들었다. 지난 페이지의 HZB를 믿지 않는다(11.2절). 프레임의 첫 실행만 본다.
    bool resetHzb = false;
};

// 풀의 이어진 페이지들이다.
struct VirtualShadowPageWindow {
    uint32 first = 0;
    uint32 count = 0;
};

// 더 자세한 Polyte를 기다리는지 이번 프레임에 볼 페이지다(9.6절). serial은 프레임마다 하나씩 느는
// 번호(VirtualShadowMapList::Serial)다. 이어진 VirtualShadowLodTurns프레임이면 풀을 모두 본다.
ROCKS_RENDERER_API VirtualShadowPageWindow VirtualShadowLodWindowOf(uint32 poolPages,
                                                                    uint64 serial) noexcept;

// 풀의 가로 페이지 수다: 제곱근보다 작지 않은 2의 거듭제곱이고 128을 넘지 않는다(3.3절).
ROCKS_RENDERER_API uint32 VirtualShadowPoolRowPages(uint32 pageCount) noexcept;

} // namespace rocks::render
