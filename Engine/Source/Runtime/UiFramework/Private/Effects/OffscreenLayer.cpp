#include <UiFramework/Effects/OffscreenLayer.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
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

    SetRetainRendering(args.retainRendering);
    SetRenderRules(args.renderOnPhase, args.renderOnInvalidation);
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
    return retainRendering_;
}

bool OffscreenLayer::FollowsInnerSurfaces() const noexcept {
    return retainRendering_ && renderOnInvalidation_;
}

SlotHandle OffscreenLayer::ManagedSurface() const noexcept {
    return retained_;
}

void OffscreenLayer::SetManagedSurface(SlotHandle texture) noexcept {
    SetRetainedTexture(texture);
}

OffscreenLayer::OffscreenLayer(Allocator& allocator) noexcept
    : SizeBox(allocator), capture_(allocator) {
    // 자식은 표면에 그려지고 표면 밖은 없다 — 자손 clip의 장벽이다(48.2.3절). 표면이 없어 창에
    // 바로 그리는 경로와 hit도 같은 경계를 따른다.
    SetClipBarrier(true);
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
        capture_.Reset();
        RequestRender();
    }

    return added;
}

bool OffscreenLayer::RemoveChild(Element& child) noexcept {
    if (!SizeBox::RemoveChild(child)) {
        return false;
    }

    capture_.Reset();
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

void OffscreenLayer::SetRetainRendering(bool retain) noexcept {
    if (retainRendering_ == retain) {
        return;
    }

    retainRendering_ = retain;
    // 자식을 바로 그리는 동안에는 표면 경계가 없다(UE는 SCompoundWidget::OnPaint로 그린다).
    SetClipBarrier(retain);
    capture_.Reset();
    RequestRender();
    // recorder는 계획 revision이 바뀔 때만 표면 묶음을 다시 찾는다.
    InvalidatePaintPlan();
}

bool OffscreenLayer::IsRetainRendering() const noexcept {
    return retainRendering_;
}

void OffscreenLayer::SetRenderRules(bool onPhase, bool onInvalidation) noexcept {
    if (renderOnPhase_ == onPhase && renderOnInvalidation_ == onInvalidation) {
        return;
    }

    renderOnPhase_ = onPhase;
    renderOnInvalidation_ = onInvalidation;
    RequestRender();
}

bool OffscreenLayer::RendersOnPhase() const noexcept {
    return renderOnPhase_;
}

bool OffscreenLayer::RendersOnInvalidation() const noexcept {
    return renderOnInvalidation_;
}

bool OffscreenLayer::ComposesSurface() const noexcept {
    return retainRendering_ && !retained_.IsNull();
}

bool OffscreenLayer::ContentChanged() const noexcept {
    // 자식이 들어오고 나가면 RequestRender가 따로 요청한다.
    const auto* child = ChildAt(0);
    if (!child) {
        return false;
    }

    if (capture_.HasEveryFrameContent()) {
        return true;
    }

    const uint64 plan = child->PaintPlanRevision();
    const uint64 paint = child->SubtreePaintRevision();
    if (plan == checkedPlan_ && paint == checkedPaint_) {
        return false;
    }

    // revision은 레이어가 옮겨지기만 해도 오른다. 표면 좌표 기록이 마지막 캡처와 같으면 다시 그리지
    // 않는다(UE retainer도 자기 창 원점으로 그려 이동에는 다시 그리지 않는다).
    if (capture_.Differs(ContentState()) || capture_.HasEveryFrameContent()) {
        return true;
    }

    checkedPlan_ = plan;
    checkedPaint_ = paint;
    return false;
}

SurfaceContentState OffscreenLayer::ContentState() const noexcept {
    SurfaceContentState state;
    state.content = ChildAt(0);
    state.render = GetGeometry().render;
    state.bounds = SurfaceBounds(GetGeometry().size);
    state.scale = SurfaceScale();
    state.foreground = paintForeground_;
    state.disabled = paintDisabled_;
    state.theme = &FindTheme(state.themeRevision);
    return state;
}

bool OffscreenLayer::NeedsCapture(uint64 frame) const noexcept {
    if (!retainRendering_) {
        return false;
    }

    // 크기·배율·물려받은 상태·테마가 바뀌면 위상을 기다리지 않는다(45.7절 SH-F1 5항).
    return requested_ || !capture_.HasCapture() || !(CurrentKey() == capturedKey_) ||
           (renderOnPhase_ && frame % phaseCount_ == phase_) ||
           (renderOnInvalidation_ && ContentChanged());
}

OffscreenLayer::CaptureKey OffscreenLayer::CurrentKey() const noexcept {
    uint64 themeRevision = 0;
    const ThemeColors& theme = FindTheme(themeRevision);
    return {GetGeometry().size, SurfaceScale(), paintForeground_,
            paintDisabled_,     &theme,         themeRevision};
}

float OffscreenLayer::SurfaceScale() const noexcept {
    return LimitSurfaceScale(QuantizedSurfaceScale(GetGeometry().layout),
                             SurfaceBounds(GetGeometry().size));
}

Vec2 OffscreenLayer::SurfaceContentPixels() const noexcept {
    return GetGeometry().size * SurfaceScale();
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
    return ComposesSurface() ? Span<const SharedPtr<Element>>{} : ActiveChildren();
}

Span<const SharedPtr<Element>> OffscreenLayer::HitTestChildren() const noexcept {
    return ActiveChildren();
}

Span<const SharedPtr<Element>> OffscreenLayer::DeferredPaintChildren() const noexcept {
    return ActiveChildren();
}

Result<void> OffscreenLayer::RecordContent(PaintList& output) const noexcept {
    // 기록하는 동안 자식이 스스로를 무효화하면 다음 프레임에 다시 보도록 기록 전 값을 든다.
    const CaptureKey key = CurrentKey();
    const auto* child = ChildAt(0);
    const uint64 plan = child ? child->PaintPlanRevision() : 0;
    const uint64 paint = child ? child->SubtreePaintRevision() : 0;
    if (auto recorded = capture_.Record(ContentState(), output); !recorded) {
        return recorded;
    }

    // 성공한 캡처의 열쇠만 기억한다(실패하면 다음 Record가 다시 캡처한다).
    capturedKey_ = key;
    checkedPlan_ = plan;
    checkedPaint_ = paint;
    return Result<void>::Success();
}

Result<void> OffscreenLayer::OnPaint(PaintList& list, int32 layer) const noexcept {
    // 보관 기록이 창의 자식과 같은 색·알파가 되게 자식이 물려받을 상태를 기억한다(다음 캡처가
    // 쓴다 — PaintSubtree가 이 요소의 값으로 바꾼 뒤 부른다).
    paintForeground_ = list.ForegroundColor();
    paintDisabled_ = list.IsDisabledEffect();
    if (!ComposesSurface()) {
        return Result<void>::Success();
    }

    // 표면에 넣지 않은 내용의 지연 요소를 창 목록에 넣는다(48.3절 — 캡처를 재사용하는 프레임에도).
    if (auto queued = QueueDeferredDescendants(list); !queued) {
        return queued;
    }

    PaintBox box{GetGeometry(), effectTint_, layer};
    // 타깃은 ceil(크기 × 배율) 화소다. 내용이 찬 부분만 요소 사각형에 맞춰 그린다(머티리얼도 같은
    // UV로 표면을 읽는다).
    const Vec2 content = SurfaceContentPixels();
    const Vec2 pixels{math::Ceil(content.x), math::Ceil(content.y)};
    if (pixels.x > 0 && pixels.y > 0) {
        box.uvEnd = {content.x / pixels.x, content.y / pixels.y};
    }

    // 보관 기록이 이미 비활성 효과를 받았다(자식이 물려받은 비활성으로 기록 — UE SRetainerWidget도
    // 합성에 넣지 않는다). 합성 상자에는 다시 곱하지 않는다.
    PaintList::DisabledEffectExemption exemption(list);

    if (effect_ && effectBound_) {
        if (effect_->IsRendererAlive()) {
            // 머티리얼이 텍스처 칸으로 표면을 샘플한다. 정점 색은 premultiplied다(41.14절 5항).
            box.material = effect_->Id();
            box.premultiplyVertexColor = true;
            // 표면 값은 이미 대상 공간의 값이라 결과를 다시 부호화하지 않는다(UE SRetainerWidget
            // NoGamma — 53.8절 4항).
            box.noEncode = true;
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
