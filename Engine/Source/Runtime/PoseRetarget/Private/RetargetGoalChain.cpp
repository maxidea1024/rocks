#include <Core/Assert.h>
#include <IkRig/IkMath.h>
#include <PoseRetarget/RetargetGoalChain.h>

namespace rocks {

namespace {

// 두 끝이 이보다 가까우면 펴진 정도를 잴 수 없다(cm).
constexpr double MinimumGoalChainLength = 1.0e-4;

double ReachOf(const RetargetSkeleton& skeleton, const RetargetChain& chain) noexcept {
    const Span<const uint32> bones = chain.Bones();
    return Distance(skeleton.PoseComponent(bones[0]).translation,
                    skeleton.PoseComponent(bones.Last()).translation);
}

} // namespace

RetargetGoalChain::RetargetGoalChain(const RetargetSkeleton& source, const RetargetSkeleton& target,
                                     const RetargetChainPair& pair, uint32 goal) noexcept
    : source_(&source.Chains()[pair.source]), target_(&target.Chains()[pair.target]), goal_(goal) {
    const double sourceReach = ReachOf(source, *source_);
    const double targetReach = ReachOf(target, *target_);
    if (sourceReach > MinimumGoalChainLength && targetReach > MinimumGoalChainLength) {
        reach_ = targetReach / sourceReach;
    }

    const Quatd sourceEnd =
        ik_math::Renormalize(source.PoseComponent(source_->Bones().Last()).rotation);
    const Quatd targetEnd =
        ik_math::Renormalize(target.PoseComponent(target_->Bones().Last()).rotation);
    toTarget_ = sourceEnd.Conjugate() * targetEnd;
}

const Transform3d& RetargetGoalChain::SourceEnd(const RetargetGoalFrame& frame) const noexcept {
    return frame.source[source_->Bones().Last()];
}

Vec3d RetargetGoalChain::Root(const RetargetGoalFrame& frame) const noexcept {
    return frame.target.Component(target_->Bones()[0]).translation -
           frame.pelvis.correction * (Vec3d::One() - frame.pelvis.ikFollow);
}

Vec3d RetargetGoalChain::BasePosition(const RetargetGoalFrame& frame) const noexcept {
    ROCKS_ASSERT(HasBasePosition());
    const Vec3d start = frame.source[source_->Bones()[0]].translation;
    return Root(frame) + (SourceEnd(frame).translation - start) * reach_;
}

Quatd RetargetGoalChain::BaseRotation(const RetargetGoalFrame& frame) const noexcept {
    return SourceEnd(frame).rotation * toTarget_;
}

} // namespace rocks
