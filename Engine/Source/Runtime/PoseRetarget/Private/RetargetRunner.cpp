#include "StepDrivers.h"
#include "StepMemory.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <PoseRetarget/RetargetFrame.h>
#include <PoseRetarget/RetargetRunner.h>

namespace rocks {

namespace {

Transform3d Unscaled(const Transform3d& transform) noexcept {
    return Transform3d(transform.rotation, transform.translation, Vec3d::One());
}

// 회전과 이동만 남긴다. 유한하지 않으면 움직이지 않은 것이다.
Transform3d ReadMotion(const Transform3d& motion, RetargetResult& result) noexcept {
    auto rotation = motion.rotation.TryNormalize();
    if (!rotation || !motion.translation.IsFinite()) {
        result.hasInvalidMotion = true;
        return Transform3d::Identity();
    }

    return Transform3d(rotation.Value(), motion.translation, Vec3d::One());
}

double ReadTime(double deltaSeconds, RetargetResult& result) noexcept {
    if (!math::IsFinite(deltaSeconds) || deltaSeconds < 0.0) {
        result.hasInvalidTime = true;
        return 0.0;
    }

    return deltaSeconds;
}

bool HaveSameMeshes(const RetargetBinding& left, const RetargetBinding& right) noexcept {
    return left.Source().Hierarchy().HasSameBones(right.Source().Hierarchy()) &&
           left.Target().Hierarchy().HasSameBones(right.Target().Hierarchy());
}

} // namespace

RetargetRunner::RetargetRunner(Allocator& allocator) noexcept
    : allocator_(&allocator), source_(allocator), target_(allocator), works_(allocator),
      isRunning_(allocator) {
}

// 작업 메모리와 pose가 연결을 가리킬 수 있으므로, 앞의 연결은 마지막에 놓는다.
RetargetRunner& RetargetRunner::operator=(RetargetRunner&& other) noexcept {
    if (this != &other) {
        works_ = Move(other.works_);
        target_ = Move(other.target_);
        source_ = Move(other.source_);
        binding_ = Move(other.binding_);
        isRunning_ = Move(other.isRunning_);
        lastResult_ = other.lastResult_;
        lastLod_ = other.lastLod_;
        hasRun_ = other.hasRun_;
        allocator_ = other.allocator_;
    }

    return *this;
}

Result<void> RetargetRunner::Bind(SharedPtr<const RetargetBinding> binding) noexcept {
    return Connect(Move(binding), false);
}

Result<void> RetargetRunner::SwitchProfiles(SharedPtr<const RetargetBinding> binding) noexcept {
    return Connect(Move(binding), true);
}

Result<void> RetargetRunner::Connect(SharedPtr<const RetargetBinding> binding,
                                     bool keepsMemory) noexcept {
    ROCKS_ASSERT(binding.Get() != nullptr);
    if (binding.Get() == binding_.Get()) {
        return Result<void>::Success();
    }

    // 실패하면 앞의 연결이 남도록 따로 만들어 옮긴다.
    IkPose target(*allocator_);
    if (auto prepared = target.Prepare(binding->Target().Hierarchy()); !prepared) {
        return prepared;
    }

    Array<Transform3d> source(*allocator_);
    if (auto sized = source.TryResize(binding->Source().Hierarchy().BoneCount()); !sized) {
        return sized;
    }

    Array<UniquePtr<RetargetStepWork>> works(*allocator_);
    for (const RetargetBinding::Step& entry : binding->Steps()) {
        auto work = retarget_detail::CreateStepWork(entry, *allocator_);
        if (!work) {
            return Result<void>::Failure(work.Error());
        }

        if (auto added = works.TryPushBack(Move(work.Value())); !added) {
            return added;
        }
    }

    Array<bool> isRunning(*allocator_);
    if (auto sized = isRunning.TryResize(works.Size()); !sized) {
        return sized;
    }

    // 여기부터는 실패하지 않는다. 앞의 기억을 옮겨도 된다.
    if (keepsMemory && binding_.Get() != nullptr && HaveSameMeshes(*binding_, *binding)) {
        CarryStepMemory(binding_->Steps(), works_, binding->Steps(), works);
    }

    works_ = Move(works);
    target_ = Move(target);
    source_ = Move(source);
    binding_ = Move(binding);
    isRunning_ = Move(isRunning);
    hasRun_ = false;
    return Result<void>::Success();
}

void RetargetRunner::Forget() noexcept {
    for (const UniquePtr<RetargetStepWork>& work : works_) {
        work->Forget();
    }
}

RetargetResult RetargetRunner::Run(const RetargetInput& input,
                                   Span<Transform3f> targetLocal) noexcept {
    ROCKS_ASSERT(binding_.Get() != nullptr);
    target_.Load(binding_->Target().PoseLocal());
    return RunLoaded(input, targetLocal);
}

RetargetResult RetargetRunner::Run(const RetargetInput& input, Span<Transform3f> targetLocal,
                                   Span<const uint16> evaluated) noexcept {
    ROCKS_ASSERT(binding_.Get() != nullptr);
    target_.Load(binding_->Target().PoseLocal(), evaluated);
    return RunLoaded(input, targetLocal);
}

RetargetResult RetargetRunner::RunLoaded(const RetargetInput& input,
                                         Span<Transform3f> targetLocal) noexcept {
    RetargetResult result;
    LoadSource(input, result);
    RetargetFrame frame{.source = source_.View(),
                        .target = target_,
                        .pelvis = {.scale = binding_->PelvisScale()},
                        .deltaSeconds = ReadTime(input.deltaSeconds, result),
                        .curves = input.curves,
                        .componentMotion = ReadMotion(input.componentMotion, result),
                        .gameValues = input.gameValues,
                        .lod = input.lod,
                        .isIkEnabled = input.isIkEnabled};
    const Span<const RetargetBinding::Step> steps = binding_->Steps();
    for (usize index = 0; index < steps.Size(); ++index) {
        const RetargetBinding::Step& entry = steps[index];
        const bool isRunning = retarget_detail::PrepareStepWork(entry, frame, *works_[index]);
        isRunning_[index] = isRunning;
        if (isRunning && !entry.step->Run(frame, *works_[index]) &&
            result.rejectedStep == RetargetResult::None) {
            result.rejectedStep = entry.index;
        }
    }

    result.missingCurve = frame.missingCurve;
    result.missingGameValue = frame.missingGameValue;
    target_.Store(targetLocal);
    lastResult_ = result;
    lastLod_ = input.lod;
    hasRun_ = true;
    return result;
}

Result<void> RetargetRunner::Describe(RetargetRunInfo& out) const noexcept {
    out.Clear();
    // 옮겨 간 러너는 연결이 없다.
    if (!hasRun_ || binding_.Get() == nullptr) {
        return Result<void>::Success();
    }

    out.hasRun = true;
    out.result = lastResult_;
    const Span<const RetargetBinding::Step> steps = binding_->Steps();
    for (usize index = 0; index < steps.Size(); ++index) {
        const RetargetBinding::Step& entry = steps[index];
        auto described =
            isRunning_[index]
                ? entry.step->Describe(*works_[index], entry.index, out)
                : out.resting.TryPushBack(
                      {.step = entry.index,
                       .reason = retarget_detail::RestReasonOf(lastLod_, entry.lodLimit)});
        if (!described) {
            return described;
        }
    }

    return Result<void>::Success();
}

void RetargetRunner::LoadSource(const RetargetInput& input, RetargetResult& result) noexcept {
    const RetargetSkeleton& skeleton = binding_->Source();
    const RetargetPoseScale& scale = skeleton.PoseScale();
    // 크기를 바꾸기 앞의 리타깃 pose다.
    const auto referenceOf = [&](uint32 bone) noexcept {
        Transform3d reference = Unscaled(skeleton.PoseComponent(bone));
        if (!scale.IsIdentity()) {
            reference.translation = scale.Unscale(reference.translation, scale.restPivot);
        }

        return reference;
    };
    const IkHierarchy& hierarchy = skeleton.Hierarchy();
    ROCKS_ASSERT(input.source.Size() == source_.Size());
    usize next = 0;
    for (uint32 bone = 0; bone < source_.Size(); ++bone) {
        const bool isGiven =
            input.sourceEvaluated.IsEmpty() ||
            (next < input.sourceEvaluated.Size() && input.sourceEvaluated[next] == bone);
        if (isGiven) {
            ++next;
            const Transform3f& given = input.source[bone];
            auto rotation = Quatd(given.rotation).TryNormalize();
            if (rotation && given.translation.IsFinite()) {
                source_[bone] =
                    Transform3d(rotation.Value(), Vec3d(given.translation), Vec3d::One());
                continue;
            }

            if (result.invalidSourceBone == RetargetResult::None) {
                result.invalidSourceBone = bone;
            }
        }

        // 값이 없는 본은 리타깃 pose의 모양으로 부모에 잇는다.
        const Transform3d reference = referenceOf(bone);
        const int32 parent = hierarchy.ParentIndex(bone);
        source_[bone] =
            parent < 0
                ? reference
                : Transform3d::MultiplyDiscardShear(
                      reference.RelativeToDiscardShear(referenceOf(static_cast<uint32>(parent))),
                      source_[static_cast<usize>(parent)]);
    }

    if (scale.IsIdentity()) {
        return;
    }

    const Vec3d pivot = scale.PivotAt(
        scale.pivotBone < 0 ? Vec3d::Zero()
                            : source_[static_cast<usize>(scale.pivotBone)].translation);
    for (Transform3d& bone : source_) {
        bone.translation = scale.Scale(bone.translation, pivot);
    }
}

} // namespace rocks
