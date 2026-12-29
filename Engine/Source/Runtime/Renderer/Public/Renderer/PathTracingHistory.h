#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/RenderHandle.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/PathTracing.h>

// view마다 쌓고 있는 경로 추적 그림이다(Docs/Design/RayScene 10.7절). 표본을 다 모은 그림은 새로
// 그리지 않고 계속 쓰므로, 다른 이력과 달리 프레임마다 놓지 않는다. 렌더 lane에서만 쓴다.
//
// 사용 예:
//   history.BeginFrame(handles, views, retired);          // 그래프를 기록하기 전
//   if (PathTracingHistory* previous = history.Find(view.id)) { ... import ... }
//   ... 새 그림을 export해 history.Record(entry, retired) ...
namespace rocks::render {

struct RenderViewResult;

struct PathTracingHistory {
    ViewId view;
    // 색의 평균과 덮인 비율, 배경의 투과(rgb)와 가장 가까운 device 깊이다. 둘 다 RGBA32Float이고
    // 크기는 view 사각형과 같다.
    RenderHandle color;
    RenderHandle background;
    // 적응 표본의 통계다(RGBA32Float, mip PathTracingStatsMips개 — RayScene 11.4절). 적응 표본이
    // 아니면 null이다.
    RenderHandle stats;
    // 잡음 제거의 안내 그림 둘(색, world 법선)이다(RGBA32Float — 11.5절). 잡음 제거기가 없으면
    // null이다.
    RenderHandle albedo;
    RenderHandle normal;
    // 다 쌓은 뒤 잡음을 없앤 그림이다. 아직 없애지 않았으면 null이다. 실패했으면 denoiseFailed가
    // 참이고, 새로 쌓을 때까지 다시 하지 않는다.
    RenderHandle denoised;
    bool denoiseFailed = false;
    // 카메라의 매질이다(PathTracingStartMediumBytes — 10.14.4절). 유리도 물도 없는 장면이면
    // null이다.
    RenderHandle medium;
    // 첫 표본이 만든 하늘의 테이블과 그 단계 수다(RayScene 11.1.1절). 하늘을 광원처럼 고르지 않으면
    // null이고 0이다.
    RenderHandle skyTable;
    uint32 skyLevels = 0;
    // 첫 표본이 만든 구름 맵이다(RayScene 13.9절). 구름을 걷지 않으면 null이다.
    RenderHandle cloudMap;
    PathTracingAccumulation accumulation;
};

class ROCKS_RENDERER_API PathTracingHistoryList {
public:
    explicit PathTracingHistoryList(Allocator& allocator) noexcept : entries_(allocator) {
    }

    PathTracingHistoryList(const PathTracingHistoryList&) = delete;
    PathTracingHistoryList& operator=(const PathTracingHistoryList&) = delete;

    // 이번에 없거나 이어지지 않는(historyReset) view와, 담은 자원이 Ready가 아닌 것을 버린다. 버린
    // handle은 retired에 넣는다. 오류: 할당 실패(아무것도 바꾸지 않는다).
    Result<void> BeginFrame(const RenderHandleTable& handles, Span<const RenderViewResult> views,
                            Array<RenderHandle>& retired) noexcept;

    // 없으면 null이다. Record와 BeginFrame, Release를 부르면 무효다.
    PathTracingHistory* Find(ViewId view) noexcept;

    // view의 그림을 바꾼다. 전의 handle은 retired에 넣는다(이번 그래프가 다 읽은 뒤 놓는다).
    // medium과 skyTable, cloudMap은 전과 같은 handle이어도 된다. 오류: 할당 실패(새 handle은 부른
    // 쪽의 것으로 남는다).
    Result<void> Record(const PathTracingHistory& history, Array<RenderHandle>& retired) noexcept;

    // 장면을 뺄 때 담은 handle을 모두 retired로 넘긴다.
    void Release(Array<RenderHandle>& retired) noexcept;

private:
    Array<PathTracingHistory> entries_;
};

} // namespace rocks::render
