#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/RenderHandle.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/PostShaderPass.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/VirtualShadowListCount.h>

namespace rocks::render {

class ShaderSet;

// 그림자의 목록이 넘쳐 물체가 빠진 페이지를 다시 그리게 한다(Docs/Design/VirtualShadows 9.6절).
// 그린 페이지는 여러 프레임 남으므로 목록을 늘린 뒤에도 빠진 그림자가 그대로 보인다. 넘친 것은
// GPU가 바로 버퍼에 적고, 페이지 관리가 그 프레임에 그린 층을 창 하나만큼씩 버린다. 규칙의 CPU
// 기준은 VirtualShadowRedrawReference다.
//
// 사용 예(렌더 lane, VirtualShadowPagesGpu가 갖는다):
//   auto begun = redraw.BeginFrame(frame, poolPages, frameNumber, reset);
//   ... 페이지 관리가 redraw.View()를 읽는다 ...
//   const VirtualShadowListCount counts[] = {{wordOfItems, itemCapacity}};
//   auto noted = redraw.Note(frame, counters, counts);   // 목록을 만든 뒤마다
//
// 스레드: 렌더 lane 전용이다.
class VirtualShadowRedrawGpu {
public:
    ROCKS_RENDERER_API explicit VirtualShadowRedrawGpu(Allocator& allocator) noexcept;
    VirtualShadowRedrawGpu(const VirtualShadowRedrawGpu&) = delete;
    VirtualShadowRedrawGpu& operator=(const VirtualShadowRedrawGpu&) = delete;

    // 셰이더를 연다. 오류: 이 장치의 셰이더 집합에 없으면 NotFound다.
    ROCKS_RENDERER_API Result<void> Open(ShaderSet& shaders) noexcept;

    // 이 프레임에 다시 그릴 페이지를 정한다. reset이면 페이지를 모두 버린 프레임이라 지난 것을
    // 잊는다. 버퍼가 없으면 새로 만든다(그때는 reset이 참이어야 한다). 오류: 열지 않았거나 페이지가
    // 없으면 InvalidArgument, 그 밖에는 그래프와 할당 오류다.
    ROCKS_RENDERER_API Result<void> BeginFrame(const SceneGpuFrame& frame, uint32 poolPages,
                                               uint32 frameNumber, bool reset) noexcept;

    // counters(raw)에 세어 둔 수 가운데 한도를 넘은 것이 있으면 이 프레임에 그린 페이지를 다음
    // 프레임부터 다시 그리게 한다. counts는 VirtualShadowOverflowLists개까지다. 그 목록을 만든
    // pass들 뒤에 부른다. 오류: BeginFrame 앞이거나 counts가 비었거나 너무 많으면 InvalidArgument,
    // 그 밖에는 그래프와 할당 오류다.
    ROCKS_RENDERER_API Result<void> Note(const SceneGpuFrame& frame, GraphBuffer counters,
                                         Span<const VirtualShadowListCount> counts) const noexcept;

    // 이 그래프에서 읽는 view다. BeginFrame 뒤에 쓴다.
    GraphBufferView View() const noexcept {
        return view_;
    }

    // 프레임 사이에 남는 버퍼다. 없으면 null이다.
    RenderHandle Handle() const noexcept {
        return handle_;
    }

    // 버퍼를 놓는다. 다음 BeginFrame이 새로 만든다.
    ROCKS_RENDERER_API void Release(Array<RenderHandle>& retired) noexcept;

private:
    Allocator* allocator_;
    PostShaderPass note_;
    PostShaderPass plan_;
    RenderHandle handle_;
    // 이 그래프의 것이다.
    GraphBuffer buffer_;
    GraphBufferView view_;
};

} // namespace rocks::render
