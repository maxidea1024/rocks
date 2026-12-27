#include <Core/Assert.h>
#include <Core/Move.h>
#include <IkRig/IkHierarchy.h>

namespace rocks {

namespace {

bool IsFiniteIkTransform(const Transform3f& transform) noexcept {
    return transform.rotation.IsFinite() && transform.translation.IsFinite() &&
           transform.scale.IsFinite();
}

} // namespace

IkHierarchy::IkHierarchy(Allocator& allocator) noexcept
    : names_(allocator), parents_(allocator), referenceComponent_(allocator), order_(allocator),
      place_(allocator), branchSize_(allocator) {
}

Result<void> IkHierarchy::Build(const IkHierarchyInput& input) noexcept {
    const usize count = input.parents.Size();
    if (input.names.Size() != count || input.referenceLocal.Size() != count ||
        input.rawBoneCount > count) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize bone = 0; bone < count; ++bone) {
        const int32 parent = input.parents[bone];
        if (parent < -1 || parent >= static_cast<int32>(bone) ||
            !IsFiniteIkTransform(input.referenceLocal[bone])) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    IkHierarchy next(names_.GetAllocator());
    next.rawBoneCount_ = input.rawBoneCount;
    if (auto copied = next.names_.TryAppend(input.names); !copied) {
        return copied;
    }

    if (auto copied = next.parents_.TryAppend(input.parents); !copied) {
        return copied;
    }

    if (auto sized = next.referenceComponent_.TryResize(count); !sized) {
        return sized;
    }

    if (auto sized = next.order_.TryResize(count); !sized) {
        return sized;
    }

    if (auto sized = next.place_.TryResize(count); !sized) {
        return sized;
    }

    if (auto sized = next.branchSize_.TryResize(count); !sized) {
        return sized;
    }

    for (usize bone = 0; bone < count; ++bone) {
        const int32 parent = input.parents[bone];
        const Transform3d local = input.referenceLocal[bone].ToTransform3d();
        next.referenceComponent_[bone] =
            parent < 0 ? local
                       : Transform3d::MultiplyDiscardShear(
                             local, next.referenceComponent_[static_cast<usize>(parent)]);
        next.branchSize_[bone] = 1;
    }

    // 부모가 늘 앞이므로 뒤에서부터 더하면 가지의 본 수가 된다.
    for (usize bone = count; bone-- > 0;) {
        if (const int32 parent = input.parents[bone]; parent >= 0) {
            next.branchSize_[static_cast<usize>(parent)] += next.branchSize_[bone];
        }
    }

    // 앞에서부터 본의 자리를 정한다. order_의 부모 칸에 그 부모의 다음 자식이 설 자리를 잠시
    // 적어 둔다.
    uint32 nextRoot = 0;
    Array<uint32>& nextChild = next.order_;
    for (usize bone = 0; bone < count; ++bone) {
        const int32 parent = input.parents[bone];
        uint32& place = parent < 0 ? nextRoot : nextChild[static_cast<usize>(parent)];
        next.place_[bone] = place;
        place += next.branchSize_[bone];
        nextChild[bone] = next.place_[bone] + 1;
    }

    for (usize bone = 0; bone < count; ++bone) {
        next.order_[next.place_[bone]] = static_cast<uint32>(bone);
    }

    *this = Move(next);
    return Result<void>::Success();
}

int32 IkHierarchy::FindBone(Name name) const noexcept {
    if (name == Name{}) {
        return -1;
    }

    for (usize bone = 0; bone < names_.Size(); ++bone) {
        if (names_[bone] == name) {
            return static_cast<int32>(bone);
        }
    }

    return -1;
}

bool IkHierarchy::IsAncestorOrSelf(uint32 ancestor, uint32 bone) const noexcept {
    // 자리가 가지의 범위 안이면 그 가지의 본이다.
    return place_[bone] - place_[ancestor] < branchSize_[ancestor];
}

Span<const uint32> IkHierarchy::Descendants(uint32 bone) const noexcept {
    return order_.View().Slice(place_[bone] + 1, branchSize_[bone] - 1);
}

Result<void> IkHierarchy::GatherPath(uint32 ancestor, uint32 bone,
                                     Array<uint32>& out) const noexcept {
    ROCKS_ASSERT(IsAncestorOrSelf(ancestor, bone));
    out.Clear();
    usize count = 1;
    for (uint32 at = bone; at != ancestor; at = static_cast<uint32>(parents_[at])) {
        ++count;
    }

    if (auto sized = out.TryResize(count); !sized) {
        return sized;
    }

    uint32 at = bone;
    for (usize link = count; link-- > 0;) {
        out[link] = at;
        at = static_cast<uint32>(parents_[at]);
    }

    return Result<void>::Success();
}

} // namespace rocks
