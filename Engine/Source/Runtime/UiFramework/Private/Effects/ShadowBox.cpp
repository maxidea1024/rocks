#include <UiFramework/Effects/ShadowBox.h>

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <UiCore/PaintList.h>

namespace rocks::ui {

namespace {

// Content 그림자의 Gaussian σ(로컬 단위)다. blur 0이면 0이다(흐리지 않은 마스크 — 45.6절 5항).
float ContentSigma(const BoxShadow& shadow) noexcept {
    return shadow.blur / BoxShadowBlurPerSigma;
}

} // namespace

Result<void> ShadowBox::Construct(Args&& args) noexcept {
    auto attached = SetShadow(args.shadow);
    if (attached) {
        attached = SetCornerRadius(args.cornerRadius);
    }

    if (attached) {
        attached = SetShape(args.shape);
    }

    if (attached) {
        attached = args.content.AttachTo(*this);
    }

    return attached;
}

ShadowBox::ShadowBox(Allocator& allocator) noexcept : SizeBox(allocator), capture_(allocator) {
}

Result<void> ShadowBox::SetShadow(const BoxShadow& shadow) noexcept {
    // drop-shadow에는 spread가 없다(조용히 무시하지 않는다 — 45.6절 1항).
    if (!shadow.IsValid() || (shape_ == ShadowShape::Content && shadow.spread != 0)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (shadow_ != shadow) {
        shadow_ = shadow;
        InvalidatePaint();
    }

    return Result<void>::Success();
}

const BoxShadow& ShadowBox::GetShadow() const noexcept {
    return shadow_;
}

Result<void> ShadowBox::SetCornerRadius(Vec4 corners) noexcept {
    if (!corners.IsFinite() || corners.x < 0 || corners.y < 0 || corners.z < 0 || corners.w < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (cornerRadius_ != corners) {
        cornerRadius_ = corners;
        InvalidatePaint();
    }

    return Result<void>::Success();
}

Vec4 ShadowBox::GetCornerRadius() const noexcept {
    return cornerRadius_;
}

Result<void> ShadowBox::SetShape(ShadowShape shape) noexcept {
    if (shape == ShadowShape::Content && shadow_.spread != 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (shape_ != shape) {
        shape_ = shape;
        // Box에서는 GetWidgetSurface가 null이라 recorder가 handle을 지우지 못한다. 돌려줄 표면을
        // 여기서 놓는다(타깃은 다음 Record가 돌려준다).
        surface_ = {};
        capture_.Reset();
        // 표면 항목이 생기거나 사라진다(recorder는 plan revision이 바뀔 때만 다시 찾는다).
        InvalidatePaintPlan();
        InvalidatePaint();
    }

    return Result<void>::Success();
}

ShadowShape ShadowBox::GetShape() const noexcept {
    return shape_;
}

Result<void> ShadowBox::TryAddChild(const SharedPtr<Element>& child) noexcept {
    auto added = SizeBox::TryAddChild(child);
    if (added) {
        capture_.Reset();
    }

    return added;
}

bool ShadowBox::RemoveChild(Element& child) noexcept {
    if (!SizeBox::RemoveChild(child)) {
        return false;
    }

    capture_.Reset();
    return true;
}

Result<void> ShadowBox::OnPaint(PaintList& list, int32 layer) const noexcept {
    if (shape_ == ShadowShape::Box) {
        if (!shadow_.IsVisible()) {
            return Result<void>::Success();
        }

        return list.TryAddBoxShadow(GetGeometry(), cornerRadius_,
                                    shadow_.Resolve(list.Theme(), list.ColorContext()), layer);
    }

    // 마스크 기록이 창의 자식과 같은 알파가 되게 물려받은 상태를 기억한다(다음 캡처가 쓴다).
    paintForeground_ = list.ForegroundColor();
    paintDisabled_ = list.IsDisabledEffect();
    if (surface_.IsNull() || !shadow_.IsVisible()) {
        return Result<void>::Success();
    }

    const Geometry& geometry = GetGeometry();
    const Box2<float> bounds = SurfaceBounds(geometry.size);
    Vec2 origin = bounds.min + shadow_.offset;
    // 축 정렬이면 표면 원점을 기록 화소에 맞춘다(단단한 그림자 가장자리가 쌍선형 표본으로 반 화소
    // 흐려지지 않게 — 45.6절 7항). 기록 화소는 창이거나, 보관 표면 안이면 그 표면이다(45.7절
    // SH-F2 — 목록 기록 공간을 곱한 변환으로 맞춘다).
    const AffineTransform2D render = list.SpacedTransform(geometry.render);
    if (render.m01 == 0 && render.m10 == 0 && render.m00 != 0 && render.m11 != 0) {
        const Vec2 window = render.Apply(origin);
        const Vec2 snapped{math::Round(window.x), math::Round(window.y)};
        origin.x += (snapped.x - window.x) / render.m00;
        origin.y += (snapped.y - window.y) / render.m11;
    }

    PaintBox box;
    box.layer = layer;
    box.color = shadow_.Resolve(list.Theme(), list.ColorContext()).color;
    box.resource = surface_;
    // 타깃은 ceil(사각형 × 배율) 화소다. 내용이 찬 부분(사각형 × 배율)만 사각형에 맞춰 늘리지 않고
    // 그린다.
    const Vec2 content = (bounds.max - bounds.min) * SurfaceScale();
    const Vec2 pixels{math::Ceil(content.x), math::Ceil(content.y)};
    if (pixels.x > 0 && pixels.y > 0) {
        box.uvEnd = {content.x / pixels.x, content.y / pixels.y};
    }
    box.geometry =
        geometry.MakeChild(bounds.max - bounds.min, {1, 0, 0, 1, origin.x, origin.y}, {}, {});
    // 마스크가 이미 물려받은 비활성으로 기록되었다(그림자가 창 자식처럼 옅다). 다시 곱하지 않는다.
    PaintList::DisabledEffectExemption exemption(list);
    return list.TryAddBox(box);
}

WidgetSurface* ShadowBox::GetWidgetSurface() noexcept {
    return shape_ == ShadowShape::Content ? this : nullptr;
}

WidgetSurfaceKind ShadowBox::SurfaceKind() const noexcept {
    return WidgetSurfaceKind::RetainedContent;
}

bool ShadowBox::WantsManagedSurface() const noexcept {
    return shape_ == ShadowShape::Content && shadow_.IsVisible() && ChildAt(0) != nullptr;
}

SlotHandle ShadowBox::ManagedSurface() const noexcept {
    return surface_;
}

void ShadowBox::SetManagedSurface(SlotHandle texture) noexcept {
    if (surface_ != texture) {
        surface_ = texture;
        // 새 표면은 내용이 없으므로 마지막 캡처를 버린다(recorder가 곧 다시 그린다).
        if (texture.IsNull()) {
            capture_.Forget();
        }

        InvalidatePaint();
    }
}

SurfaceContentState ShadowBox::ContentState() const noexcept {
    SurfaceContentState state;
    state.content = ChildAt(0);
    state.render = GetGeometry().render;
    state.bounds = SurfaceBounds(GetGeometry().size);
    state.scale = SurfaceScale();
    state.blurSigma = SurfaceBlurSigma();
    state.foreground = paintForeground_;
    state.disabled = paintDisabled_;
    // 테마는 지금 창에서 찾은 것이다(오래 든 주소를 읽지 않는다 — 45.7절 SH-F1).
    state.theme = &FindTheme(state.themeRevision);
    return state;
}

bool ShadowBox::NeedsCapture(uint64) const noexcept {
    // 이동·스크롤만 한 프레임은 표면 좌표 기록이 같아 다시 그리지 않는다(45.6절 4항).
    return capture_.Differs(ContentState());
}

Result<void> ShadowBox::RecordContent(PaintList& output) const noexcept {
    return capture_.Record(ContentState(), output);
}

bool ShadowBox::ReplacesContent() const noexcept {
    // 자식은 창에 직접 그려지고 표면은 그림자 마스크일 뿐이다(45.6절 2항).
    return false;
}

Box2<float> ShadowBox::SurfaceBounds(Vec2 elementSize) const noexcept {
    const float pad =
        math::Ceil(BoxShadowSigmaExtent * math::Max(ContentSigma(shadow_), MinBoxShadowSigma));
    return {{-pad, -pad}, {elementSize.x + pad, elementSize.y + pad}};
}

float ShadowBox::SurfaceScale() const noexcept {
    // DPI·배치 배율(layout)을 1/16 단위로 맞춘다. render 변환(확대 애니메이션)은 넣지 않는다.
    float scale = QuantizedSurfaceScale(GetGeometry().layout);
    // 흐림이 크면 마스크를 줄인다(마스크 화소 σ 상한).
    const float sigma = ContentSigma(shadow_);
    if (sigma * scale > ShadowMaskSigmaPixels) {
        scale = ShadowMaskSigmaPixels / sigma;
    }

    return LimitSurfaceScale(scale, SurfaceBounds(GetGeometry().size), ShadowMaskMaxPixels);
}

UiTextureSampling ShadowBox::SurfaceSampling() const noexcept {
    return UiTextureSampling::AlphaMask;
}

float ShadowBox::SurfaceBlurSigma() const noexcept {
    // blur 0은 마스크 그대로의 단단한 그림자다(흐림 하한 이하 — recorder가 흐리지 않는다).
    return ContentSigma(shadow_) * SurfaceScale();
}

} // namespace rocks::ui
