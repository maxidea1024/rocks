#include "UiBlendPipelines.h"

#include <Core/Diagnostics/Log.h>

namespace rocks::ui::detail {

namespace {

constexpr LogCategory LogUiBlend{"UiRender"};

} // namespace

void UiBlendPipelines::Prepare(graphics::Device& device, render::ShaderSet& shaders,
                               graphics::PixelFormat format, PaintBlend blend, UiBlendSource source,
                               const UiPipelineStencil& stencil) noexcept {
    usize index = 0;
    if (!IndexOf(blend, source, stencil.mode, index)) {
        return;
    }

    Slot& slot = slots_[index];
    if (slot.failed || !slot.pipeline.IsNull()) {
        return;
    }

    auto created =
        DrawBatchRenderer::CreateBlendPipeline(device, shaders, format, blend, source, stencil);
    if (!created) {
        slot.failed = true;
        Log::Error(LogUiBlend,
                   "The UI pipeline for blend mode {Blend} on the {Format} target could not be "
                   "created ({Error}); these draws are skipped until the UI shaders are reloaded",
                   static_cast<uint32>(blend), graphics::PixelFormatName(format),
                   ErrorCodeName(created.Error()));
        return;
    }

    slot.pipeline = created.Value();
}

graphics::PipelineHandle UiBlendPipelines::Find(PaintBlend blend, UiBlendSource source,
                                                UiStencilMode stencil) const noexcept {
    usize index = 0;
    return IndexOf(blend, source, stencil, index) ? slots_[index].pipeline
                                                  : graphics::PipelineHandle{};
}

void UiBlendPipelines::Retire(graphics::Device& device) noexcept {
    for (Slot& slot : slots_) {
        if (!slot.pipeline.IsNull()) {
            device.Retire(slot.pipeline);
        }

        slot = {};
    }
}

bool UiBlendPipelines::IndexOf(PaintBlend blend, UiBlendSource source, UiStencilMode stencil,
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

    const auto blendIndex = static_cast<usize>(blend);
    const auto sourceIndex = static_cast<usize>(source);
    if (blendIndex >= PaintBlendCount || sourceIndex >= UiBlendSourceCount) {
        return false;
    }

    index = (blendIndex * UiBlendSourceCount + sourceIndex) * ModeCount + mode;
    return true;
}

} // namespace rocks::ui::detail
