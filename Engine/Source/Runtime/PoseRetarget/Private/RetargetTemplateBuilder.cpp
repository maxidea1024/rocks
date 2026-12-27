#include "PoseRetargetLog.h"
#include "PoseRetargetRead.h"

#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <IkRig/IkRigTemplate.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetarget/PoseRetargetBuild.h>
#include <PoseRetarget/RetargetStepCreateContext.h>
#include <PoseRetarget/RetargetStepDefinition.generated.h>

// 리타깃 에셋의 실행 사본 만들기다(Docs/Design/PoseRetarget 5.1절).
namespace rocks {

namespace {

// 에셋 id의 글자가 넉넉히 들어가는 크기다.
constexpr usize RetargetIdTextBytes = 64;
// 잘못이 있는 칸의 글자가 넉넉히 들어가는 크기다. 예:
// steps[12].goalSteps[3].settings.chains[13].globalRotationOffset.
constexpr usize RetargetPlaceBytes = 128;
// 잘못의 설명까지 넉넉히 들어가는 크기다.
constexpr usize RetargetIssueBytes = 256;

// 실행 사본 하나를 만드는 동안의 상태다.
class RetargetTemplateBuilder final : public RetargetStepCreateContext {
public:
    RetargetTemplateBuilder(ObjectRegistry& assets, const ObjectAccessContext& access,
                            Allocator& allocator) noexcept
        : RetargetStepCreateContext(assets, access, allocator), rigs_(allocator) {
    }

    Result<SharedPtr<const RetargetTemplate>> Build(ObjectHandle handle,
                                                    const RetargetBuildOptions& options) noexcept {
        using Made = Result<SharedPtr<const RetargetTemplate>>;
        auto made = SharedPtr<RetargetTemplate>::TryMake(allocator_, allocator_);
        if (!made) {
            return Made::Failure(made.Error());
        }

        output_ = made.Value().Get();
        bool isRead = false;
        auto filled = retarget_detail::ReadRetargetObject<PoseRetarget>(
            assets_, access_, handle, isRead, [&](const PoseRetarget& retarget) noexcept {
                retarget_ = &retarget;
                return Fill(handle, retarget, options);
            });
        return filled ? Made::Success(Move(made.Value())) : Made::Failure(filled.Error());
    }

    Result<SharedPtr<const IkRigTemplate>> Rig(ObjectHandle rig) noexcept override {
        using Made = Result<SharedPtr<const IkRigTemplate>>;
        const ObjectHandle wanted = rig.IsNull() ? retarget_->targetRig.Handle() : rig;
        for (const BuiltRig& built : rigs_) {
            if (built.handle == wanted) {
                return Made::Success(SharedPtr<const IkRigTemplate>(built.rig));
            }
        }

        auto made = BuildIkRigTemplate(assets_, access_, wanted, allocator_);
        if (!made) {
            return made;
        }

        if (auto added = rigs_.TryPushBack(BuiltRig{wanted, made.Value()}); !added) {
            return Made::Failure(added.Error());
        }

        return made;
    }

    const RetargetPose* FindTargetPose(Name name) const noexcept override {
        return retarget_detail::FindRetargetPose(retarget_->targetPoses, name);
    }

private:
    struct BuiltRig {
        ObjectHandle handle;
        SharedPtr<const IkRigTemplate> rig;
    };

