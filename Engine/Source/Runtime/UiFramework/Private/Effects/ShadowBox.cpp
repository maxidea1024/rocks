#include <UiFramework/Effects/ShadowBox.h>

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <UiCore/PaintList.h>

namespace rocks::ui {

namespace {

// 내용 표면 cache의 픽셀 맞춤 시작 값이다(UE FWidgetRenderer — 52.2절 5).
constexpr bool ShadowSurfacePixelSnapped = true;

// Content 그림자의 Gaussian σ(로컬 단위)다. blur 0이면 0이다(흐리지 않은 마스크 — 45.6절 5항).
float ContentSigma(const BoxShadow& shadow) noexcept {
    return shadow.blur / BoxShadowBlurPerSigma;
}

// 마스크 기록 비교의 허용 오차다. 위치는 표면 화소, 축 성분은 배율 단위다. 기록 공간(요소
// 변환의 역)을 곱한 기록은 스크롤 위치마다 1e-5 안팎으로 달라진다(이동만 한 프레임을 다시
// 캡처하지 않게 — 45.6절 4항, 45.7절 SH-F2 3항).
constexpr float CapturePositionTolerance = 1.0f / 256.0f;
constexpr float CaptureAxisTolerance = 1.0f / 65536.0f;

bool Near(float left, float right, float tolerance) noexcept {
    return math::Abs(left - right) <= tolerance;
}

bool NearTransform(const AffineTransform2D& left, const AffineTransform2D& right) noexcept {
    return Near(left.m00, right.m00, CaptureAxisTolerance) &&
           Near(left.m01, right.m01, CaptureAxisTolerance) &&
           Near(left.m10, right.m10, CaptureAxisTolerance) &&
           Near(left.m11, right.m11, CaptureAxisTolerance) &&
           Near(left.tx, right.tx, CapturePositionTolerance) &&
           Near(left.ty, right.ty, CapturePositionTolerance);
}

bool NearBox(const Box2<float>& left, const Box2<float>& right) noexcept {
    return Near(left.min.x, right.min.x, CapturePositionTolerance) &&
           Near(left.min.y, right.min.y, CapturePositionTolerance) &&
           Near(left.max.x, right.max.x, CapturePositionTolerance) &&
           Near(left.max.y, right.max.y, CapturePositionTolerance);
}

bool NearPoint(Vec2 left, Vec2 right) noexcept {
    return Near(left.x, right.x, CapturePositionTolerance) &&
           Near(left.y, right.y, CapturePositionTolerance);
}

// 두 기록 풀이 같은지다(점·유리 값, stencil clip zone — zone은 기록처럼 역변환 실수 오차를
// 허용한다).
bool SamePools(const PaintRecordPools& left, const PaintRecordPools& right) noexcept {
    if (left.points.Size() != right.points.Size() || left.glass.Size() != right.glass.Size() ||
        left.clipZones.Size() != right.clipZones.Size()) {
        return false;
    }

    for (usize index = 0; index < left.clipZones.Size(); ++index) {
        const ClipZone& a = left.clipZones[index];
        const ClipZone& b = right.clipZones[index];
        if (!NearPoint(a.topLeft, b.topLeft) || !NearPoint(a.topRight, b.topRight) ||
            !NearPoint(a.bottomLeft, b.bottomLeft) || !NearPoint(a.bottomRight, b.bottomRight)) {
            return false;
        }
    }

    for (usize index = 0; index < left.points.Size(); ++index) {
        if (!(left.points[index] == right.points[index])) {
            return false;
        }
    }

    for (usize index = 0; index < left.glass.Size(); ++index) {
        if (!(left.glass[index] == right.glass[index])) {
            return false;
        }
    }

    return true;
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

ShadowBox::ShadowBox(Allocator& allocator) noexcept
    : SizeBox(allocator), contentCache_(allocator), pending_(allocator), captured_(allocator) {
    // 마스크 캡처의 지연 그리기는 버린다 — 자식은 창에 직접 그려지고 그 그리기가 지연한다(48.3절).
    contentCache_.SetResolvesDeferred(false);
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
        ResetCapture();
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
        ResetCapture();
    }

    return added;
}

bool ShadowBox::RemoveChild(Element& child) noexcept {
    if (!SizeBox::RemoveChild(child)) {
        return false;
    }

    ResetCapture();
    return true;
}

void ShadowBox::ResetCapture() noexcept {
    contentCache_.Reset();
    pending_.Clear();
    captured_.Clear();
    pendingValid_ = false;
    capturedValid_ = false;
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
            capturedValid_ = false;
        }

        InvalidatePaint();
    }
}

ShadowBox::CaptureKey ShadowBox::CurrentKey() const noexcept {
    return {SurfaceBounds(GetGeometry().size), SurfaceScale(), SurfaceBlurSigma(), paintForeground_,
            paintDisabled_};
}

