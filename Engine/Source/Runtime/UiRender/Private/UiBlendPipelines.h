#pragma once

#include <Graphics/Device.h>
#include <RenderBase/ShaderSet.h>
#include <UiCore/PaintBlend.h>
#include <UiRender/DrawBatchRenderer.h>

namespace rocks::ui::detail {

// 기본(Translucent)이 아닌 섞는 방법의 파이프라인이다(Docs/Design/ScreenCanvas 5.3절). 대상 형식
// 하나의 것을 담고, 그 조합을 처음 그릴 때 만든다. 쓰지 않는 게임은 파이프라인을 만들지 않는다.
// 렌더 lane에서만 쓴다.
class UiBlendPipelines {
public:
    // 그리기 전에 부른다. 이미 있거나 전에 실패했으면 아무것도 하지 않는다. 만들지 못하면 Error를
    // 한 번 남기고, 셰이더를 바꿀 때까지 그 조합을 그리지 않는다.
    void Prepare(graphics::Device& device, render::ShaderSet& shaders, graphics::PixelFormat format,
                 PaintBlend blend, UiBlendSource source, const UiPipelineStencil& stencil) noexcept;
    // 준비한 파이프라인이다. 없으면 빈 handle이고 그 명령을 그리지 않는다.
    graphics::PipelineHandle Find(PaintBlend blend, UiBlendSource source,
                                  UiStencilMode stencil) const noexcept;
    // 모두 놓고 처음 상태로 돌아간다.
    void Retire(graphics::Device& device) noexcept;

private:
    // stencil 없음, Ignore, Equal이다.
    static constexpr usize ModeCount = 3;

    struct Slot {
        graphics::PipelineHandle pipeline{};
        bool failed = false;
    };

    static bool IndexOf(PaintBlend blend, UiBlendSource source, UiStencilMode stencil,
                        usize& index) noexcept;

    Slot slots_[PaintBlendCount * UiBlendSourceCount * ModeCount]{};
};

} // namespace rocks::ui::detail
