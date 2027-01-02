#include "UiBlendPipelines.h"

#include <Core/Diagnostics/Log.h>

namespace rocks::ui::detail {

namespace {

constexpr LogCategory LogUiBlend{"UiRender"};

} // namespace

void UiBlendPipelines::Prepare(graphics::Device& device, render::ShaderSet& shaders,
                               const UiPipelineTarget& target, const UiBlendDraw& draw,
                               const UiPipelineStencil& stencil) noexcept {
    usize index = 0;
    if (!IndexOf(draw, stencil.mode, index)) {
        return;
    }

    Slot& slot = slots_[index];
    if (slot.failed || !slot.pipeline.IsNull()) {
        return;
    }

    auto created = draw.rounded
                       ? DrawBatchRenderer::CreateRoundedPicturePipeline(device, shaders, target,
                                                                         draw.source, stencil)
                       : DrawBatchRenderer::CreateBlendPipeline(device, shaders, target, draw.blend,
                                                                draw.source, stencil);
    if (!created) {
        slot.failed = true;
        Log::Error(LogUiBlend,
                   "The UI {Shape} pipeline for blend mode {Blend} and source {Source} on the "
                   "{Format} target could not be created ({Error}); these draws are skipped until "
                   "the UI shaders are reloaded",
                   draw.rounded ? StringView("rounded box") : StringView("box"),
                   static_cast<uint32>(draw.blend), static_cast<uint32>(draw.source),
                   graphics::PixelFormatName(target.format), ErrorCodeName(created.Error()));
        return;
    }

    slot.pipeline = created.Value();
}

graphics::PipelineHandle UiBlendPipelines::Find(const UiBlendDraw& draw,
                                                UiStencilMode stencil) const noexcept {
    usize index = 0;
    return IndexOf(draw, stencil, index) ? slots_[index].pipeline : graphics::PipelineHandle{};
}

bool UiBlendPipelines::HasFailed(const UiBlendDraw& draw, UiStencilMode stencil) const noexcept {
    usize index = 0;
    return !IndexOf(draw, stencil, index) || slots_[index].failed;
}

void UiBlendPipelines::Retire(graphics::Device& device) noexcept {
    for (Slot& slot : slots_) {
        if (!slot.pipeline.IsNull()) {
            device.Retire(slot.pipeline);
        }

        slot = {};
    }
}

bool UiBlendPipelines::IndexOf(const UiBlendDraw& draw, UiStencilMode stencil,
                               usize& index) noexcept {
    usize mode = 0;
    switch (stencil) {
    case UiStencilMode::None:
        break;
    case UiStencilMode::Ignore:
        mode = 1;
        break;
    case UiStencilMode::Equal:
        mode = 2;
        break;
    case UiStencilMode::WriteFirst:
    case UiStencilMode::WriteNext:
        return false;
    }

    const auto blendIndex = static_cast<usize>(draw.blend);
    const auto sourceIndex = static_cast<usize>(draw.source);
    if (blendIndex >= PaintBlendCount || sourceIndex >= UiBlendSourceCount ||
        (draw.rounded && draw.blend != PaintBlend::Translucent)) {
        return false;
    }

    const usize shape = draw.rounded ? usize{PaintBlendCount} : blendIndex;
    index = (shape * UiBlendSourceCount + sourceIndex) * ModeCount + mode;
    return true;
}

} // namespace rocks::ui::detail
