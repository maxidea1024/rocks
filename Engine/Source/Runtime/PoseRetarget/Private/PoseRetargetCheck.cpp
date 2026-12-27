#include "PoseRetargetRead.h"
#include "RetargetNames.h"

#include <Core/Text/StringBuilder.h>
#include <IkRig/IkRig.generated.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetarget/PoseRetargetBuild.h>
#include <PoseRetarget/RetargetBoneRotation.generated.h>
#include <PoseRetarget/RetargetGoalStepDefinition.generated.h>
#include <PoseRetarget/RetargetGoalStepDefinition.h>
#include <PoseRetarget/RetargetPose.generated.h>
#include <PoseRetarget/RetargetSourceScale.generated.h>
#include <PoseRetarget/RetargetStepDefinition.generated.h>
#include <PoseRetarget/RetargetValidateContext.h>

// 리타깃 에셋의 검사다(Docs/Design/PoseRetarget 5.1절).
namespace rocks {

namespace {

using CheckIssue = PoseRetargetIssue::Kind;

// pose의 본 목록의 경로가 넉넉히 들어가는 크기다. 예: targetPoses[13].rotations.
constexpr usize PoseFieldBytes = 48;

// 에셋 하나를 검사하는 동안의 상태다.
class PoseRetargetChecker {
public:
    PoseRetargetChecker(ObjectRegistry& assets, const ObjectAccessContext& access,
                        Array<PoseRetargetIssue>& out) noexcept
        : assets_(assets), access_(access), out_(out), sourceChains_(out.GetAllocator()),
          targetChains_(out.GetAllocator()), targetPoses_(out.GetAllocator()),
          stepNames_(out.GetAllocator()) {
    }

    Result<void> Check(const PoseRetarget& retarget) noexcept {
        if (auto read = ReadRigs(retarget); !read) {
            return read;
        }

        for (const RetargetPose& pose : retarget.targetPoses) {
            if (auto added = targetPoses_.TryPushBack(pose.name); !added) {
                return added;
            }
        }

        if (auto checked = CheckLists(retarget); !checked) {
            return checked;
        }

        const Span<const ObjectHandle> steps = retarget.steps.View();
        for (usize index = 0; index < steps.Size(); ++index) {
            if (auto checked = CheckStep(steps[index], static_cast<uint32>(index)); !checked) {
                return checked;
            }
        }

        RetargetValidateContext context(ScopeOf());
        context.Check("sourceScale", retarget.sourceScale);
        CheckCurves(context, retarget.curves);
        return context.Finish();
    }

private:
    // 읽은 사슬과 pose의 이름을 담는다. 그 이름을 모두 읽은 뒤에 불러야 한다.
    RetargetValidateContext::Input
    ScopeOf(uint32 step = PoseRetargetIssue::None,
            uint32 goalStep = PoseRetargetIssue::None) const noexcept {
        return {
            assets_,  access_, targetChains_.View(), hasTargetChains_, targetPoses_.View(), step,
            goalStep, out_};
    }

    Result<void> ReadRigs(const PoseRetarget& retarget) noexcept {
        RetargetValidateContext context(ScopeOf());
        if (auto read = ReadRig(context, "sourceRig", retarget.sourceRig.Handle(), sourceChains_,
                                hasSourceChains_);
            !read) {
            return read;
        }

        if (auto read = ReadRig(context, "targetRig", retarget.targetRig.Handle(), targetChains_,
                                hasTargetChains_);
            !read) {
            return read;
        }

        return context.Finish();
    }

    // 두 rig의 이름만 있으면 볼 수 있는 pose와 사슬의 짝이다.
    Result<void> CheckLists(const PoseRetarget& retarget) const noexcept {
        RetargetValidateContext context(ScopeOf());
        CheckPoses(context, "sourcePoses", retarget.sourcePoses);
        CheckPoses(context, "targetPoses", retarget.targetPoses);
        const struct {
            const char* field;
            const Array<RetargetPose>& poses;
            Name used;
        } used[] = {
            {"sourcePose", retarget.sourcePoses, retarget.sourcePose},
            {"targetPose", retarget.targetPoses, retarget.targetPose},
        };
        for (const auto& one : used) {
            if (one.used != Name{} &&
                retarget_detail::FindRetargetPose(one.poses, one.used) == nullptr) {
                context.Add(CheckIssue::UnknownPose, one.field);
            }
        }

        CheckChainMap(context, retarget.chainMap.View());
        return context.Finish();
    }

