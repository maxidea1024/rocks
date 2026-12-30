#include <UiRender/UiMaterialPass.h>
#include <RenderBase/PipelineStatePresets.h>

namespace rocks::ui {

namespace {

graphics::ColorTargetBlend MakeBlend(graphics::BlendFactor sourceColor,
                                     graphics::BlendFactor destinationColor,
                                     graphics::BlendFactor sourceAlpha,
                                     graphics::BlendFactor destinationAlpha) noexcept {
    graphics::ColorTargetBlend blend;
    blend.enable = true;
    blend.sourceColor = sourceColor;
    blend.destinationColor = destinationColor;
    blend.sourceAlpha = sourceAlpha;
    blend.destinationAlpha = destinationAlpha;
    return blend;
}

} // namespace

graphics::ColorTargetBlend UiMaterialBlend(BlendMode mode, UiMaterialTargetKind target) noexcept {
    using graphics::BlendFactor;
    const bool offscreen = target == UiMaterialTargetKind::Offscreen;
    switch (mode) {
    case BlendMode::Translucent:
        return render::AlphaBlend();
    case BlendMode::Additive:
        // 오프스크린은 대상 알파를 그대로 둔다(알파를 올리면 합성 때 뒤를 가린다 — 41.11절 10항).
        return offscreen ? MakeBlend(BlendFactor::One, BlendFactor::One, BlendFactor::Zero,
                                     BlendFactor::One)
                         : render::AdditiveBlend();
    case BlendMode::Modulate: {
        // UE TStaticBlendState<CW_RGB, BO_Add, BF_Zero, BF_SourceColor>다(대상 색 × 소스 색).
        graphics::ColorTargetBlend blend = MakeBlend(BlendFactor::Zero, BlendFactor::SourceColor,
                                                     BlendFactor::One, BlendFactor::Zero);
        blend.writeMask = graphics::ColorWriteMask::Red | graphics::ColorWriteMask::Green |
                          graphics::ColorWriteMask::Blue;
        return blend;
    }
    case BlendMode::AlphaComposite:
        return render::PremultipliedAlphaBlend();
    case BlendMode::AlphaHoldout:
        return MakeBlend(BlendFactor::Zero, BlendFactor::InverseSourceAlpha, BlendFactor::Zero,
                         BlendFactor::InverseSourceAlpha);
    case BlendMode::Opaque:
    case BlendMode::Masked:
    default:
        // 오프스크린은 정점 알파로 덮는 Translucent 식이다(블렌드 없이 쓰면 render opacity가
        // 알파에만 들어가 합성 때 과하게 밝다 — 41.11절 10항).
        return offscreen ? render::AlphaBlend() : render::OpaqueBlend();
    }
}

UiMaterialConstants MakeUiMaterialConstants(const Vec4& screen, uint32 width, uint32 height,
                                            const UiMaterialTime& time,
                                            const DrawCommand& command) noexcept {
    const float targetWidth = static_cast<float>(width);
    const float targetHeight = static_cast<float>(height);
    UiMaterialConstants constants{};
    constants.screen = screen;
    constants.target = {targetWidth, targetHeight, 1.0f / targetWidth, 1.0f / targetHeight};
    constants.time = {time.time, time.realTime, time.deltaTime, 0.0f};
    if (command.roundedBox) {
        constants.params = {0.0f, command.outlineWidth, command.roundedSize.x,
                            command.roundedSize.y};
        constants.radii = command.cornerRadius;
        constants.outline = command.outlineColor;
    }

    return constants;
}

render::RenderResourceState UiMaterialTextureState(const render::RenderHandleTable& handles,
                                                   render::RenderHandle texture) noexcept {
    auto state = handles.State(texture);
    return state ? state.Value() : render::RenderResourceState::Failed;
}

} // namespace rocks::ui
