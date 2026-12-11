#include <UiFramework/Effects/OffscreenLayer.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Materials/MaterialBrush.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogOffscreenLayer{"UiFramework.OffscreenLayer"};

const char* BlendModeLabel(BlendMode blend) noexcept {
    switch (blend) {
    case BlendMode::Opaque:
        return "Opaque";
    case BlendMode::Masked:
        return "Masked";
    case BlendMode::Translucent:
        return "Translucent";
    case BlendMode::Additive:
        return "Additive";
    case BlendMode::Modulate:
        return "Modulate";
    case BlendMode::AlphaComposite:
        return "AlphaComposite";
    case BlendMode::AlphaHoldout:
        return "AlphaHoldout";
    case BlendMode::TranslucentColoredTransmittance:
        return "TranslucentColoredTransmittance";
    }

    return "Unknown";
}

} // namespace

Result<void> OffscreenLayer::Construct(Args&& args) noexcept {
    auto phase = SetPhase(args.phase, args.phaseCount);
    if (!phase) {
        return phase;
    }

    auto tinted = SetEffectTint(args.effectTint);
    if (!tinted) {
        return tinted;
    }

    SetTextureParameter(args.textureParameter);
    SetEffectMaterial(Move(args.effectMaterial));

    return args.content.AttachTo(*this);
}

WidgetSurface* OffscreenLayer::GetWidgetSurface() noexcept {
    return this;
}

WidgetSurfaceKind OffscreenLayer::SurfaceKind() const noexcept {
    return WidgetSurfaceKind::RetainedContent;
}

bool OffscreenLayer::WantsManagedSurface() const noexcept {
    return true;
}

SlotHandle OffscreenLayer::ManagedSurface() const noexcept {
    return retained_;
}

void OffscreenLayer::SetManagedSurface(SlotHandle texture) noexcept {
    SetRetainedTexture(texture);
}

OffscreenLayer::OffscreenLayer(Allocator& allocator) noexcept
    : SizeBox(allocator), contentCache_(allocator) {
}

OffscreenLayer::~OffscreenLayer() noexcept {
    // 위젯이 brush를 쥔 채 요소만 사라지면 SurfaceRecorder는 죽은 요소에 표면을 빼지 않는다 —
    // 해제될 표면 id를 칸에 남기지 않는다(41.14절 3항). 요소는 게임 lane에서 소멸한다(요소 트리
    // 규칙) — UpdateMaterial을 그 lane에서 부른다.
    ReleaseEffectSlot();
}

Result<void> OffscreenLayer::TryAddChild(const SharedPtr<Element>& child) noexcept {
    auto added = SizeBox::TryAddChild(child);
    if (added) {
        contentCache_.Reset();
        RequestRender();
    }

    return added;
}

bool OffscreenLayer::RemoveChild(Element& child) noexcept {
    if (!SizeBox::RemoveChild(child)) {
        return false;
    }

    contentCache_.Reset();
    RequestRender();
    return true;
}

Result<void> OffscreenLayer::SetPhase(uint32 phase, uint32 count) noexcept {
    if (count == 0 || phase >= count) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    phase_ = phase;
    phaseCount_ = count;
    return Result<void>::Success();
}

bool OffscreenLayer::NeedsCapture(uint64 frame) const noexcept {
    return requested_ || frame % phaseCount_ == phase_;
}

