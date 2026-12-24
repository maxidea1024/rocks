#include "../Core/MakeWidgetElement.h"
#include <UiWidget/Effects/OffscreenLayerWidget.h>
#include <Core/Move.h>
#include <UiFramework/Effects/OffscreenLayer.h>

namespace rocks::ui {

OffscreenLayerWidget::OffscreenLayerWidget(Allocator& allocator) noexcept
    : ContentWidget(allocator) {
}

Result<void> OffscreenLayerWidget::SetEffectTint(LinearColor tint) noexcept {
    if (!tint.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    effectTint_ = tint;
    if (auto live = CachedElement()) {
        ReapplyProperties(*live);
    }

    return Result<void>::Success();
}

Result<SharedPtr<Element>> OffscreenLayerWidget::CreatePanel(Allocator& allocator) noexcept {
    return MakeWidgetElement<OffscreenLayer>(allocator);
}

Result<void> OffscreenLayerWidget::SetPhase(uint32 phase, uint32 count) noexcept {
    if (count == 0 || phase >= count) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    phase_ = phase;
    phaseCount_ = count;
    if (auto live = CachedElement()) {
        ReapplyProperties(*live);
    }

    return Result<void>::Success();
}

void OffscreenLayerWidget::SetRetainRendering(bool retain) noexcept {
    retainRendering_ = retain;
    if (auto live = CachedElement()) {
        ReapplyProperties(*live);
    }
}

bool OffscreenLayerWidget::IsRetainRendering() const noexcept {
    return retainRendering_;
}

void OffscreenLayerWidget::SetRenderRules(bool onPhase, bool onInvalidation) noexcept {
    renderOnPhase_ = onPhase;
    renderOnInvalidation_ = onInvalidation;
    if (auto live = CachedElement()) {
        ReapplyProperties(*live);
    }
}

bool OffscreenLayerWidget::RendersOnPhase() const noexcept {
    return renderOnPhase_;
}

bool OffscreenLayerWidget::RendersOnInvalidation() const noexcept {
    return renderOnInvalidation_;
}

void OffscreenLayerWidget::RequestRender() noexcept {
    if (auto live = CachedElement()) {
        StaticElementCast<OffscreenLayer>(*live).RequestRender();
    }
}

void OffscreenLayerWidget::SetEffectMaterial(SharedPtr<MaterialBrush> brush) noexcept {
    effectMaterial_ = Move(brush);
    if (auto live = CachedElement()) {
        ReapplyProperties(*live);
    }
}

const SharedPtr<MaterialBrush>& OffscreenLayerWidget::GetEffectMaterial() const noexcept {
    return effectMaterial_;
}

void OffscreenLayerWidget::SetTextureParameter(Name parameter) noexcept {
    effectTextureParameter_ = parameter;
    if (auto live = CachedElement()) {
        ReapplyProperties(*live);
    }
}

Name OffscreenLayerWidget::GetTextureParameter() const noexcept {
    return effectTextureParameter_;
}

SharedPtr<MaterialBrush> OffscreenLayerWidget::AnimatedMaterial() const noexcept {
    return effectMaterial_;
}

void OffscreenLayerWidget::ApplyProperties(Element& element, PropertyApplyReport& report) noexcept {
    auto& native = StaticElementCast<OffscreenLayer>(element);
    report.Check("effectTint", native.SetEffectTint(effectTint_));
    report.Check("phase", native.SetPhase(phase_, phaseCount_));
    native.SetRetainRendering(retainRendering_);
    native.SetRenderRules(renderOnPhase_, renderOnInvalidation_);
    // 같은 값이면 요소가 아무것도 하지 않는다(tint·phase 때마다 다시 넣어도 갱신·진단이 없다 —
    // Docs/Design/UiToolkit 41.14절 2항).
    native.SetTextureParameter(effectTextureParameter_);
    native.SetEffectMaterial(effectMaterial_);
}

} // namespace rocks::ui
