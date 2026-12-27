#include "ChainMoveWork.h"
#include "GoalSettingValues.h"
#include "StretchChainStep.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <PoseRetarget/RetargetDrivenCopy.h>
#include <PoseRetarget/StretchChainSettings.generated.h>

namespace rocks {

namespace {

// 사슬이 이보다 짧으면 늘일 방향이 없다(cm).
constexpr double MinimumStretchedLength = 1.0e-4;

using StretchDriven = RetargetDrivenCopy<RetargetNoSettings, StretchChainSettings>;

bool PrepareStretch(StretchChainSettings& settings) noexcept {
    return goal_settings::ClampAlphas({&settings.matchSourceLength}) &&
           goal_settings::ClampToFloor({&settings.lengthScale}, 0.0f);
}

bool StretchesChain(const StretchChainSettings& settings) noexcept {
    return settings.isEnabled &&
           (settings.matchSourceLength != 0.0f || settings.lengthScale != 1.0f);
}

} // namespace

Result<UniquePtr<RetargetStep>> StretchChainStep::Make(const StretchChainStepSettings& settings,
                                                       Allocator& allocator) noexcept {
    using Made = Result<UniquePtr<RetargetStep>>;
    auto made = UniquePtr<StretchChainStep>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    if (auto copied = made.Value()->settings_.chains.TryAppend(settings.chains.View()); !copied) {
        return Made::Failure(copied.Error());
    }

    return Made::Success(Move(made.Value()));
}

Result<UniquePtr<RetargetStep>>
StretchChainStep::CloneUnbound(Allocator& allocator) const noexcept {
    return Make(settings_, allocator);
}

Result<bool> StretchChainStep::Bind(RetargetBindContext& context) noexcept {
    target_ = &context.Target();
    if (auto bound = BindStepChains(
            context, settings_.chains, PrepareStretch,
            [&](const StretchChainSettings& settings) noexcept {
                return settings.matchSourceLength > 0.0f &&
                       !context.IsDriven(settings.chain, "matchSourceLength");
            },
            chains_);
        !bound) {
        return Result<bool>::Failure(bound.Error());
    }

    for (usize index = chains_.Size(); index > 0; --index) {
        const StretchChainSettings& settings = chains_[index - 1].settings;
        if (!StretchesChain(settings) && !context.IsRowDriven(settings.chain)) {
            if (auto removed = chains_.TryRemoveAt(index - 1, 1); !removed) {
                return Result<bool>::Failure(removed.Error());
            }

            continue;
        }

        // 원본에 맞추지 않는 프레임에는 짝이 없어도 늘인다.
        if (chains_[index - 1].source == nullptr &&
            context.IsDriven(settings.chain, "matchSourceLength")) {
            context.Report(RetargetBindIssue::Kind::UnmappedChain, settings.chain);
        }
    }

    return Result<bool>::Success(!chains_.IsEmpty());
}

Result<UniquePtr<RetargetStepWork>>
StretchChainStep::CreateWork(Allocator& allocator) const noexcept {
    return ChainMoveWork::Make(LongestStepChain(chains_), allocator);
}

double StretchChainStep::TargetLength(const IkPose& pose, const RetargetChain& chain,
                                      usize count) const noexcept {
    const Span<const uint32> bones = chain.Bones();
    double length = 0.0;
    double rest = 0.0;
    double leftOut = 0.0;
    for (usize link = 1; link < bones.Size(); ++link) {
        const double own = Distance(target_->PoseComponent(bones[link - 1]).translation,
                                    target_->PoseComponent(bones[link]).translation);
        if (link < count) {
            length += Distance(pose.Component(bones[link - 1]).translation,
                               pose.Component(bones[link]).translation);
            rest += own;
        } else {
            leftOut += own;
        }
    }

    // LOD로 빠진 뼈도 남은 뼈만큼 늘어났다고 본다. 앞의 step이 사슬을 고르게 늘였으면 LOD가
    // 바뀌어도 남은 본의 결과가 같다.
    return length + leftOut * (rest > MinimumStretchedLength ? length / rest : 1.0);
}

Result<UniquePtr<RetargetDrivenSettings>>
StretchChainStep::CreateDrivenSettings(Allocator& allocator) const noexcept {
    return StretchDriven::Make({}, nullptr, chains_, PrepareStretch, allocator);
}

bool StretchChainStep::Run(RetargetFrame& frame, RetargetStepWork& work) const noexcept {
    ChainMoveWork& own = static_cast<ChainMoveWork&>(work);
    IkPose& pose = frame.target;
    bool isMoved = true;
    for (usize index = 0; index < chains_.Size(); ++index) {
        const StepChainBinding<StretchChainSettings>& entry = chains_[index];
        const StretchChainSettings& settings = StretchDriven::RowOf(work, index, entry.settings);
        if (!StretchesChain(settings) ||
            (settings.matchSourceLength > 0.0f && entry.source == nullptr)) {
            continue;
        }

        const Span<const uint32> bones = entry.target->Bones();
        const usize count = EvaluatedLinks(pose, bones);
        const double length = TargetLength(pose, *entry.target, count);
        if (count < 2 || length <= MinimumStretchedLength) {
            continue;
        }

        double wanted = length;
        if (settings.matchSourceLength > 0.0f) {
            double sourceLength = 0.0;
            const Span<const uint32> sourceBones = entry.source->Bones();
            for (usize link = 1; link < sourceBones.Size(); ++link) {
                sourceLength += Distance(frame.source[sourceBones[link - 1]].translation,
                                         frame.source[sourceBones[link]].translation);
            }

            wanted += (sourceLength - length) * static_cast<double>(settings.matchSourceLength);
        }

        const double scale = wanted / length * static_cast<double>(settings.lengthScale);
        own.positions[0] = pose.Component(bones[0]).translation;
        own.rotations[0] = pose.Component(bones[0]).rotation;
        for (usize link = 1; link < count; ++link) {
            const Transform3d& bone = pose.Component(bones[link]);
            own.positions[link] =
                own.positions[link - 1] +
                (bone.translation - pose.Component(bones[link - 1]).translation) * scale;
            own.rotations[link] = bone.rotation;
        }

        isMoved = pose.MoveBones(bones.Left(count), own.positions.View().Left(count),
                                 own.rotations.View().Left(count)) &&
                  isMoved;
    }

    return isMoved;
}

} // namespace rocks
