#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/RenderHandle.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/RayShadowLights.h>
#include <Renderer/RayShadowSettings.h>

// 잡음을 없앤 광선 추적 그림자의 지난 프레임이다(Docs/Design/RayScene 7.5.6절). 렌더 lane에서만
// 쓴다.
//
// 사용 예:
//   history.BeginFrame(handles, views, retired);          // 그래프를 기록하기 전
//   if (const RayShadowHistory* previous = history.Previous(view.id)) { ... import ... }
//   ... 이번 결과를 export해 history.Record(entry) ...
namespace rocks::render {

struct RenderViewResult;

// 신호의 층 하나가 어느 광원의 것인가다.
struct RayShadowHistoryLight {
    RenderLightId id;
    RenderLightKind kind = RenderLightKind::Point;
};

// 지난 프레임에 없던 광원의 층 번호다.
inline constexpr uint32 NoRayShadowHistoryLayer = NumericLimits<uint32>::Max();

// view 하나가 다음 프레임에 넘기는 것이다.
struct RayShadowHistory {
    ViewId view;
    // 표면(RG32Float)과 섞은 신호(RGBA16Float 배열)다.
    RenderHandle surface;
    RenderHandle signal;
    // signal의 층마다의 광원이다.
    RayShadowHistoryLight lights[RayShadowMaxLights];
    uint32 lightCount = 0;

    // light의 층이다. 없거나 종류가 바뀌었으면 NoRayShadowHistoryLayer다.
    ROCKS_RENDERER_API uint32 LayerOf(const RayShadowLight& light) const noexcept;
};

class ROCKS_RENDERER_API RayShadowHistoryList {
public:
    explicit RayShadowHistoryList(Allocator& allocator) noexcept
        : latest_(allocator), previous_(allocator) {
    }

    RayShadowHistoryList(const RayShadowHistoryList&) = delete;
    RayShadowHistoryList& operator=(const RayShadowHistoryList&) = delete;

    // 지난 프레임에 담은 것을 이번 프레임의 것으로 넘긴다. 이번에도 있고 이어지는(historyReset이
    // 아닌) view의, 텍스처가 모두 Ready인 것만 남긴다. handle은 모두 retired에 넣는다(이번
    // 그래프가 다 쓴 뒤 놓는다). 오류: 할당 실패(아무것도 바꾸지 않는다).
    Result<void> BeginFrame(const RenderHandleTable& handles, Span<const RenderViewResult> views,
                            Array<RenderHandle>& retired) noexcept;

    // 이번 프레임이 이어 쓸 것이다. 없으면 null이다.
    const RayShadowHistory* Previous(ViewId view) const noexcept;
    // 이번 프레임에 담은 것이다(시험·진단). 없으면 null이다.
    const RayShadowHistory* Latest(ViewId view) const noexcept;

    // 다음 프레임에 넘길 것을 담는다. view마다 한 번이다. 오류: 할당 실패(handle은 부른 쪽의
    // 것으로 남는다).
    Result<void> Record(const RayShadowHistory& history) noexcept;

    // 장면을 뺄 때 담은 handle을 모두 retired로 넘긴다.
    void Release(Array<RenderHandle>& retired) noexcept;

private:
    Array<RayShadowHistory> latest_;
    Array<RayShadowHistory> previous_;
};

} // namespace rocks::render