Result<void> OffscreenLayer::SetEffectTint(LinearColor tint) noexcept {
    if (!tint.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (effectTint_ != tint) {
        effectTint_ = tint;
        InvalidatePaint();
    }

    return Result<void>::Success();
}

void OffscreenLayer::RequestRender() noexcept {
    requested_ = true;
}

void OffscreenLayer::SetRetainedTexture(SlotHandle texture) noexcept {
    requested_ = texture.IsNull();
    if (retained_ != texture) {
        retained_ = texture;
        // 표면 해제는 SurfaceRecorder가 ReleaseTexture보다 먼저 부르므로 칸이 먼저 비워진다.
        BindEffect();
        InvalidatePaintPlan();
    }
}

void OffscreenLayer::SetEffectMaterial(SharedPtr<MaterialBrush> brush) noexcept {
    if (brush.Get() == effect_.Get()) {
        return;
    }

    ReleaseEffectSlot();
    effect_ = Move(brush);
    effectBound_ = false;
    effectSlotValid_ = false;
    bindError_ = ErrorCode::None;
    if (effect_) {
        ReportBlend();
        BindEffect();
    }

    InvalidatePaint();
}

void OffscreenLayer::SetTextureParameter(Name parameter) noexcept {
    if (parameter == textureParameter_) {
        return;
    }

    ReleaseEffectSlot();
    textureParameter_ = parameter;
    effectBound_ = false;
    effectSlotValid_ = false;
    bindError_ = ErrorCode::None;
    BindEffect();
    InvalidatePaint();
}

Result<uint32> OffscreenLayer::FindEffectSlot(const MaterialBrush& brush,
                                              uint32& count) const noexcept {
    count = 0;
    if (!textureParameter_.IsNone()) {
        auto found = brush.FindSlot(textureParameter_);
        if (!found) {
            return found;
        }

        auto type = brush.Instance().SlotType(found.Value());
        if (!type) {
            return Result<uint32>::Failure(type.Error());
        }

        if (type.Value() != material::MaterialParameterType::Texture) {
            return Result<uint32>::Failure(ErrorCode::TypeMismatch);
        }

        return found;
    }

    // 이름이 없으면 Global Texture 파라미터가 하나뿐일 때 그것이다(UE 기본 이름 "Texture"를
    // 대신한다).
    const auto parameters = brush.Instance().Parameters();
    uint32 found = 0;
    for (usize index = 0; index < parameters.Size(); ++index) {
        if (parameters[index].key.scope.kind == material::ParameterScopeKind::Global &&
            parameters[index].type == material::MaterialParameterType::Texture) {
            ++count;
            found = static_cast<uint32>(index);
        }
    }

    if (count == 0) {
        return Result<uint32>::Failure(ErrorCode::NotFound);
    }

    if (count > 1) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<uint32>::Success(found);
}

void OffscreenLayer::BindEffect() noexcept {
    if (!effect_) {
        return;
    }

    MaterialBrush& brush = *effect_;
    if (!effectSlotValid_) {
        uint32 count = 0;
        auto slot = FindEffectSlot(brush, count);
        if (!slot) {
            // 진단은 그리기 때 한다 — 이름을 곧 줄 수 있다(41.14절 3항).
            effectBound_ = false;
            bindError_ = slot.Error();
            bindCount_ = count;
            return;
        }

        effectSlot_ = slot.Value();
        effectSlotValid_ = true;
        bindError_ = ErrorCode::None;
    }

    // 값이 인스턴스에 들어가면 연결 성공이다 — 보내기 실패는 다음 설정·Resend가 다시 보낸다(41.14절
    // 3항). 렌더러가 죽었으면 그리기가 효과 없이 합성한다.
    auto set = brush.SetTexture(effectSlot_, retained_);
    auto now = brush.GetTexture(effectSlot_);
    effectBound_ = now && now.Value() == retained_;
    if (effectBound_) {
        boundTexture_ = retained_;
    }

    if (!set && set.Error() != ErrorCode::Destroyed &&
        sendReportedBrush_.Lock().Get() != effect_.Get()) {
        sendReportedBrush_ = effect_;
        Log::Warning(LogOffscreenLayer,
                     "Offscreen layer effect material {Index}:{Generation} could not take the "
                     "retained surface ({Error}); {State}",
                     effect_->Id().index, effect_->Id().generation, ErrorCodeName(set.Error()),
                     effectBound_ ? "the value is kept and sent with the next update"
                                  : "compositing the surface without the effect");
    }
}

void OffscreenLayer::ReleaseEffectSlot() noexcept {
    // 새 연결은 빈 기록에서 시작한다(어느 경로로 나가도).
    const SlotHandle bound = boundTexture_;
    boundTexture_ = {};
    if (!effect_ || !effectSlotValid_ || bound.IsNull() || !effect_->IsRendererAlive()) {
        return;
    }

    // 사용자가 그 칸에 넣은 다른 텍스처는 지우지 않는다.
    auto now = effect_->GetTexture(effectSlot_);
    if (now && now.Value() == bound) {
        (void)effect_->SetTexture(effectSlot_, NoUiTexture);
    }
}

void OffscreenLayer::ReportBindFailure() const noexcept {
    if (bindReportedBrush_.Lock().Get() == effect_.Get() &&
        bindReportedName_ == textureParameter_) {
        return;
    }

    bindReportedBrush_ = effect_;
    bindReportedName_ = textureParameter_;
    if (textureParameter_.IsNone()) {
        Log::Warning(LogOffscreenLayer,
                     "Offscreen layer effect material {Index}:{Generation} has {Count} global "
                     "texture parameters; name one with SetTextureParameter (compositing the "
                     "surface without the effect)",
                     effect_->Id().index, effect_->Id().generation, bindCount_);
        return;
    }

    Log::Warning(LogOffscreenLayer,
                 "Offscreen layer effect material {Index}:{Generation} has no texture parameter "
                 "with the given name ({Error}); compositing the surface without the effect",
                 effect_->Id().index, effect_->Id().generation, ErrorCodeName(bindError_));
}

void OffscreenLayer::ReportBlend() noexcept {
    auto blend = effect_->GetBlendMode();
    if (!blend || blend.Value() == BlendMode::AlphaComposite ||
        blendReportedBrush_.Lock().Get() == effect_.Get()) {
        return;
    }

    blendReportedBrush_ = effect_;
    Log::Warning(LogOffscreenLayer,
                 "Offscreen layer effect material {Index}:{Generation} uses blend {Blend}; the "
                 "retained surface is premultiplied, so use AlphaComposite (drawing it anyway)",
                 effect_->Id().index, effect_->Id().generation, BlendModeLabel(blend.Value()));
}

Span<const SharedPtr<Element>> OffscreenLayer::PaintChildren() const noexcept {
    return retained_.IsNull() ? ActiveChildren() : Span<const SharedPtr<Element>>{};
}

Span<const SharedPtr<Element>> OffscreenLayer::HitTestChildren() const noexcept {
    return ActiveChildren();
}

Result<void> OffscreenLayer::RecordContent(PaintList& output) const noexcept {
    const auto* child = ChildAt(0);
    if (!child) {
        return Result<void>::Success();
    }

    AffineTransform2D inverse;
    if (!GetGeometry().render.TryInverse(inverse)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto painted = contentCache_.Update(*child, 0);
    if (!painted) {
        return painted;
    }

    for (auto box : contentCache_.List().Boxes()) {
        box.geometry.render = inverse.Compose(box.geometry.render);
        box.geometry.layout = inverse.Compose(box.geometry.layout);
        if (box.hasClip && !box.emptyClip) {
            if ((inverse.m01 != 0 || inverse.m10 != 0) && (inverse.m00 != 0 || inverse.m11 != 0)) {
                return Result<void>::Failure(ErrorCode::Unsupported);
            }

            Geometry clip = Geometry::Root(box.clip.max - box.clip.min, {});
            clip.render.tx = box.clip.min.x;
            clip.render.ty = box.clip.min.y;
            clip.render = inverse.Compose(clip.render);
            auto bounds = clip.WindowBounds();
            if (!bounds) {
                return Result<void>::Failure(bounds.Error());
            }

            box.clip = bounds.Value();
        }

        auto result = output.TryAppendRecorded({&box, 1}, contentCache_.List().Pools());
        if (!result) {
            return result;
        }
    }

    return Result<void>::Success();
}

Result<void> OffscreenLayer::OnPaint(PaintList& list, int32 layer) const noexcept {
    if (retained_.IsNull()) {
        return Result<void>::Success();
    }

    PaintBox box{GetGeometry(), effectTint_, layer};
    if (effect_ && effectBound_) {
        if (effect_->IsRendererAlive()) {
            // 머티리얼이 텍스처 칸으로 표면을 샘플한다. 정점 색은 premultiplied다(41.14절 5항).
            box.material = effect_->Id();
            box.premultiplyVertexColor = true;
            return list.TryAddBox(box);
        }

        if (deadReportedBrush_.Lock().Get() != effect_.Get()) {
            deadReportedBrush_ = effect_;
            Log::Warning(LogOffscreenLayer,
                         "Offscreen layer effect material {Index}:{Generation} belongs to a "
                         "destroyed renderer; compositing the surface without the effect",
                         effect_->Id().index, effect_->Id().generation);
        }
    }

    if (effect_ && bindError_ != ErrorCode::None) {
        ReportBindFailure();
    }

    box.resource = retained_;
    return list.TryAddBox(box);
}

} // namespace rocks::ui
