#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/RenderHandle.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/LayeredClosureLimit.h>
#include <Renderer/RadiaProbeLayout.h>
#include <Renderer/RadiaTranslucencyLayout.h>

// 화면 probe와 확산 간접광, 반사, 반투명 볼륨의 지난 프레임이다(Docs/Design/Renderer 37.5m절
// 6·37.5o절 3·37.5p절 3). 렌더 lane에서만 쓴다.
//
// 사용 예:
//   history.BeginFrame(handles, views, retired);          // 그래프를 기록하기 전
//   if (const RadiaGatherHistory* previous = history.Previous(view.id)) { ... import ... }
//   ... 이번 결과를 export해 history.Record(entry) ...
namespace rocks::render {

struct RenderViewResult;

// 여러 겹 화소에서 둘째부터의 closure 하나가 다음 프레임에 넘기는 텍스처들이다(LayeredSurface
// 14.4절). 구하지 않은 것은 null이다.
struct RadiaClosureHistory {
    RenderHandle gather;
    RenderHandle reflection;
    RenderHandle reflectionFrames;
};

// 첫 closure의 것은 view의 것(RadiaGatherHistory::gather, reflection, reflectionFrames)이다.
inline constexpr uint32 RadiaClosureHistoryCount = LayeredClosureLimit - 1;

// view 하나가 다음 프레임에 넘기는 텍스처들이다. probe의 둘은 확산 간접광을 Radia가 구한 view만,
// gather는 광선 추적 GI의 view에도 있다. 광선 추적 반사만 그린 view(RayScene 9.2.4절)는 셋 다
// null이다.
struct RadiaGatherHistory {
    ViewId view;
    RenderHandle probePosition;
    RenderHandle probeRadiance;
    RenderHandle gather;
    RenderHandle sceneDepth;
    // 추적한 반사(RadiaReflectionTargets::accumulated·frames)다. 추적하지 않은 view는 null이다.
    RenderHandle reflection;
    RenderHandle reflectionFrames;
    // 칸 i가 closure i + 1의 것이다.
    RadiaClosureHistory closures[RadiaClosureHistoryCount];
    // 앞층의 반사(37.5r절 — 위와 같은 둘)와 그 층의 선형 깊이다. 앞층이 없던 view는 null이다.
    RenderHandle frontLayerReflection;
    RenderHandle frontLayerFrames;
    RenderHandle frontLayerDepth;
    // 누적한 간접광 볼륨(RadiaTranslucencyTargets::accumulated)과 그 배치다. 누적하지 않은 view는
    // null이다. 배치가 다르면 쓰지 못한다.
    RenderHandle translucency;
    // 광선 추적 GI가 광선마다 남긴 표본 둘이다(RayTracedGiTargets::samples·radiance — RayScene
    // 9.3.5절). 다른 방식의 view는 null이다.
    RenderHandle rayTracedGiSamples;
    RenderHandle rayTracedGiRadiance;
    RadiaTranslucencyLayout translucencyLayout;
    // 반사와 광선 추적 GI의 표본에 곱해 둔 노출이다.
    float preExposure = 1.0f;
    // 이 텍스처들을 만든 프레임의 번호다(SceneGpuFrame::number).
    uint64 frameNumber = 0;
    // probe의 배치다. 이번 배치와 다르면 probe의 것은 쓰지 못한다(간접광과 깊이는 화면 UV로
    // 읽으므로 크기가 달라도 쓴다).
    RadiaProbeLayout layout;
    // gather에 짧은 거리 AO의 칸이 있다(37.5n절 7).
    bool occlusion = false;
    // gather에 거친 반사의 칸이 있다(37.5o절 4 — GBuffer가 있던 view).
    bool roughReflection = false;
};

class ROCKS_RENDERER_API RadiaGatherHistoryList {
public:
    explicit RadiaGatherHistoryList(Allocator& allocator) noexcept
        : latest_(allocator), previous_(allocator) {
    }

    RadiaGatherHistoryList(const RadiaGatherHistoryList&) = delete;
    RadiaGatherHistoryList& operator=(const RadiaGatherHistoryList&) = delete;

    // 지난 프레임에 담은 것을 이번 프레임의 것으로 넘긴다. 이번에도 있고 이어지는(historyReset이
    // 아닌) view의, 텍스처가 모두 Ready인 것만 남긴다. handle은 모두 retired에 넣는다(이번
    // 그래프가 다 쓴 뒤 놓는다). 오류: 할당 실패(아무것도 바꾸지 않는다).
    Result<void> BeginFrame(const RenderHandleTable& handles, Span<const RenderViewResult> views,
                            Array<RenderHandle>& retired) noexcept;

    // 이번 프레임이 이어 쓸 것이다. 없으면 null이다.
    const RadiaGatherHistory* Previous(ViewId view) const noexcept;
    // 이번 프레임에 담은 것이다(시험·진단). 없으면 null이다.
    const RadiaGatherHistory* Latest(ViewId view) const noexcept;

    // 다음 프레임에 넘길 것을 담는다. view마다 한 번이다. 오류: 할당 실패(handle은 부른 쪽의
    // 것으로 남는다).
    Result<void> Record(const RadiaGatherHistory& history) noexcept;

    // 장면을 뺄 때 담은 handle을 모두 retired로 넘긴다.
    void Release(Array<RenderHandle>& retired) noexcept;

private:
    Array<RadiaGatherHistory> latest_;
    Array<RadiaGatherHistory> previous_;
};

} // namespace rocks::render