    // 읽지 못한 rig의 사슬은 견주지 않는다. 같은 까닭을 칸마다 되풀이하지 않는다.
    Result<void> ReadRig(RetargetValidateContext& context, const char* field, ObjectHandle rig,
                         Array<Name>& chains, bool& hasChains) noexcept {
        if (rig.IsNull()) {
            context.Add(CheckIssue::MissingRig, field);
            return Result<void>::Success();
        }

        auto read = retarget_detail::ReadRetargetObject<IkRig>(
            assets_, access_, rig, [&](const IkRig& data) noexcept {
                for (const IkRigChain& chain : data.chains) {
                    if (auto added = chains.TryPushBack(chain.name); !added) {
                        return added;
                    }
                }

                return Result<void>::Success();
            });
        if (!read && read.Error() == ErrorCode::OutOfMemory) {
            return read;
        }

        hasChains = read.IsOk();
        if (!read) {
            context.Add(CheckIssue::UnreadableRig, field);
        }

        return Result<void>::Success();
    }

    static void CheckPoses(RetargetValidateContext& context, const char* field,
                           const Array<RetargetPose>& poses) noexcept {
        for (usize index = 0; index < poses.Size(); ++index) {
            const Name name = poses[index].name;
            if (name == Name{}) {
                context.Add(CheckIssue::EmptyPoseName, {field, index, "name"});
            } else if (retarget_detail::FindRetargetPose(poses, name) != &poses[index]) {
                context.Add(CheckIssue::RepeatedPoseName, {field, index, "name"});
            }

            char storage[PoseFieldBytes];
            FixedStringBuilder rotations{Span<char>(storage)};
            rotations.AppendFormat("{}[{}].rotations", field, index);
            for (usize turned = 0; turned < poses[index].rotations.Size(); ++turned) {
                context.NeedBone({rotations.View(), turned, "bone"},
                                 poses[index].rotations[turned].bone);
            }
        }

        context.Check(field, poses);
    }

    void CheckChainMap(RetargetValidateContext& context,
                       Span<const RetargetChainMap> maps) const noexcept {
        for (usize index = 0; index < maps.Size(); ++index) {
            const RetargetChainMap& map = maps[index];
            const RetargetFieldPath field("chainMap", index, "targetChain");
            bool isRepeated = false;
            for (const RetargetChainMap& before : maps.Left(index)) {
                isRepeated = isRepeated || before.targetChain == map.targetChain;
            }

            if (isRepeated && map.targetChain != Name{}) {
                context.Add(CheckIssue::RepeatedChain, field);
            } else {
                context.NeedChain(field, map.targetChain);
            }

            // 짝이 없는 사슬은 잘못이 아니다.
            if (map.sourceChain != Name{} && hasSourceChains_ &&
                !retarget_detail::HasName(sourceChains_.View(), map.sourceChain)) {
                context.Add(CheckIssue::UnknownChain, {"chainMap", index, "sourceChain"});
            }
        }
    }

    static void CheckCurves(RetargetValidateContext& context,
                            const RetargetCurveOutput& curves) noexcept {
        const Span<const RetargetCurveMap> maps = curves.maps.View();
        for (usize index = 0; index < maps.Size(); ++index) {
            const RetargetCurveMap& map = maps[index];
            if (map.source == Name{}) {
                context.Add(CheckIssue::MissingCurve, {"curves.maps", index, "source"});
            }

            if (map.target == Name{}) {
                context.Add(CheckIssue::MissingCurve, {"curves.maps", index, "target"});
                continue;
            }

            for (const RetargetCurveMap& before : maps.Left(index)) {
                if (before.source != Name{} && before.target == map.target) {
                    context.Add(CheckIssue::RepeatedCurve, {"curves.maps", index, "target"});
                    break;
                }
            }
        }
    }

    // 정의 하나를 읽어 이름과 칸을 본다. Definition은 step이거나 목표 step이다. then(정의)은 다 본
    // 뒤에 부른다.
    template <class Definition, class Then>
    Result<void> CheckDefinition(ObjectHandle handle, RetargetValidateContext& context,
                                 Then&& then) noexcept {
        if (handle.IsNull()) {
            context.Add(CheckIssue::EmptyStep, "");
            return context.Finish();
        }

        auto read = retarget_detail::ReadRetargetObject<Definition>(
            assets_, access_, handle, [&](const Definition& definition) noexcept {
                if (definition.name != Name{}) {
                    if (retarget_detail::HasName(stepNames_.View(), definition.name)) {
                        context.Add(CheckIssue::RepeatedStepName, "name");
                    }

                    if (auto added = stepNames_.TryPushBack(definition.name); !added) {
                        return added;
                    }
                }

                if (definition.isEnabled) {
                    definition.Validate(context);
                }

                if (auto finished = context.Finish(); !finished) {
                    return finished;
                }

                return then(definition);
            });
        if (read || read.Error() == ErrorCode::OutOfMemory) {
            return read;
        }

        context.Add(CheckIssue::UnreadableStep, "");
        return context.Finish();
    }

