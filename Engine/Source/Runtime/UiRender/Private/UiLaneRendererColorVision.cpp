#include <Core/Diagnostics/Log.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <UiRender/DrawBatchRenderer.h>
#include <UiRender/UiLaneRenderer.h>
#include <UiRender/UiShaderTypes.h>

// 창 색각 pass다(Docs/Design/Renderer 51.8.8절 — UE SlatePostProcessor ColorDeficiency).
namespace rocks::ui {

namespace {

constexpr LogCategory LogUiColorVision{"UiRender"};

TraceScopeName UiColorVisionName("UiColorVision");

// UiColorVision.rsf UiColorVisionConstants다.
struct ColorVisionConstants {
    Vec4 rows[3];
    Vec4 options;
};

// 창 형식이 부호화한 값을 그대로 담는지다: sRGB 짝이 있는데 sRGB가 아닌 형식(RGBA8Unorm 등)이다.
bool StoresEncodedColor(graphics::PixelFormat format) noexcept {
    const graphics::PixelFormatInfo& info = graphics::GetPixelFormatInfo(format);
    return !info.srgb && info.srgbPair != graphics::PixelFormat::Unknown;
}

} // namespace

void UiLaneRenderer::SetColorVision(const ColorVisionSettings& settings) noexcept {
    colorVision_ = settings;
}

const ColorVisionSettings& UiLaneRenderer::ColorVision() const noexcept {
    return colorVision_;
}

bool UiLaneRenderer::PrepareColorVisionPipeline(graphics::Device& device) noexcept {
    if (!colorVisionPipeline_.IsNull() || colorVisionFailed_) {
        return !colorVisionFailed_;
    }

    const auto fail = [this](const char* what, ErrorCode error) noexcept {
        colorVisionFailed_ = true;
        Log::Error(LogUiColorVision,
                   "The color vision {What} could not be created ({Error}); windows keep their "
                   "original colors until the UI shaders are reloaded",
                   what, ErrorCodeName(error));
        return false;
    };
    auto slot = UiPixelTextureSlot(*shaders_, UiColorVisionPixelType, UiColorVisionSourceName);
    if (!slot) {
        return fail("source slot", slot.Error());
    }

    auto created = DrawBatchRenderer::CreateColorVisionPipeline(device, *shaders_, format_);
    if (!created) {
        return fail("pipeline", created.Error());
    }

    colorVisionSlot_ = slot.Value();
    colorVisionPipeline_ = created.Value();
    return true;
}

void UiLaneRenderer::RetireColorVision(graphics::Device& device) noexcept {
    if (!colorVisionPipeline_.IsNull()) {
        device.Retire(colorVisionPipeline_);
        colorVisionPipeline_ = {};
    }

    colorVisionSlot_ = graphics::MaxResourceSlots;
    colorVisionFailed_ = false;
}

Result<void> UiLaneRenderer::AddColorVisionPass(render::RenderGraph& graph,
                                                graphics::Device& device,
                                                graphics::SwapChainHandle swapChain, uint32 width,
                                                uint32 height) noexcept {
    if (!ColorVisionChangesImage(colorVision_) || !PrepareColorVisionPipeline(device)) {
        return Result<void>::Success();
    }

    auto copy = PrepareBackdrop(device, width, height, format_);
    if (!copy) {
        if (colorVisionFailures_.FetchAdd<platform::MemoryOrder::Relaxed>(1) == 0) {
            Log::Error(LogUiColorVision,
                       "No {Width}x{Height} copy texture for the color vision pass ({Error}); the "
                       "window keeps its original colors. Later failures are only counted",
                       width, height, ErrorCodeName(copy.Error()));
        }

        return Result<void>::Success();
    }

    render::GraphPassAccesses accesses(graph);
    accesses.SwapChainTarget(swapChain, render::GraphLoadAction::Load);
    if (accesses.Error() != ErrorCode::None) {
        return Result<void>::Failure(accesses.Error());
    }

    const ColorVisionMatrix matrix = MakeColorVisionMatrix(colorVision_);
    ColorVisionConstants constants{};
    for (usize row = 0; row < 3; ++row) {
        constants.rows[row] = {matrix.m[row][0], matrix.m[row][1], matrix.m[row][2], 0.0f};
    }

    constants.options.x = StoresEncodedColor(format_) ? 1.0f : 0.0f;
    ++stats_.passesRecorded;
    auto added = graph.AddPass(
        UiColorVisionName, render::GraphPassKind::Raster, render::GraphPassFlags::HasSideEffects,
        accesses,
        [source = copy.Value(), pipeline = colorVisionPipeline_, slot = colorVisionSlot_, constants,
         width, height, failures = &colorVisionFailures_](render::GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            // 창 색을 사본으로 옮긴 뒤 같은 pass에서 그 사본을 읽어 창을 덮는다. 옮기지 못하면
            // 그리지 않는다(원래 색이 남는다).
            if (auto copied = commands.CopyPassTarget(source); !copied) {
                if (failures->FetchAdd<platform::MemoryOrder::Relaxed>(1) == 0) {
                    Log::Error(LogUiColorVision,
                               "The {Width}x{Height} window could not be copied for the color "
                               "vision pass ({Error}); it keeps its original colors. Later "
                               "failures are only counted",
                               width, height, ErrorCodeName(copied.Error()));
                }

                return;
            }

            commands.SetViewport(
                {0, 0, static_cast<float>(width), static_cast<float>(height), 0, 1});
            commands.SetScissor({0, 0, width, height});
            commands.SetPipeline(pipeline);
            (void)commands.SetDrawConstants(graphics::DrawConstantBytes(constants));
            commands.SetTexture(graphics::ShaderStage::Pixel, slot, source);
            render::DrawFullscreenTriangle(commands);
            // 다음 그래프가 같은 사본에 다시 쓴다. 읽기 묶음을 남기지 않는다(D3D11 SRV·RTV 겹침).
            commands.SetTexture(graphics::ShaderStage::Pixel, slot, {});
        });
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    ++stats_.colorVisionFrames;
    return Result<void>::Success();
}

} // namespace rocks::ui
