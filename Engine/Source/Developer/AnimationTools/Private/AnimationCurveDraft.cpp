#include <Animation/ClipSource.h>
#include <AnimationTools/AnimationCurveDraft.h>
#include <Base/Compiler.h>
#include <Core/Move.h>

// 커브 초안이다(Docs/Design/AnimationComposition 13.16.3절).
namespace rocks {

#if ROCKS_WITH_EDITOR_DATA

namespace animation_curve_draft {

// 메타데이터의 키 하나다(UE와 같다).
constexpr float MetadataKeyTime = 0.0f;
constexpr float MetadataKeyValue = 1.0f;

bool IsUsableName(Name name) noexcept {
    return name.IsValid() && name.kind == NameKind::Normal;
}

Result<void> InvalidArgument() noexcept {
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> MakeMetadata(ClipCurve& curve) noexcept {
    curve.metadata = true;
    curve.curve.Reset();
    const auto added = curve.curve.TryAddKey(MetadataKeyTime, MetadataKeyValue);
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace animation_curve_draft

AnimationCurveDraft::AnimationCurveDraft(Allocator& allocator) noexcept
    : curves_(allocator), ids_(allocator) {
}

Result<void> AnimationCurveDraft::Read(Span<const ClipCurve> curves) noexcept {
    AnimationCurveDraft next(curves_.GetAllocator());
    for (const ClipCurve& curve : curves) {
        auto copy = SharedPtr<ClipCurve>::TryMake(curves_.GetAllocator(), curves_.GetAllocator());
        if (!copy) {
            return Result<void>::Failure(copy.Error());
        }

        auto done = CopyClipCurve(curve, *copy.Value());
        done = done ? next.curves_.TryPushBack(Move(copy.Value())) : Move(done);
        done = done ? next.ids_.TryPushBack(next.nextId_++) : Move(done);
        if (!done) {
            return done;
        }
    }

    *this = Move(next);
    return Result<void>::Success();
}

Result<void> AnimationCurveDraft::CopyFrom(const AnimationCurveDraft& other) noexcept {
    AnimationCurveDraft next(curves_.GetAllocator());
    auto done = next.curves_.TryAppend(other.curves_.View());
    done = done ? next.ids_.TryAppend(other.ids_.View()) : Move(done);
    if (!done) {
        return done;
    }

    next.nextId_ = other.nextId_;
    *this = Move(next);
    return Result<void>::Success();
}

Result<void> AnimationCurveDraft::CopyTo(Array<ClipCurve>& out) const noexcept {
    for (const SharedPtr<const ClipCurve>& curve : curves_) {
        if (auto copied = CopyClipCurves(Span<const ClipCurve>(curve.Get(), 1), out); !copied) {
            return copied;
        }
    }

    return Result<void>::Success();
}

SharedPtr<const ClipCurve> AnimationCurveDraft::Curve(uint32 index) const noexcept {
    return index < curves_.Size() ? curves_[index] : SharedPtr<const ClipCurve>();
}

uint32 AnimationCurveDraft::CurveId(uint32 index) const noexcept {
    return index < ids_.Size() ? ids_[index] : NoId;
}

Optional<uint32> AnimationCurveDraft::FindCurve(Name name) const noexcept {
    for (uint32 index = 0; index < curves_.Size(); ++index) {
        if (curves_[index]->name == name) {
            return Optional<uint32>(index);
        }
    }

    return {};
}

Result<uint32> AnimationCurveDraft::AddCurve(Name name, bool isMetadata) noexcept {
    if (!animation_curve_draft::IsUsableName(name)) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    if (FindCurve(name)) {
        return Result<uint32>::Failure(ErrorCode::AlreadyExists);
    }

    auto curve = SharedPtr<ClipCurve>::TryMake(curves_.GetAllocator(), curves_.GetAllocator());
    if (!curve) {
        return Result<uint32>::Failure(curve.Error());
    }

    curve.Value()->name = name;
    const uint32 index = CurveCount();
    auto done =
        isMetadata ? animation_curve_draft::MakeMetadata(*curve.Value()) : Result<void>::Success();
    done = done ? ids_.TryEnsureCapacity(ids_.Size() + 1) : Move(done);
    done = done ? curves_.TryPushBack(Move(curve.Value())) : Move(done);
    if (!done) {
        return Result<uint32>::Failure(done.Error());
    }

    // 자리를 이미 잡아 실패하지 않는다.
    (void)ids_.TryPushBack(nextId_++);
    return Result<uint32>::Success(index);
}

Result<void> AnimationCurveDraft::RemoveCurves(Span<const uint32> curves) noexcept {
    for (const uint32 index : curves) {
        if (index >= curves_.Size()) {
            return animation_curve_draft::InvalidArgument();
        }
    }

    // 뒤에서부터 지운다. 같은 번호가 둘이어도 한 번만 지운다. 줄이는 것은 실패하지 않는다.
    for (uint32 index = CurveCount(); index-- > 0;) {
        for (const uint32 removed : curves) {
            if (removed == index) {
                (void)curves_.TryRemoveAt(index);
                (void)ids_.TryRemoveAt(index);
                break;
            }
        }
    }

    return Result<void>::Success();
}

template <class Edit>
Result<void> AnimationCurveDraft::Change(uint32 curve, Edit&& edit) noexcept {
    auto next = SharedPtr<ClipCurve>::TryMake(curves_.GetAllocator(), curves_.GetAllocator());
    if (!next) {
        return Result<void>::Failure(next.Error());
    }

    auto done = CopyClipCurve(*curves_[curve], *next.Value());
    done = done ? edit(*next.Value()) : Move(done);
    if (done) {
        curves_[curve] = Move(next.Value());
    }

    return done;
}

Result<void> AnimationCurveDraft::RenameCurve(uint32 curve, Name name) noexcept {
    if (curve >= curves_.Size() || !animation_curve_draft::IsUsableName(name)) {
        return animation_curve_draft::InvalidArgument();
    }

    for (uint32 index = 0; index < curves_.Size(); ++index) {
        if (index != curve && curves_[index]->name == name) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    return Change(curve, [&](ClipCurve& next) noexcept {
        next.name = name;
        return Result<void>::Success();
    });
}

Result<void> AnimationCurveDraft::SetMetadata(uint32 curve, bool isMetadata) noexcept {
    if (curve >= curves_.Size()) {
        return animation_curve_draft::InvalidArgument();
    }

    if (curves_[curve]->metadata == isMetadata) {
        return Result<void>::Success();
    }

    return Change(curve, [&](ClipCurve& next) noexcept {
        next.metadata = isMetadata;
        return isMetadata ? animation_curve_draft::MakeMetadata(next) : Result<void>::Success();
    });
}

Result<void> AnimationCurveDraft::SetCurve(uint32 curve, const TangentCurve& value) noexcept {
    if (curve >= curves_.Size()) {
        return animation_curve_draft::InvalidArgument();
    }

    if (curves_[curve]->metadata) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return Change(curve, [&](ClipCurve& next) noexcept { return next.curve.TryCopyFrom(value); });
}

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks
