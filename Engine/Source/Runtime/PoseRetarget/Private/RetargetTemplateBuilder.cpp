#include "PoseRetargetLog.h"
#include "PoseRetargetRead.h"
#include "RetargetTemplateBuilder.h"

#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <IkRig/IkRigTemplate.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetarget/PoseRetargetBuild.h>
#include <PoseRetarget/RetargetStepDefinition.generated.h>

namespace rocks {

namespace {

// 에셋 id의 글자가 넉넉히 들어가는 크기다.
constexpr usize RetargetIdTextBytes = 64;
// 잘못이 있는 칸의 글자가 넉넉히 들어가는 크기다. 예:
// steps[12].goalSteps[3].settings.chains[13].globalRotationOffset.
constexpr usize RetargetPlaceBytes = 128;
// 잘못의 설명까지 넉넉히 들어가는 크기다.
constexpr usize RetargetIssueBytes = 256;

// 지금 만드는 step의 자리를 out 끝에 더한다. 예: steps[1].goalSteps[0].
void AppendStepPlace(const RetargetStepCreateContext& context, uint32 goalStep,
                     StringBuilderBase& out) noexcept {
    PoseRetargetIssue at(context.GetAllocator());
    at.step = context.StepIndex();
    at.goalStep = goalStep;
    retarget_detail::AppendRetargetIssuePlace(at, out);
}

} // namespace

RetargetTemplateBuilder::RetargetTemplateBuilder(ObjectRegistry& assets,
                                                 const ObjectAccessContext& access,
                                                 Allocator& allocator, ObjectHandle retarget,
                                                 RetargetBuildCache& cache) noexcept
    : RetargetStepCreateContext(assets, access, allocator), handle_(retarget), cache_(cache),
      name_(allocator) {
}

Result<void> RetargetTemplateBuilder::Activate(const RetargetBuildOptions& options,
                                               Array<uint32>& out) noexcept {
    bool isRead = false;
    return retarget_detail::ReadRetargetObject<PoseRetarget>(
        assets_, access_, handle_, isRead, [&](const PoseRetarget& retarget) noexcept {
            if (auto named = ReadName(retarget); !named) {
                return named;
            }

            RetargetProfileSet profiles(retarget, handle_, allocator_);
            auto activated = options.usesDefaultProfiles
                                 ? profiles.ActivateDefaults()
                                 : ActivateNames(retarget, options.profiles, profiles);
            return activated ? out.TryAppend(profiles.Active()) : Move(activated);
        });
}

Result<SharedPtr<const RetargetTemplate>>
RetargetTemplateBuilder::Build(Span<const uint32> active, bool warnsIssues) noexcept {
    using Made = Result<SharedPtr<const RetargetTemplate>>;
    auto made = SharedPtr<RetargetTemplate>::TryMake(allocator_, allocator_);
    if (!made) {
        return Made::Failure(made.Error());
    }

    output_ = made.Value().Get();
    bool isRead = false;
    auto filled = retarget_detail::ReadRetargetObject<PoseRetarget>(
        assets_, access_, handle_, isRead, [&](const PoseRetarget& retarget) noexcept {
            retarget_ = &retarget;
            return Fill(retarget, active, warnsIssues);
        });
    return filled ? Made::Success(Move(made.Value())) : Made::Failure(filled.Error());
}

Result<SharedPtr<const IkRigTemplate>> RetargetTemplateBuilder::Rig(ObjectHandle rig) noexcept {
    using Made = Result<SharedPtr<const IkRigTemplate>>;
    const ObjectHandle wanted = rig.IsNull() ? retarget_->targetRig.Handle() : rig;
    for (const RetargetBuildCache::Rig& built : cache_.rigs) {
        if (built.handle == wanted) {
            return Made::Success(SharedPtr<const IkRigTemplate>(built.rig));
        }
    }

    auto made = BuildIkRigTemplate(assets_, access_, wanted, allocator_);
    if (!made) {
        return made;
    }

    if (auto added = cache_.rigs.TryPushBack(RetargetBuildCache::Rig{wanted, made.Value()});
        !added) {
        return Made::Failure(added.Error());
    }

    return made;
}

const RetargetPose* RetargetTemplateBuilder::FindTargetPose(Name name) const noexcept {
    return retarget_detail::FindRetargetPose(retarget_->targetPoses, name);
}

// 패키지의 대표 에셋은 이름이 비어 있으므로 에셋 id로 부른다.
Result<void> RetargetTemplateBuilder::ReadName(const PoseRetarget& retarget) noexcept {
    if (auto named = assets_.GetName(access_, handle_, name_); !named) {
        return named;
    }

    if (name_.IsEmpty()) {
        StringBuilder<RetargetIdTextBytes> text(allocator_);
        if (auto formatted = text.TryAppendFormat("{}", retarget.Id()); !formatted) {
            return formatted;
        }

        if (auto assigned = name_.TryAssign(text.View()); !assigned) {
            return assigned;
        }
    }

    assetName_ = name_.View();
    return Result<void>::Success();
}

Result<void> RetargetTemplateBuilder::ActivateNames(const PoseRetarget& retarget,
                                                    Span<const Name> names,
                                                    RetargetProfileSet& out) noexcept {
    for (const Name name : names) {
        const uint32 profile = RetargetProfileSet::Find(retarget.profiles.View(), name);
        auto done = profile == RetargetProfileSet::NoProfile ? WarnUnknownProfile(name)
                                                             : out.Activate(profile);
        if (!done) {
            return done;
        }
    }

    return Result<void>::Success();
}

Result<void> RetargetTemplateBuilder::WarnUnknownProfile(Name name) noexcept {
    for (const Name known : cache_.unknownProfiles) {
        if (known == name) {
            return Result<void>::Success();
        }
    }

    // 적지 못하면 알리지도 않는다. 다시 찾을 때 한 번 알린다.
    if (auto added = cache_.unknownProfiles.TryPushBack(name); !added) {
        return added;
    }

    NamePool* const names = assets_.Names();
    auto text =
        names != nullptr ? names->Acquire(name) : Result<NameLease>::Failure(ErrorCode::NotReady);
    Log::Warning(LogPoseRetarget, "Pose Retarget ({Asset}): there is no profile \"{Profile}\"",
                 assetName_, text ? text.Value().View() : StringView());
    return Result<void>::Success();
}

Result<void> RetargetTemplateBuilder::Fill(const PoseRetarget& retarget, Span<const uint32> active,
                                           bool warnsIssues) noexcept {
    if (auto named = output_->name.TryAssign(assetName_); !named) {
        return named;
    }

    if (warnsIssues && !cache_.hasWarnedIssues) {
        if (auto warned = WarnIssues(retarget); !warned) {
            return warned;
        }
    }

    RetargetProfileSet profiles(retarget, handle_, allocator_);
    if (auto restored = profiles.Restore(active); !restored) {
        return restored;
    }

    for (const uint32 profile : profiles.Active()) {
        if (auto added = output_->profiles.TryPushBack(retarget.profiles[profile].name); !added) {
            return added;
        }
    }

    if (auto filled = FillRig(retarget.sourceRig.Handle(), retarget.sourcePoses,
                              profiles.PoseName(RetargetSide::Source), output_->source);
        !filled) {
        return filled;
    }

    if (auto filled = FillRig(retarget.targetRig.Handle(), retarget.targetPoses,
                              profiles.PoseName(RetargetSide::Target), output_->target);
        !filled) {
        return filled;
    }

    if (auto copied = output_->chainMap.TryAppend(retarget.chainMap.View()); !copied) {
        return copied;
    }

    output_->sourceScale = retarget.sourceScale;
    output_->curves.copiesSource = retarget.curves.copiesSource;
    if (auto copied = output_->curves.maps.TryAppend(retarget.curves.maps.View()); !copied) {
        return copied;
    }

    profiles_ = &profiles;
    auto added = AddSteps(retarget.steps.View());
    profiles_ = nullptr;
    return added;
}

Result<void> RetargetTemplateBuilder::WarnIssues(const PoseRetarget& retarget) noexcept {
    Array<PoseRetargetIssue> issues(allocator_);
    if (auto checked =
            retarget_detail::CheckPoseRetarget(assets_, access_, handle_, retarget, issues);
        !checked) {
        return checked;
    }

    // 여기부터는 실패하지 않는다.
    cache_.hasWarnedIssues = true;
    for (const PoseRetargetIssue& issue : issues) {
        StringBuilder<RetargetIssueBytes> text(allocator_);
        AppendPoseRetargetIssue(issue, text);
        Log::Warning(LogPoseRetarget, "Pose Retarget ({Asset}): {Issue}", assetName_, text.View());
    }

    return Result<void>::Success();
}

Result<void> RetargetTemplateBuilder::FillRig(ObjectHandle rig, const Array<RetargetPose>& poses,
                                              Name poseName, RetargetRig& out) noexcept {
    if (rig.IsNull()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto made = Rig(rig);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    out.pelvisBone = made.Value()->PelvisBone();
    out.rootBone = made.Value()->RootBone();
    if (auto copied = out.chains.TryAppend(made.Value()->Chains()); !copied) {
        return copied;
    }

    // 없는 pose는 검사가 알렸다. 메시의 기준 pose를 쓴다.
    const RetargetPose* const pose = retarget_detail::FindRetargetPose(poses, poseName);
    if (pose == nullptr) {
        return Result<void>::Success();
    }

    out.pose.name = pose->name;
    out.pose.pelvisOffset = pose->pelvisOffset;
    return out.pose.rotations.TryAppend(pose->rotations.View());
}

Result<void> RetargetTemplateBuilder::AddSteps(Span<const ObjectHandle> definitions) noexcept {
    for (usize index = 0; index < definitions.Size(); ++index) {
        step_ = static_cast<uint32>(index);
        auto created = retarget_detail::CreateFromDefinition<RetargetStepDefinition>(
            *this, definitions[index], PoseRetargetIssue::None,
            [&](int32 lod, UniquePtr<RetargetStep> step,
                SharedPtr<const RetargetStepDrivers> drivers) noexcept {
                return output_->steps.TryPushBack(
                    RetargetTemplate::Step{step_, lod, Move(step), Move(drivers)});
            });
        if (!created) {
            return created;
        }
    }

    return Result<void>::Success();
}

void retarget_detail::WarnProfilesNotUsed(const RetargetStepCreateContext& context, uint32 goalStep,
                                          ErrorCode error) noexcept {
    StringBuilder<RetargetPlaceBytes> place(context.GetAllocator());
    AppendStepPlace(context, goalStep, place);
    Log::Warning(LogPoseRetarget,
                 "Pose Retarget ({Asset}): the step can't be copied, so the profiles don't change "
                 "it: {Error} ({Place})",
                 context.AssetName(), ErrorCodeName(error), place.View());
}

void retarget_detail::WarnStepNotCreated(const RetargetStepCreateContext& context, uint32 goalStep,
                                         ErrorCode error) noexcept {
    StringBuilder<RetargetPlaceBytes> place(context.GetAllocator());
    AppendStepPlace(context, goalStep, place);
    Log::Warning(LogPoseRetarget,
                 "Pose Retarget ({Asset}): the step can't be created: {Error} "
                 "({Place})",
                 context.AssetName(), ErrorCodeName(error), place.View());
}

Result<SharedPtr<const RetargetTemplate>>
BuildRetargetTemplate(ObjectRegistry& assets, const ObjectAccessContext& access,
                      ObjectHandle retarget, Allocator& allocator,
                      const RetargetBuildOptions& options) noexcept {
    RetargetBuildCache cache(allocator);
    RetargetTemplateBuilder builder(assets, access, allocator, retarget, cache);
    Array<uint32> active(allocator);
    if (auto activated = builder.Activate(options, active); !activated) {
        return Result<SharedPtr<const RetargetTemplate>>::Failure(activated.Error());
    }

    return builder.Build(active.View(), options.warnsIssues);
}

} // namespace rocks