Result<void> ShadowBox::PrepareCapture(const PaintList* output) const noexcept {
    const auto* child = ChildAt(0);
    const CaptureKey key = CurrentKey();
    if (!child) {
        pending_.Clear();
        pendingKey_ = key;
        pendingValid_ = true;
        return Result<void>::Success();
    }

    // 자식 기록도 창과 같은 테마·벡터 brush·프레임 시각으로 한다(Element 지역 캐시와 같은 규칙).
    // 바뀐 테마·resolver는 자식 기록을 모두 다시 만든다.
    // 테마는 지금 창에서 찾은 것이다(오래 든 주소를 읽지 않는다 — 45.7절 SH-F1).
    uint64 themeRevision = 0;
    const ThemeColors* theme = &FindTheme(themeRevision);
    if (recordTheme_ != theme || recordThemeRevision_ != themeRevision) {
        contentCache_.SetTheme(theme, themeRevision);
        recordTheme_ = theme;
        recordThemeRevision_ = themeRevision;
        pendingValid_ = false;
    }

    if (output) {
        if (recordVectorImages_ != output->GetVectorImageResolver()) {
            recordVectorImages_ = output->GetVectorImageResolver();
            contentCache_.SetVectorImageResolver(recordVectorImages_);
            pendingValid_ = false;
        }

        contentCache_.SetFrameTime(output->GetFrameTime());
    }

    // 표면 좌표 = (로컬 − 사각형 최소) × 배율이다. 로컬은 요소 render 변환의 역으로 구한다. 자식은
    // 표면 좌표로 바로 기록한다(45.7절 SH-F2 — 글리프가 표면 화소에 맞춰져 요소가 소수 위치로
    // 옮겨도 기록이 같고, 회전한 요소 안의 자르는 자식도 표면 공간에서는 축 정렬이다).
    AffineTransform2D inverse;
    if (!GetGeometry().render.TryInverse(inverse)) {
        pendingValid_ = false;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const float scale = key.scale;
    contentCache_.SetRecordSpace(
        AffineTransform2D{scale, 0, 0, scale, -key.bounds.min.x * scale, -key.bounds.min.y * scale}
            .Compose(inverse));
    // 텍스처 표면은 픽셀 맞춤 켬으로 시작한다(UE FWidgetRenderer — 52.2절 5). 부모 값을 물려받지
    // 않는다.
    if (auto updated = contentCache_.Update(*child, 0, paintForeground_, paintDisabled_,
                                            ShadowSurfacePixelSnapped);
        !updated) {
        pendingValid_ = false;
        return updated;
    }

    if (pendingValid_ && pendingRevision_ == contentCache_.Revision() && pendingKey_ == key) {
        return Result<void>::Success();
    }

    pending_.Clear();
    if (auto appended =
            pending_.TryAppendRecorded(contentCache_.List().Boxes(), contentCache_.List().Pools());
        !appended) {
        pendingValid_ = false;
        return appended;
    }

    pendingRevision_ = contentCache_.Revision();
    pendingKey_ = key;
    pendingValid_ = true;
    return Result<void>::Success();
}

bool ShadowBox::PendingMatchesCaptured() const noexcept {
    const Span<const PaintBox> pending = pending_.Boxes();
    const Span<const PaintBox> captured = captured_.Boxes();
    if (pending.Size() != captured.Size()) {
        return false;
    }

    for (usize index = 0; index < pending.Size(); ++index) {
        // 창 좌표를 역변환한 실수 오차는 같은 것으로 본다. 허용 오차 안이면 위치를 마지막 캡처
        // 값으로 맞춘 뒤 나머지 값을 그대로 비교한다.
        PaintBox aligned = pending[index];
        const PaintBox& last = captured[index];
        if (NearTransform(aligned.geometry.render, last.geometry.render) &&
            NearTransform(aligned.geometry.layout, last.geometry.layout) &&
            NearBox(aligned.clip, last.clip)) {
            aligned.geometry.render = last.geometry.render;
            aligned.geometry.layout = last.geometry.layout;
            aligned.clip = last.clip;
        }

        if (!(aligned == last)) {
            return false;
        }
    }

    return SamePools(pending_.Pools(), captured_.Pools());
}

bool ShadowBox::NeedsCapture(uint64) const noexcept {
    // 준비가 실패하면(할당 등) 참을 돌려 RecordContent가 같은 오류를 낸다(bool로는 올릴 수 없다).
    if (!PrepareCapture(nullptr)) {
        return true;
    }

    // 이동·스크롤만 한 프레임은 표면 좌표 기록이 같아 다시 그리지 않는다(45.6절 4항).
    return !capturedValid_ || !(pendingKey_ == capturedKey_) || !PendingMatchesCaptured();
}

Result<void> ShadowBox::RecordContent(PaintList& output) const noexcept {
    if (auto prepared = PrepareCapture(&output); !prepared) {
        return prepared;
    }

    // 마스크 표면 전체가 장벽이다(48.2.3절 — 마스크 캡처만. 창 그리기에서 ShadowBox는 보통
    // 요소다).
    PaintList::ClipOptions barrier;
    barrier.always = true;
    auto pushed =
        output.PushClip(SurfaceClipGeometry(pendingKey_.bounds, pendingKey_.scale), barrier);
    if (!pushed) {
        return pushed;
    }

    auto appended = output.TryAppendRecorded(pending_.Boxes(), pending_.Pools());
    output.PopClip();
    if (!appended) {
        return appended;
    }

    // 캡처한 기록을 기억한다. 준비한 기록은 다음 비교 때 다시 만든다(같은 프레임에 NeedsCapture가
    // 다시 불려도 같은 값이 나온다).
    PaintList previous = Move(captured_);
    captured_ = Move(pending_);
    pending_ = Move(previous);
    pending_.Clear();
    capturedKey_ = pendingKey_;
    capturedValid_ = true;
    pendingValid_ = false;
    return Result<void>::Success();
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
