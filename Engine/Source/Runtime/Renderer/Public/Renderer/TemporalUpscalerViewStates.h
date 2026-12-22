#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/PostSettings.h>
#include <RenderData/RenderIds.h>
#include <Renderer/TemporalUpscalerSelection.h>

// view마다 지난 프레임 temporal 업스케일러와 알린 Warning이다(Docs/Design/Renderer 50.5절 3·6 —
// UE view 상태 ThirdPartyTemporalUpscalerHistory를 이름으로 잇는 것과 같은 뜻). RendererGpu가
// 프레임마다 BeginFrame → view마다 Update → EndFrame으로 쓴다.
//
// 사용 예:
//   states.BeginFrame();
//   auto update = states.Update(view.id, resolution);
//   if (update.Value().warn) { Log::Warning(...); }
//   if (update.Value().retire) { adapter(update.Value().retireMethod)->RetireView(view.id); }
//   (void)states.EndFrame(retired);  // 이번 프레임에 없던 view의 어댑터 history를 놓는다
//
// 렌더러 스레드 하나에서 쓴다.
namespace rocks::render {

// Update 결과다.
struct TemporalUpscalerViewUpdate {
    // 이 (방식, 이유)를 처음 알린다(Warning 한 번).
    bool warn = false;
    // 지난 프레임 어댑터 방식이 바뀌었다 — retireMethod 어댑터의 RetireView(view)를 부른다.
    bool retire = false;
    TemporalUpscalerMethod retireMethod = TemporalUpscalerMethod::Builtin;
};

// EndFrame이 지운 view와 그 어댑터 방식이다.
struct TemporalUpscalerViewRetire {
    ViewId view;
    TemporalUpscalerMethod method = TemporalUpscalerMethod::Builtin;
};

class ROCKS_RENDERER_API TemporalUpscalerViewStates {
public:
    explicit TemporalUpscalerViewStates(Allocator& allocator) noexcept;

    // 프레임을 시작한다(모든 view를 이번 프레임 안 봄으로 둔다).
    void BeginFrame() noexcept;

    // view의 이번 프레임 고르기 결과를 적는다. requested는 post.temporalUpscaler, resolution은
    // ResolveTemporalUpscaler 결과다. 이유가 있으면 (requested, 이유)가 지난번 알린 것과 다를 때만
    // warn이고, 이유가 없으면 알림을 잊는다(다시 생기면 또 한 번). 한 프레임에 같은 view를 두 번
    // 부르면 InvalidArgument. 오류: 할당 실패.
    Result<TemporalUpscalerViewUpdate>
    Update(ViewId view, TemporalUpscalerMethod requested,
           const TemporalUpscalerResolution& resolution) noexcept;

    // 이번 프레임에 Update하지 않은 view를 지운다. 지운 view 중 어댑터 방식(≠ Builtin)이던 것을
    // retired에 담는다(retired는 먼저 비운다). 오류: 할당 실패(그래도 view는 지운다).
    Result<void> EndFrame(Array<TemporalUpscalerViewRetire>& retired) noexcept;

    // 모든 view를 잊는다(Close — 어댑터는 ReleaseAll로 놓는다).
    void Clear() noexcept;

    usize ViewCount() const noexcept {
        return entries_.Size();
    }

    // view의 지난 Update 방식이다(없으면 Builtin).
    TemporalUpscalerMethod MethodOf(ViewId view) const noexcept;

private:
    struct Entry {
        ViewId view;
        TemporalUpscalerMethod method = TemporalUpscalerMethod::Builtin;
        TemporalUpscalerMethod warnedMethod = TemporalUpscalerMethod::Builtin;
        TemporalUpscalerUnavailableReason warnedReason = TemporalUpscalerUnavailableReason::None;
        bool seen = false;
    };

    Entry* Find(ViewId view) noexcept;

    Array<Entry> entries_;
};

} // namespace rocks::render
