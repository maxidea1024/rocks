#include "CurveKeyInsertion.h"

#include <Core/Math/MathUtility.h>

namespace rocks::ui {

namespace {

// 가중 접선 구간의 기울기를 재는 간격(구간 길이 비율)이다.
constexpr double CurveSlopeProbe = 1.0e-3;

bool IsWeightedSegment(const CurveKeyShape& from, const CurveKeyShape& to) noexcept {
    return from.tangentWeight == CurveTangentWeight::Leave ||
           from.tangentWeight == CurveTangentWeight::Both ||
           to.tangentWeight == CurveTangentWeight::Arrive ||
           to.tangentWeight == CurveTangentWeight::Both;
}

// from과 to 사이 곡선 보간 구간의 time에서 기울기다.
double CurveSlopeAt(const CurveSource& source, const CurveKeyView& from, const CurveKeyView& to,
                    double time) noexcept {
    const double span = to.time - from.time;
    if (IsWeightedSegment(from.shape, to.shape)) {
        const double probe = span * CurveSlopeProbe;
        const double before = math::Max(from.time, time - probe);
        const double after = math::Min(to.time, time + probe);
        return (source.Evaluate(after) - source.Evaluate(before)) / (after - before);
    }

    // 3차 Hermite의 미분이다. 이 기울기로 자르면 두 조각이 원래 곡선과 정확히 같다.
    const double at = (time - from.time) / span;
    const double leave = static_cast<double>(from.shape.leaveTangent);
    const double arrive = static_cast<double>(to.shape.arriveTangent);
    const double rise = (to.value - from.value) / span;
    return 6 * at * (1 - at) * rise + (3 * at * at - 4 * at + 1) * leave +
           (3 * at * at - 2 * at) * arrive;
}

} // namespace

CurveKeyInsertion::CurveKeyInsertion(Allocator& allocator) noexcept : undo_(allocator) {
}

bool CurveKeyInsertion::IsActive() const noexcept {
    return source_ != nullptr;
}

Result<CurveKeyHandle> CurveKeyInsertion::Insert(CurveSource& source, Span<const CurveKeyView> keys,
                                                 double time, double value,
                                                 bool keepShape) noexcept {
    usize next = 0;
    while (next < keys.Size() && keys[next].time <= time) {
        ++next;
    }

    CurveKeyShape shape;
    if (!keys.IsEmpty()) {
        shape.interp = keys[next == 0 ? 0 : next - 1].shape.interp;
    }

    undo_.Clear();
    Array<CurveKeyEdit> pins(undo_.GetAllocator());
    if (keepShape && !keys.IsEmpty()) {
        value = source.Evaluate(time);
        if (shape.interp == CurveInterp::Cubic && next != 0 && next < keys.Size()) {
            const CurveKeyView* const ends[] = {&keys[next - 1], &keys[next]};
            const auto slope = static_cast<float>(CurveSlopeAt(source, *ends[0], *ends[1], time));
            shape.tangentMode = CurveTangentMode::User;
            shape.arriveTangent = slope;
            shape.leaveTangent = slope;
            for (const CurveKeyView* end : ends) {
                if (end->shape.interp != CurveInterp::Cubic ||
                    end->shape.tangentMode != CurveTangentMode::Auto) {
                    continue;
                }

                CurveKeyEdit pin{.handle = end->handle};
                pin.tangentMode = CurveTangentMode::User;
                CurveKeyEdit back{.handle = end->handle};
                back.tangentMode = CurveTangentMode::Auto;
                auto kept = pins.TryPushBack(rocks::Move(pin));
                if (kept) {
                    kept = undo_.TryPushBack(rocks::Move(back));
                }

                if (!kept) {
                    undo_.Clear();
                    return Result<CurveKeyHandle>::Failure(kept.Error());
                }
            }
        }
    }

    if (!pins.IsEmpty()) {
        if (auto pinned = source.EditKeys(pins.View(), CurveChange::Interactive); !pinned) {
            undo_.Clear();
            return Result<CurveKeyHandle>::Failure(pinned.Error());
        }
    }

    auto added = source.AddKey(time, value, shape);
    if (!added) {
        if (!undo_.IsEmpty()) {
            (void)source.EditKeys(undo_.View(), CurveChange::Final);
        }

        undo_.Clear();
        return added;
    }

    source_ = &source;
    key_ = added.Value();
    return added;
}

Result<void> CurveKeyInsertion::Revert() noexcept {
    if (source_ == nullptr) {
        return Result<void>::Success();
    }

    CurveSource& source = *source_;
    source_ = nullptr;
    auto removed = source.RemoveKeys({&key_, 1});
    if (removed && !undo_.IsEmpty()) {
        removed = source.EditKeys(undo_.View(), CurveChange::Final);
    }

    undo_.Clear();
    return removed;
}

void CurveKeyInsertion::Clear() noexcept {
    source_ = nullptr;
    undo_.Clear();
}

} // namespace rocks::ui
