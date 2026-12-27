#include "FilterBoneStep.h"
#include "FilterBoneWork.h"
#include "GoalSettingValues.h"

#include <Base/InitializerList.h>
#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <IkRig/IkMath.h>
#include <Object/Object.h>
#include <PoseRetarget/FilterBoneSettings.generated.h>
#include <PoseRetarget/RetargetDrivenCopy.h>

namespace rocks {

namespace {

using FilterDriven = RetargetDrivenCopy<FilterBoneSettings>;

bool PrepareFilterBones(FilterBoneSettings& settings) noexcept {
    return goal_settings::ClampAlphas({&settings.alpha}) &&
           goal_settings::ClampToFloor({&settings.cutoffFrequency, &settings.responsiveness,
                                        &settings.velocityCutoffFrequency},
                                       0.0f);
}

} // namespace

Result<UniquePtr<RetargetStep>> FilterBoneStep::Make(const FilterBoneSettings& settings,
                                                     Allocator& allocator) noexcept {
    using Made = Result<UniquePtr<RetargetStep>>;
    auto made = UniquePtr<FilterBoneStep>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    FilterBoneSettings& copy = made.Value()->settings_;
    copy.alpha = settings.alpha;
    copy.cutoffFrequency = settings.cutoffFrequency;
    copy.responsiveness = settings.responsiveness;
    copy.velocityCutoffFrequency = settings.velocityCutoffFrequency;
    if (auto copied = copy.bones.TryAppend(settings.bones.View()); !copied) {
        return Made::Failure(copied.Error());
    }

    return Made::Success(Move(made.Value()));
}

Result<UniquePtr<RetargetStep>> FilterBoneStep::CloneUnbound(Allocator& allocator) const noexcept {
    return Make(settings_, allocator);
}

Result<bool> FilterBoneStep::Bind(RetargetBindContext& context) noexcept {
    if (!PrepareFilterBones(settings_)) {
        context.Report(RetargetBindIssue::Kind::InvalidSetting);
        return Result<bool>::Success(false);
    }

    if (settings_.alpha <= 0.0f && !context.IsDriven()) {
        return Result<bool>::Success(false);
    }

    for (const Name name : settings_.bones) {
        const int32 bone = context.FindBone(name, RetargetSide::Target);
        bool isListed = bone < 0;
        for (const uint32 before : bones_) {
            isListed = isListed || static_cast<int32>(before) == bone;
        }

        if (isListed) {
            continue;
        }

        if (auto added = bones_.TryPushBack(static_cast<uint32>(bone)); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    algo::Sort(bones_.View(), [](uint32 left, uint32 right) noexcept { return left < right; });
    return Result<bool>::Success(!bones_.IsEmpty());
}

Result<UniquePtr<RetargetStepWork>>
FilterBoneStep::CreateWork(Allocator& allocator) const noexcept {
    using Made = Result<UniquePtr<RetargetStepWork>>;
    auto made = UniquePtr<FilterBoneWork>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    if (auto sized = made.Value()->filters.TryResize(bones_.Size()); !sized) {
        return Made::Failure(sized.Error());
    }

    return Made::Success(Move(made.Value()));
}

Result<UniquePtr<RetargetDrivenSettings>>
FilterBoneStep::CreateDrivenSettings(Allocator& allocator) const noexcept {
    return FilterDriven::Make(settings_, PrepareFilterBones, allocator);
}

bool FilterBoneStep::Run(RetargetFrame& frame, RetargetStepWork& work) const noexcept {
    const FilterBoneSettings& settings = FilterDriven::StepOf(work, settings_);
    const OneEuroSettings filter{.cutoffFrequency = static_cast<double>(settings.cutoffFrequency),
                                 .responsiveness = static_cast<double>(settings.responsiveness),
                                 .velocityCutoffFrequency =
                                     static_cast<double>(settings.velocityCutoffFrequency)};
    Array<OneEuroRotationFilter>& filters = static_cast<FilterBoneWork&>(work).filters;
    IkPose& pose = frame.target;
    bool isMoved = true;
    for (usize index = 0; index < bones_.Size(); ++index) {
        const uint32 bone = bones_[index];
        if (!pose.IsEvaluated(bone)) {
            if (frame.deltaSeconds > 0.0) {
                filters[index].Forget();
            }

            continue;
        }

        Transform3d component = pose.Component(bone);
        const Quatd filtered =
            filters[index].Update(component.rotation, frame.deltaSeconds, filter);
        // 세기가 0인 동안에도 기억은 따라간다. 세기가 올라갈 때 튀지 않는다.
        if (settings.alpha <= 0.0f) {
            continue;
        }

        component.rotation = ik_math::BlendRotation(component.rotation, filtered,
                                                    static_cast<double>(settings.alpha));
        isMoved = pose.MoveBone(bone, component) && isMoved;
    }

    return isMoved;
}

const void* FilterBoneStep::MemoryKind() const noexcept {
    return NativeTypeKey<FilterBoneStep>();
}

void FilterBoneStep::CarryMemory(const RetargetStep& before, RetargetStepWork& beforeWork,
                                 RetargetStepWork& work) const noexcept {
    const Array<uint32>& oldBones = static_cast<const FilterBoneStep&>(before).bones_;
    const Array<OneEuroRotationFilter>& oldFilters =
        static_cast<const FilterBoneWork&>(beforeWork).filters;
    Array<OneEuroRotationFilter>& filters = static_cast<FilterBoneWork&>(work).filters;
    for (usize index = 0; index < bones_.Size(); ++index) {
        for (usize old = 0; old < oldBones.Size(); ++old) {
            if (oldBones[old] == bones_[index]) {
                filters[index] = oldFilters[old];
            }
        }
    }
}

} // namespace rocks
