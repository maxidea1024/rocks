#include "AnimationGraphPreviewCurves.h"

#include "AnimationGraphPreviewValues.h"

#include <Core/Math/MathUtility.h>

namespace rocks::editor {

AnimationGraphPreviewCurves::AnimationGraphPreviewCurves(Allocator& allocator) noexcept
    : values_(allocator) {
}

Optional<float> AnimationGraphPreviewCurves::Find(Name curve) const noexcept {
    for (const CurveValue& item : values_) {
        if (item.name == curve) {
            return item.value;
        }
    }

    return {};
}

Result<void> AnimationGraphPreviewCurves::Set(Name curve, float value) noexcept {
    if (curve.IsNone() || !math::IsFinite(value)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (CurveValue& item : values_) {
        if (item.name == curve) {
            if (item.value != value) {
                item.value = value;
                ++revision_;
            }

            return Result<void>::Success();
        }
    }

    Result<void> added = values_.TryPushBack({.name = curve, .value = value});
    revision_ += added ? 1 : 0;
    return added;
}

void AnimationGraphPreviewCurves::Remove(Name curve) noexcept {
    for (usize index = 0; index < values_.Size(); ++index) {
        if (values_[index].name == curve) {
            (void)values_.TryRemoveAt(index);
            ++revision_;
            return;
        }
    }
}

void AnimationGraphPreviewCurves::Clear() noexcept {
    if (!values_.IsEmpty()) {
        values_.Clear();
        ++revision_;
    }
}

Result<void> AnimationGraphPreviewCurves::Write(NamePool& from, NamePool& to,
                                                Array<CurveValue>& out) const noexcept {
    if (auto reserved = out.TryReserve(out.Size() + values_.Size()); !reserved) {
        return reserved;
    }

    for (const CurveValue& item : values_) {
        const auto name = AnimationGraphPreviewValues::MoveName(from, to, item.name);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (auto added = out.TryPushBack({.name = name.Value(), .value = item.value}); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
