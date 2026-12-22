#include <Renderer/RendererGpu.h>

#include "RendererMaterialDraw.h"

#include <Core/Diagnostics/Log.h>
#include <Renderer/PostColor.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>

// 렌더러가 view마다 톤 매핑 LUT의 입력을 잇는(Docs/Design/Renderer 51.8절 PP5a) 자리다.
namespace rocks::render {

namespace {

// 한 변이 height인 3D LUT를 펼친 크기인가다.
bool IsUnwrappedLut(IntVec2 size) noexcept {
    return size.y >= 2 && static_cast<int64>(size.x) == static_cast<int64>(size.y) * size.y;
}

} // namespace

Result<void> RendererGpu::PrepareColor(graphics::Device& device, const RenderHandleTable& handles,
                                       RenderGraph& graph, Array<ImportedTexture>& imported,
                                       const RenderViewResult& view, PostColorInputs& inputs,
                                       PostChainInputs& post) noexcept {
    inputs.settings = view.view.colorSettings;
    inputs.fade = view.view.fade;
    inputs.output = view.view.displayOutput;
    inputs.acesTables = &acesTables_;
    post.color = &inputs;
    const PostColorSettings& color = view.view.post.color;
    if (!view.view.postProcessing ||
        EffectiveTonemappingMethod(color, view.view.colorSettings) != TonemappingMethod::Filmic) {
        return Result<void>::Success();
    }

    const GradingLutSelection selection = SelectGradingLuts(color);
    inputs.neutralWeight = selection.neutralWeight;
    for (uint32 index = 0; index < selection.count; ++index) {
        const ColorGradingLut& lut = selection.luts[index];
        auto texture = ImportSettingTexture(device, handles, graph, imported, lut.texture);
        if (!texture) {
            return Result<void>::Failure(texture.Error());
        }

        SettingTexture found = texture.Value();
        if (found.reason == nullptr && !IsUnwrappedLut(found.size)) {
            found.reason = "is not a lookup table whose width is the square of its height";
        }

        RenderTextureRef& reported = colorLutsReported_[index];
        if (found.reason == nullptr) {
            PostColorLutTexture& target = inputs.luts[inputs.lutCount];
            target.texture = found.texture;
            target.height = static_cast<uint32>(found.size.y);
            target.weight = lut.weight;
            ++inputs.lutCount;
            if (reported == lut.texture) {
                reported = RenderTextureRef{};
            }

            continue;
        }

        inputs.neutralWeight += lut.weight;
        if (!(reported == lut.texture)) {
            reported = lut.texture;
            Log::Warning(LogRenderer,
                         "The color grading lookup texture {Slot} of view {Index} {Reason}; the "
                         "view is drawn without it",
                         index, view.view.id.slot.index, found.reason);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render
