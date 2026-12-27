#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <IkRig/IkMath.h>
#include <PoseRetarget/RetargetChain.h>

namespace rocks {

namespace {

// 이보다 짧은 사슬은 길이로 비율을 재지 않는다(cm).
constexpr double MinimumChainLength = 1.0e-4;
// 비율이 이보다 가까우면 같은 곳으로 본다.
constexpr double SameRatio = 1.0e-4;

} // namespace

Transform3d RetargetChainPoint::Sample(Span<const Transform3d> transforms) const noexcept {
    const Transform3d& before = transforms[link];
    if (alpha <= 0.0) {
        return Transform3d(before.rotation, before.translation, Vec3d::One());
    }

    const Transform3d& after = transforms[link + 1];
    return Transform3d(ik_math::BlendRotation(before.rotation, after.rotation, alpha),
                       Lerp(before.translation, after.translation, alpha), Vec3d::One());
}

RetargetChain::RetargetChain(Allocator& allocator) noexcept
    : bones_(allocator), ratios_(allocator) {
}

Result<void> RetargetChain::Build(const IkHierarchy& hierarchy, const IkRigChain& chain,
                                  uint32 start, uint32 end) noexcept {
    name_ = chain.name;
    goal_ = chain.goal;
    parentBone_ = hierarchy.ParentIndex(start);
    if (auto gathered = hierarchy.GatherPath(start, end, bones_); !gathered) {
        return gathered;
    }

    const usize count = bones_.Size();
    if (auto sized = ratios_.TryResize(count); !sized) {
        return sized;
    }

    length_ = 0.0;
    ratios_[0] = 0.0;
    for (usize link = 1; link < count; ++link) {
        length_ += Distance(hierarchy.ReferenceComponent(bones_[link - 1]).translation,
                            hierarchy.ReferenceComponent(bones_[link]).translation);
        ratios_[link] = length_;
    }

    if (count == 1) {
        ratios_[0] = 1.0;
        return Result<void>::Success();
    }

    for (usize link = 0; link < count; ++link) {
        ratios_[link] = length_ > MinimumChainLength
                            ? ratios_[link] / length_
                            : static_cast<double>(link) / static_cast<double>(count - 1);
    }

    return Result<void>::Success();
}

RetargetChainPoint RetargetChain::PointAt(double ratio) const noexcept {
    const uint32 last = static_cast<uint32>(ratios_.Size()) - 1;
    if (last == 0 || ratio < SameRatio) {
        return {0, 0.0};
    }

    if (ratio > 1.0 - SameRatio) {
        return {last, 0.0};
    }

    // 끝의 비율은 1이라 늘 찾는다.
    uint32 after = 1;
    while (after < last && ratios_[after] <= ratio) {
        ++after;
    }

    const double before = ratios_[after - 1];
    return {after - 1, (ratio - before) / (ratios_[after] - before)};
}

uint32 RetargetChain::NearestLink(double ratio) const noexcept {
    uint32 nearest = 0;
    for (uint32 link = 1; link < ratios_.Size(); ++link) {
        if (math::Abs(ratios_[link] - ratio) < math::Abs(ratios_[nearest] - ratio)) {
            nearest = link;
        }
    }

    return nearest;
}

RetargetChainPoint RetargetChain::PointIn(const RetargetChain& other, uint32 link) const noexcept {
    return HasSameRatios(other) ? RetargetChainPoint{link, 0.0} : other.PointAt(ratios_[link]);
}

uint32 RetargetChain::NearestIn(const RetargetChain& other, uint32 link) const noexcept {
    return HasSameRatios(other) ? link : other.NearestLink(ratios_[link]);
}

bool RetargetChain::HasSameRatios(const RetargetChain& other) const noexcept {
    if (ratios_.Size() != other.ratios_.Size()) {
        return false;
    }

    for (usize link = 0; link < ratios_.Size(); ++link) {
        if (math::Abs(ratios_[link] - other.ratios_[link]) > SameRatio) {
            return false;
        }
    }

    return true;
}

} // namespace rocks
