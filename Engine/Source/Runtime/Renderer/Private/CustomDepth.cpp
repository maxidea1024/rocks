#include <Renderer/CustomDepth.h>

#include <RenderBase/PipelineStatePresets.h>
#include <Renderer/RenderView.h>

// custom depth·stencil의 CPU 규칙이다(Docs/Design/Renderer 51.9.5절 PP6b).
namespace rocks::render {

const char* ValidateCustomDepthSettings(const ViewCustomDepthSettings& settings) noexcept {
    if (settings.mode < 0 || settings.mode > MaxCustomDepthMode) {
        return "customDepthSettings.mode must be 0 to 3";
    }

    if (settings.order < 0 || settings.order > MaxCustomDepthOrder) {
        return "customDepthSettings.order must be 0 to 2";
    }

    return nullptr;
}

bool CustomDepthWritesStencil(const ViewCustomDepthSettings& settings) noexcept {
    return settings.mode == MaxCustomDepthMode;
}

bool CustomDepthBeforeBasePass(const ViewCustomDepthSettings& settings,
                               bool dbufferDecals) noexcept {
    return settings.order == 0 || (settings.order == MaxCustomDepthOrder && dbufferDecals);
}

graphics::DepthStencilState CustomDepthStencilState(const CustomDepthStencil& stencil) noexcept {
    graphics::DepthStencilState state = DepthReadWrite();
    if (!stencil.writes) {
        return state;
    }

    graphics::StencilFace face;
    face.compare = graphics::CompareFunction::Always;
    face.pass = graphics::StencilOperation::Replace;
    if (stencil.mask != RenderStencilMask::Default) {
        face.depthFail = graphics::StencilOperation::Replace;
    }

    state.stencilTest = true;
    // Mask1이 bit 0이다(열거 순서 — RenderCustomDepth.h).
    state.stencilWriteMask =
        stencil.mask < RenderStencilMask::Mask1
            ? static_cast<uint8>(255)
            : static_cast<uint8>(1u << (static_cast<uint32>(stencil.mask) -
                                        static_cast<uint32>(RenderStencilMask::Mask1)));
    state.front = face;
    state.back = face;
    return state;
}

void MakeCustomDepthViewConstants(const RenderView& view, const ViewConstants& scene,
                                  ViewConstants& out) noexcept {
    out = scene;
    out.msaaSampleCount = 1;
    if (view.customDepthSettings.temporalAaJitter || !view.temporalAA) {
        return;
    }

    out.translatedWorldToClip = ToShaderMatrix(view.translatedWorldToClipNoJitter);
    out.clipToTranslatedWorld = ToShaderMatrix(view.clipToTranslatedWorldNoJitter);
    out.viewToClip = ToShaderMatrix(view.viewToClipNoJitter);
    out.clipToView = ToShaderMatrix(view.clipToViewNoJitter);
    out.temporalAaParams = {0.0f, 1.0f, 0.0f, 0.0f};
}

} // namespace rocks::render