    Result<void> Fill(ObjectHandle handle, const PoseRetarget& retarget,
                      const RetargetBuildOptions& options) noexcept {
        if (auto named = NameOutput(handle, retarget); !named) {
            return named;
        }

        assetName_ = output_->name.View();
        if (options.warnsIssues) {
            if (auto warned = WarnIssues(handle, retarget); !warned) {
                return warned;
            }
        }

        RetargetProfileSet profiles(retarget, handle, allocator_);
        if (auto active = Activate(options, retarget, profiles); !active) {
            return active;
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

    Result<void> Activate(const RetargetBuildOptions& options, const PoseRetarget& retarget,
                          RetargetProfileSet& out) const noexcept {
        if (options.usesDefaultProfiles) {
            return out.ActivateDefaults();
        }

        for (const Name name : options.profiles) {
            const uint32 profile = RetargetProfileSet::Find(retarget.profiles.View(), name);
            if (profile == RetargetProfileSet::NoProfile) {
                WarnUnknownProfile(name);
                continue;
            }

            if (auto active = out.Activate(profile); !active) {
                return active;
            }
        }

        return Result<void>::Success();
    }

    void WarnUnknownProfile(Name name) const noexcept {
        NamePool* const names = assets_.Names();
        auto text = names != nullptr ? names->Acquire(name)
                                     : Result<NameLease>::Failure(ErrorCode::NotReady);
        Log::Warning(LogPoseRetarget, "Pose Retarget ({Asset}): there is no profile \"{Profile}\"",
                     assetName_, text ? text.Value().View() : StringView());
    }

    // 패키지의 대표 에셋은 이름이 비어 있으므로 에셋 id로 부른다.
    Result<void> NameOutput(ObjectHandle handle, const PoseRetarget& retarget) noexcept {
        if (auto named = assets_.GetName(access_, handle, output_->name); !named) {
            return named;
        }

        if (!output_->name.IsEmpty()) {
            return Result<void>::Success();
        }

        StringBuilder<RetargetIdTextBytes> text(allocator_);
        if (auto formatted = text.TryAppendFormat("{}", retarget.Id()); !formatted) {
            return formatted;
        }

        return output_->name.TryAssign(text.View());
    }

    Result<void> WarnIssues(ObjectHandle handle, const PoseRetarget& retarget) noexcept {
        Array<PoseRetargetIssue> issues(allocator_);
        if (auto checked =
                retarget_detail::CheckPoseRetarget(assets_, access_, handle, retarget, issues);
            !checked) {
            return checked;
        }

        for (const PoseRetargetIssue& issue : issues) {
            StringBuilder<RetargetIssueBytes> text(allocator_);
            AppendPoseRetargetIssue(issue, text);
            Log::Warning(LogPoseRetarget, "Pose Retarget ({Asset}): {Issue}", assetName_,
                         text.View());
        }

        return Result<void>::Success();
    }

    Result<void> FillRig(ObjectHandle handle, const Array<RetargetPose>& poses, Name poseName,
                         RetargetRig& out) noexcept {
        if (handle.IsNull()) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto rig = Rig(handle);
        if (!rig) {
            return Result<void>::Failure(rig.Error());
        }

        out.pelvisBone = rig.Value()->PelvisBone();
        out.rootBone = rig.Value()->RootBone();
        if (auto copied = out.chains.TryAppend(rig.Value()->Chains()); !copied) {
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

    Result<void> AddSteps(Span<const ObjectHandle> definitions) noexcept {
        for (usize index = 0; index < definitions.Size(); ++index) {
            step_ = static_cast<uint32>(index);
            auto created = retarget_detail::CreateFromDefinition<RetargetStepDefinition>(
                *this, definitions[index], PoseRetargetIssue::None,
                [&](int32 lod, UniquePtr<RetargetStep> step) noexcept {
                    return output_->steps.TryPushBack(
                        RetargetTemplate::Step{step_, lod, Move(step)});
                });
            if (!created) {
                return created;
            }
        }

        return Result<void>::Success();
    }

    const PoseRetarget* retarget_ = nullptr;
    RetargetTemplate* output_ = nullptr;
    // 만든 rig다. 같은 rig를 여러 곳에서 써도 경고는 한 번만 나온다.
    Array<BuiltRig> rigs_;
};

} // namespace

namespace {

// 지금 만드는 step의 자리를 out 끝에 더한다. 예: steps[1].goalSteps[0].
void AppendStepPlace(const RetargetStepCreateContext& context, uint32 goalStep,
                     StringBuilderBase& out) noexcept {
    PoseRetargetIssue at(context.GetAllocator());
    at.step = context.StepIndex();
    at.goalStep = goalStep;
    retarget_detail::AppendRetargetIssuePlace(at, out);
}

} // namespace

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
    RetargetTemplateBuilder builder(assets, access, allocator);
    return builder.Build(retarget, options);
}

} // namespace rocks
