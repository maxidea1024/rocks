#include <ToolElements/Editing/EditPaint.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <ToolElements/Curves/CurvePreview.h>
#include <ToolElements/Curves/CurveSampling.h>
#include <ToolElements/Curves/CurveSource.h>
#include <ToolElements/Curves/CurveSpace.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogCurvePreview{"ToolElements.Curves"};
// 선이 가장자리에서 잘리지 않게 위아래에 비우는 자리다.
constexpr float CurvePreviewInset = 3;
constexpr float CurvePreviewThickness = 1.5f;
constexpr float CurvePreviewKeyAlpha = 0.25f;
// 시간이나 값의 범위가 없을 때(키 하나, 평평한 곡선) 가운데에 보이게 넓히는 반이다.
constexpr double CurvePreviewFlatHalf = 0.5;

Interval<double> ShownRange(double low, double high) noexcept {
    return high - low > ViewRangeMinimumSpan
               ? Interval<double>(low, high)
               : Interval<double>(low - CurvePreviewFlatHalf, high + CurvePreviewFlatHalf);
}

} // namespace

CurvePreview::CurvePreview(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator), points_(allocator), keys_(allocator) {
}

CurvePreview::~CurvePreview() noexcept = default;

void CurvePreview::SetSource(CurveSource* source) noexcept {
    source_ = source;
    revision_ = source != nullptr ? source->Revision() : 0;
    dirty_ = true;
    if (source == nullptr) {
        points_.Clear();
        keys_.Clear();
    }

    InvalidateArrangement();
    InvalidatePaint();
}

void CurvePreview::Refresh() noexcept {
    if (source_ == nullptr) {
        return;
    }

    if (const uint64 revision = source_->Revision(); revision != revision_) {
        revision_ = revision;
        dirty_ = true;
        InvalidateArrangement();
        InvalidatePaint();
    }
}

usize CurvePreview::KeyCount() const noexcept {
    return keys_.Size();
}

Span<const Vec2> CurvePreview::Points() const noexcept {
    return points_.View();
}

Vec2 CurvePreview::ComputeDesiredSize(float) const noexcept {
    return CurvePreviewDefaultSize;
}

Result<void> CurvePreview::Sample() noexcept {
    points_.Clear();
    keys_.Clear();
    if (source_ == nullptr || !(size_.x > 0) || !(size_.y > CurvePreviewInset * 2)) {
        return Result<void>::Success();
    }

    Array<CurveKeyView> keys(allocator_);
    if (auto read = source_->ReadKeys(keys); !read) {
        return read;
    }

    const bool any = !keys.IsEmpty();
    const Optional<Interval<double>> values = source_->ValueRange();
    const double resting = source_->Evaluate(0);
    CurveSpace space;
    auto ready = space.SetView(
        any ? ShownRange(keys[0].time, keys[keys.Size() - 1].time) : Interval<double>(0, 1),
        values ? ShownRange(values->min, values->max) : ShownRange(resting, resting));
    if (!ready) {
        return ready;
    }

    space.SetSize({size_.x, size_.y - CurvePreviewInset * 2});
    ready = SampleCurve(*source_, keys.View(), space, points_);
    if (!ready) {
        return ready;
    }

    for (Vec2& point : points_) {
        point.y += CurvePreviewInset;
    }

    if (auto reserved = keys_.TryReserve(keys.Size()); !reserved) {
        return reserved;
    }

    for (const CurveKeyView& key : keys) {
        const float x = math::Round(static_cast<float>(space.TimeToPixel(key.time)));
        if (auto added = keys_.TryPushBack(math::Clamp(x, 0.0f, size_.x - 1)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> CurvePreview::Arrange(const Geometry& geometry) noexcept {
    if (auto arranged = Element::Arrange(geometry); !arranged) {
        return arranged;
    }

    if (!dirty_ && size_ == geometry.size) {
        return Result<void>::Success();
    }

    dirty_ = false;
    size_ = geometry.size;
    if (auto sampled = Sample(); !sampled) {
        points_.Clear();
        keys_.Clear();
        Log::Warning(LogCurvePreview, "The curve preview could not be sampled: {Error}",
                     ErrorCodeName(sampled.Error()));
    }

    return Result<void>::Success();
}

Result<void> CurvePreview::OnPaint(PaintList& list, int32 layer) const noexcept {
    const Geometry& geometry = GetGeometry();
    const LinearColor ink =
        WithAlpha(list.Theme().Get(ThemeSlot::Foreground), CurvePreviewKeyAlpha);
    for (const float x : keys_) {
        if (auto painted =
                PaintSolid(list, geometry, {{x, 0}, {x + 1, geometry.size.y}}, ink, layer);
            !painted) {
            return painted;
        }
    }

    if (source_ == nullptr) {
        return Result<void>::Success();
    }

    LineStyle style;
    style.color = source_->Color();
    style.thickness = CurvePreviewThickness;
    return list.TryAddLines(geometry, points_.View(), style, layer + 1);
}

AccessibleRole CurvePreview::GetAccessibleRole() const noexcept {
    return AccessibleRole::Image;
}

} // namespace rocks::ui
