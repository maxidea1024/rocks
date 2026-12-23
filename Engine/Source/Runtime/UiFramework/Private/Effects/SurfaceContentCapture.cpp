#include <UiFramework/Effects/SurfaceContentCapture.h>

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <UiCore/WidgetSurface.h>

namespace rocks::ui {

namespace {

// 내용 표면 cache의 픽셀 맞춤 시작 값이다(UE FWidgetRenderer — 52.2절 5). 부모 값을 물려받지
// 않는다.
constexpr bool SurfaceContentPixelSnapped = true;

// 표면 기록 비교의 허용 오차다. 위치는 표면 화소, 축 성분은 배율 단위다. 기록 공간(요소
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

SurfaceContentCapture::SurfaceContentCapture(Allocator& allocator) noexcept
    : cache_(allocator), pending_(allocator), captured_(allocator) {
    // 내용의 지연 그리기는 표면이 아니라 창이 그린다(48.3절 — UE retainer).
    cache_.SetResolvesDeferred(false);
}

void SurfaceContentCapture::Reset() noexcept {
    cache_.Reset();
    pending_.Clear();
    captured_.Clear();
    pendingValid_ = false;
    capturedValid_ = false;
}

void SurfaceContentCapture::Forget() noexcept {
    capturedValid_ = false;
}

bool SurfaceContentCapture::HasCapture() const noexcept {
    return capturedValid_;
}

bool SurfaceContentCapture::HasEveryFrameContent() const noexcept {
    return cache_.HasEveryFrameContent();
}

Result<void> SurfaceContentCapture::Prepare(const SurfaceContentState& state,
                                            const PaintList* output) noexcept {
    const Key key{state.bounds, state.scale, state.blurSigma, state.foreground, state.disabled};
    if (!state.content) {
        pending_.Clear();
        pendingKey_ = key;
        pendingValid_ = true;
        return Result<void>::Success();
    }

    // 자식 기록도 창과 같은 테마·벡터 brush·프레임 시각으로 한다(Element 지역 캐시와 같은 규칙).
    if (theme_ != state.theme || themeRevision_ != state.themeRevision) {
        cache_.SetTheme(state.theme, state.themeRevision);
        theme_ = state.theme;
        themeRevision_ = state.themeRevision;
        pendingValid_ = false;
    }

    if (output) {
        if (vectorImages_ != output->GetVectorImageResolver()) {
            vectorImages_ = output->GetVectorImageResolver();
            cache_.SetVectorImageResolver(vectorImages_);
            pendingValid_ = false;
        }

        cache_.SetFrameTime(output->GetFrameTime());
    }

    // 표면 좌표 = (로컬 − 사각형 최소) × 배율이다. 로컬은 요소 render 변환의 역으로 구한다. 자식은
    // 표면 좌표로 바로 기록한다(45.7절 SH-F2 — 글리프가 표면 화소에 맞춰져 요소가 소수 위치로
    // 옮겨도 기록이 같고, 회전한 요소 안의 자르는 자식도 표면 공간에서는 축 정렬이다).
    AffineTransform2D inverse;
    if (!state.render.TryInverse(inverse)) {
        pendingValid_ = false;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const float scale = state.scale;
    cache_.SetRecordSpace(AffineTransform2D{scale, 0, 0, scale, -state.bounds.min.x * scale,
                                            -state.bounds.min.y * scale}
                              .Compose(inverse));
    if (auto updated = cache_.Update(*state.content, 0, state.foreground, state.disabled,
                                     SurfaceContentPixelSnapped);
        !updated) {
        pendingValid_ = false;
        return updated;
    }

    if (pendingValid_ && pendingRevision_ == cache_.Revision() && pendingKey_ == key) {
        return Result<void>::Success();
    }

    pending_.Clear();
    if (auto appended = pending_.TryAppendRecorded(cache_.List().Boxes(), cache_.List().Pools());
        !appended) {
        pendingValid_ = false;
        return appended;
    }

    pendingRevision_ = cache_.Revision();
    pendingKey_ = key;
    pendingValid_ = true;
    return Result<void>::Success();
}

bool SurfaceContentCapture::PendingMatchesCaptured() const noexcept {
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

bool SurfaceContentCapture::Differs(const SurfaceContentState& state) noexcept {
    return !Prepare(state, nullptr) || !capturedValid_ || !(pendingKey_ == capturedKey_) ||
           !PendingMatchesCaptured();
}

Result<void> SurfaceContentCapture::Record(const SurfaceContentState& state,
                                           PaintList& output) noexcept {
    if (auto prepared = Prepare(state, &output); !prepared) {
        return prepared;
    }

    // 표면 전체가 장벽이다(48.2.3절 — 안의 교차 없는 clip도 표면 밖으로 나가지 않는다).
    PaintList::ClipOptions barrier;
    barrier.always = true;
    if (auto pushed = output.PushClip(SurfaceClipGeometry(state.bounds, state.scale), barrier);
        !pushed) {
        return pushed;
    }

    auto appended = output.TryAppendRecorded(pending_.Boxes(), pending_.Pools());
    output.PopClip();
    if (!appended) {
        return appended;
    }

    // 준비한 기록은 다음 비교 때 다시 만든다(같은 프레임에 Differs가 다시 불려도 같은 값이 나온다).
    PaintList previous = Move(captured_);
    captured_ = Move(pending_);
    pending_ = Move(previous);
    pending_.Clear();
    capturedKey_ = pendingKey_;
    capturedValid_ = true;
    pendingValid_ = false;
    return Result<void>::Success();
}

} // namespace rocks::ui