    Result<void> CheckStep(ObjectHandle handle, uint32 index) noexcept {
        RetargetValidateContext context(ScopeOf(index));
        return CheckDefinition<RetargetStepDefinition>(
            handle, context, [&](const RetargetStepDefinition& definition) noexcept {
                return CheckGoalSteps(definition, index);
            });
    }

    Result<void> CheckGoalSteps(const RetargetStepDefinition& step, uint32 stepIndex) noexcept {
        // 꺼진 step 안의 것은 보지 않는다.
        const Span<const ObjectHandle> goalSteps =
            step.isEnabled ? step.GoalSteps() : Span<const ObjectHandle>();
        for (usize index = 0; index < goalSteps.Size(); ++index) {
            RetargetValidateContext context(ScopeOf(stepIndex, static_cast<uint32>(index)));
            auto checked = CheckDefinition<RetargetGoalStepDefinition>(
                goalSteps[index], context,
                [](const RetargetGoalStepDefinition&) noexcept { return Result<void>::Success(); });
            if (!checked) {
                return checked;
            }
        }

        return Result<void>::Success();
    }

    ObjectRegistry& assets_;
    const ObjectAccessContext& access_;
    Array<PoseRetargetIssue>& out_;
    Array<Name> sourceChains_;
    Array<Name> targetChains_;
    Array<Name> targetPoses_;
    // 앞에서 본 step과 목표 step의 이름이다.
    Array<Name> stepNames_;
    bool hasSourceChains_ = false;
    bool hasTargetChains_ = false;
};

} // namespace

const RetargetPose* retarget_detail::FindRetargetPose(const Array<RetargetPose>& poses,
                                                      Name name) noexcept {
    for (const RetargetPose& pose : poses) {
        if (pose.name == name && name != Name{}) {
            return &pose;
        }
    }

    return nullptr;
}

Result<void> retarget_detail::CheckPoseRetarget(ObjectRegistry& assets,
                                                const ObjectAccessContext& access,
                                                const PoseRetarget& retarget,
                                                Array<PoseRetargetIssue>& out) noexcept {
    PoseRetargetChecker checker(assets, access, out);
    return checker.Check(retarget);
}

void retarget_detail::AppendRetargetIssuePlace(const PoseRetargetIssue& issue,
                                               StringBuilderBase& out) noexcept {
    if (issue.step != PoseRetargetIssue::None) {
        out.AppendFormat("steps[{}]", issue.step);
    }

    if (issue.goalStep != PoseRetargetIssue::None) {
        out.AppendFormat(".goalSteps[{}]", issue.goalStep);
    }

    if (!issue.path.IsEmpty()) {
        out.AppendFormat("{}{}", issue.step != PoseRetargetIssue::None ? "." : "",
                         issue.path.View());
    }
}

const char* DescribePoseRetargetIssue(PoseRetargetIssue::Kind kind) noexcept {
    switch (kind) {
    case CheckIssue::MissingRig:
        return "no IK Rig is set";
    case CheckIssue::UnreadableRig:
        return "the IK Rig can't be read";
    case CheckIssue::EmptyPoseName:
        return "the retarget pose has no name";
    case CheckIssue::RepeatedPoseName:
        return "an earlier retarget pose has the same name";
    case CheckIssue::UnknownPose:
        return "the retarget pose is not in the list";
    case CheckIssue::MissingBone:
        return "no bone is set";
    case CheckIssue::MissingChain:
        return "no chain is set";
    case CheckIssue::UnknownChain:
        return "the chain is not in the IK Rig";
    case CheckIssue::RepeatedChain:
        return "an earlier entry is for the same chain";
    case CheckIssue::EmptyStep:
        return "the step entry is empty";
    case CheckIssue::UnreadableStep:
        return "the step can't be read";
    case CheckIssue::RepeatedStepName:
        return "an earlier step has the same name";
    case CheckIssue::MissingCurve:
        return "no curve is set";
    case CheckIssue::RepeatedCurve:
        return "an earlier entry sets the same curve";
    case CheckIssue::InvalidSetting:
        return "a value is not finite or a rotation has no length";
    }

    return "unknown issue";
}

Result<void> ValidatePoseRetarget(ObjectRegistry& assets, const ObjectAccessContext& access,
                                  ObjectHandle retarget, Array<PoseRetargetIssue>& out) noexcept {
    return retarget_detail::ReadRetargetObject<PoseRetarget>(
        assets, access, retarget, [&](const PoseRetarget& data) noexcept {
            return retarget_detail::CheckPoseRetarget(assets, access, data, out);
        });
}

} // namespace rocks
