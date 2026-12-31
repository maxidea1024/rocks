#include "TangentCurveKeyView.h"

#include <ToolElements/Curves/FixedCurveSource.h>

namespace rocks::ui {

FixedCurveSource::FixedCurveSource(const TangentCurve& curve, Text name, LinearColor color) noexcept
    : curve_(curve), name_(Move(name)), color_(color) {
}

const Text& FixedCurveSource::Name() const noexcept {
    return name_;
}

LinearColor FixedCurveSource::Color() const noexcept {
    return color_;
}

bool FixedCurveSource::IsReadOnly() const noexcept {
    return true;
}

uint64 FixedCurveSource::Revision() noexcept {
    return 1;
}

Result<void> FixedCurveSource::ReadKeys(Array<CurveKeyView>& out) noexcept {
    const Span<const TangentCurveKey> keys = curve_.Keys();
    out.Clear();
    if (auto reserved = out.TryReserve(keys.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < keys.Size(); ++index) {
        // 0은 없는 핸들이다.
        (void)out.TryPushBack(
            MakeCurveKeyView(CurveKeyHandle{static_cast<uint32>(index) + 1}, keys[index]));
    }

    return Result<void>::Success();
}

double FixedCurveSource::Evaluate(double time) const noexcept {
    return curve_.Evaluate(static_cast<float>(time));
}

Optional<Interval<double>> FixedCurveSource::ValueRange() const noexcept {
    const auto range = curve_.TryGetValueRange();
    return range
               ? Optional<Interval<double>>(Interval<double>(range.Value().min, range.Value().max))
               : Optional<Interval<double>>();
}

CurveExtrapolation FixedCurveSource::ExtrapolationBefore() const noexcept {
    return curve_.preExtrapolation;
}

CurveExtrapolation FixedCurveSource::ExtrapolationAfter() const noexcept {
    return curve_.postExtrapolation;
}

Result<CurveKeyHandle> FixedCurveSource::AddKey(double, double, const CurveKeyShape&) noexcept {
    return Result<CurveKeyHandle>::Failure(ErrorCode::Unsupported);
}

Result<void> FixedCurveSource::RemoveKeys(Span<const CurveKeyHandle>) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> FixedCurveSource::MoveKeys(Span<const CurveKeyMove>, EditChange) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> FixedCurveSource::EditKeys(Span<const CurveKeyEdit>, EditChange) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> FixedCurveSource::SetExtrapolation(CurveExtrapolation, CurveExtrapolation) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

} // namespace rocks::ui
