#include "PoseRetargetRead.h"
#include "RetargetNames.h"

#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <IkRig/IkRig.generated.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetarget/PoseRetargetBuild.h>
#include <PoseRetarget/RetargetBoneRotation.generated.h>
#include <PoseRetarget/RetargetGoalStepDefinition.generated.h>
#include <PoseRetarget/RetargetGoalStepDefinition.h>
#include <PoseRetarget/RetargetPose.generated.h>
#include <PoseRetarget/RetargetRigNames.h>
#include <PoseRetarget/RetargetSide.h>
#include <PoseRetarget/RetargetSourceScale.generated.h>
#include <PoseRetarget/RetargetStepDefinition.generated.h>
#include <PoseRetarget/RetargetValidateContext.h>

// 리타깃 에셋의 검사다(Docs/Design/PoseRetarget 5.1절).
namespace rocks {

namespace {

using CheckIssue = PoseRetargetIssue::Kind;

// 목록 안의 목록의 경로가 넉넉히 들어가는 크기다. 예: targetPoses[13].rotations.
constexpr usize NestedListBytes = 48;

// 에셋 하나를 검사하는 동안의 상태다.
class PoseRetargetChecker {
public:
    PoseRetargetChecker(ObjectRegistry& assets, const ObjectAccessContext& access,
                        ObjectHandle asset, Array<PoseRetargetIssue>& out) noexcept
        : assets_(assets), access_(access), asset_(asset), out_(out), source_(out.GetAllocator()),
          target_(out.GetAllocator()), targetPoses_(out.GetAllocator()),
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

        if (auto checked = CheckProfiles(retarget); !checked) {
            return checked;
        }

        RetargetValidateContext context(ScopeOf());
        CheckGameValues(context, retarget.gameValues.View());
        CheckSourceScale(context, retarget.sourceScale);
        CheckCurves(context, retarget.curves);
        return context.Finish();
    }

private:
    // rig 하나에서 읽은 이름이다.
    struct RigData {
        explicit RigData(Allocator& allocator) noexcept : chains(allocator) {
        }

        RetargetRigNames Names() const noexcept {
            return {chains.View(), pelvisBone, rootBone, isRead};
        }

        Array<Name> chains;
        Name pelvisBone;
        Name rootBone;
        bool isRead = false;
    };

    // 읽은 사슬과 pose의 이름을 담는다. 그 이름을 모두 읽은 뒤에 불러야 한다.
    RetargetValidateContext::Input
    ScopeOf(uint32 step = PoseRetargetIssue::None,
            uint32 goalStep = PoseRetargetIssue::None) const noexcept {
        return {assets_,
                access_,
                source_.Names(),
                target_.Names(),
                targetPoses_.View(),
                step,
                goalStep,
                PoseRetargetIssue::None,
                out_};
    }

    Result<void> ReadRigs(const PoseRetarget& retarget) noexcept {
        RetargetValidateContext context(ScopeOf());
        if (auto read = ReadRig(context, "sourceRig", retarget.sourceRig.Handle(), source_);
            !read) {
            return read;
        }

        if (auto read = ReadRig(context, "targetRig", retarget.targetRig.Handle(), target_);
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

    // 읽지 못한 rig의 이름은 견주지 않는다. 같은 까닭을 칸마다 되풀이하지 않는다.
    Result<void> ReadRig(RetargetValidateContext& context, const char* field, ObjectHandle rig,
                         RigData& out) noexcept {
        if (rig.IsNull()) {
            context.Add(CheckIssue::MissingRig, field);
            return Result<void>::Success();
        }

        auto read = retarget_detail::ReadRetargetObject<IkRig>(
            assets_, access_, rig, out.isRead, [&](const IkRig& data) noexcept {
                out.pelvisBone = data.pelvisBone;
                out.rootBone = data.rootBone;
                for (const IkRigChain& chain : data.chains) {
                    if (auto added = out.chains.TryPushBack(chain.name); !added) {
                        return added;
                    }
                }

                return Result<void>::Success();
            });
        if (retarget_detail::IsReadFailure(read, out.isRead)) {
            return read;
        }

        if (!out.isRead) {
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

            char storage[NestedListBytes];
            FixedStringBuilder rotations{Span<char>(storage)};
            rotations.AppendFormat("{}[{}].rotations", field, index);
            CheckRotations(context, rotations.View(), poses[index].rotations.View());
        }

        context.Check(field, poses);
    }

    static void CheckRotations(RetargetValidateContext& context, StringView field,
                               Span<const RetargetBoneRotation> rotations) noexcept {
        for (usize index = 0; index < rotations.Size(); ++index) {
            const Name bone = rotations[index].bone;
            context.NeedBone({field, index, "bone"}, bone);
            for (const RetargetBoneRotation& before : rotations.Left(index)) {
                if (before.bone == bone && bone != Name{}) {
                    context.Add(CheckIssue::RepeatedBone, {field, index, "bone"});
                    break;
                }
            }
        }
    }

    static void CheckSourceScale(RetargetValidateContext& context,
                                 const RetargetSourceScale& scale) noexcept {
        context.Check("sourceScale", scale);
        // 크기를 바꾸지 않으면 중심도 쓰지 않는다.
        if (scale.pivot == RetargetScalePivot::Bone && scale.scale != 1.0f) {
            context.NeedBoneOrRoot("sourceScale.pivotBone", scale.pivotBone, RetargetSide::Source);
        }
    }

    static void CheckChainMap(RetargetValidateContext& context,
                              Span<const RetargetChainMap> maps) noexcept {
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
            if (map.sourceChain != Name{}) {
                context.NeedChain({"chainMap", index, "sourceChain"}, map.sourceChain,
                                  RetargetSide::Source);
            }
        }
    }

    static void CheckGameValues(RetargetValidateContext& context,
                                Span<const RetargetGameValueInfo> values) noexcept {
        for (usize index = 0; index < values.Size(); ++index) {
            const RetargetFieldPath field("gameValues", index, "name");
            if (values[index].name == Name{}) {
                context.Add(CheckIssue::EmptyGameValueName, field);
                continue;
            }

            for (const RetargetGameValueInfo& before : values.Left(index)) {
                if (before.name == values[index].name) {
                    context.Add(CheckIssue::RepeatedGameValueName, field);
                    break;
                }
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

    // 정의 하나를 읽어 이름과 칸을 본다. checksFields가 거짓이면 이름만 본다. Definition은
    // step이거나 목표 step이다. then(정의)은 다 본 뒤에 부른다.
    template <class Definition, class Then>
    Result<void> CheckDefinition(ObjectHandle handle, RetargetValidateContext& context,
                                 bool checksFields, Then&& then) noexcept {
        if (handle.IsNull()) {
            if (checksFields) {
                context.Add(CheckIssue::EmptyStep, "");
            }

            return context.Finish();
        }

        bool isRead = false;
        auto read = retarget_detail::ReadRetargetObject<Definition>(
            assets_, access_, handle, isRead, [&](const Definition& definition) noexcept {
                if (definition.name != Name{}) {
                    if (retarget_detail::HasName(stepNames_.View(), definition.name)) {
                        context.Add(CheckIssue::RepeatedStepName, "name");
                    }

                    if (auto added = stepNames_.TryPushBack(definition.name); !added) {
                        return added;
                    }
                }

                if (checksFields && definition.isEnabled) {
                    definition.Validate(context);
                }

                if (auto finished = context.Finish(); !finished) {
                    return finished;
                }

                return then(definition);
            });
        if (retarget_detail::IsReadFailure(read, isRead)) {
            return read;
        }

        if (!isRead && checksFields) {
            context.Add(CheckIssue::UnreadableStep, "");
        }

        return context.Finish();
    }

    Result<void> CheckStep(ObjectHandle handle, uint32 index) noexcept {
        RetargetValidateContext context(ScopeOf(index));
        return CheckDefinition<RetargetStepDefinition>(
            handle, context, true, [&](const RetargetStepDefinition& definition) noexcept {
                return CheckGoalSteps(definition, index);
            });
    }

    Result<void> CheckGoalSteps(const RetargetStepDefinition& step, uint32 stepIndex) noexcept {
        const Span<const ObjectHandle> goalSteps = step.GoalSteps();
        for (usize index = 0; index < goalSteps.Size(); ++index) {
            RetargetValidateContext context(ScopeOf(stepIndex, static_cast<uint32>(index)));
            auto checked = CheckDefinition<RetargetGoalStepDefinition>(
                goalSteps[index], context, step.isEnabled,
                [](const RetargetGoalStepDefinition&) noexcept { return Result<void>::Success(); });
            if (!checked) {
                return checked;
            }
        }

        return Result<void>::Success();
    }

    // 프로필의 이름과 parent와 pose, 그리고 프로필이 바꾼 step을 본다. step의 이름을 모두 읽은
    // 뒤에 부른다.
    Result<void> CheckProfiles(const PoseRetarget& retarget) noexcept {
        const Span<const RetargetProfile> profiles = retarget.profiles.View();
        for (usize index = 0; index < profiles.Size(); ++index) {
            const uint32 number = static_cast<uint32>(index);
            RetargetValidateContext context(ScopeOf());
            CheckProfileNames(context, profiles, number);
            CheckProfilePoses(context, retarget, number);
            CheckOverrideSteps(context, profiles[index], number);
            if (auto finished = context.Finish(); !finished) {
                return finished;
            }

            RetargetProfileSet active(retarget, asset_, out_.GetAllocator());
            if (auto activated = active.Activate(number); !activated) {
                return activated;
            }

            if (auto checked = CheckProfileSteps(retarget, active, number); !checked) {
                return checked;
            }
        }

        return Result<void>::Success();
    }

    static void CheckProfileNames(RetargetValidateContext& context,
                                  Span<const RetargetProfile> profiles, uint32 index) noexcept {
        const RetargetProfile& profile = profiles[index];
        if (profile.name == Name{}) {
            context.Add(CheckIssue::EmptyProfileName, {"profiles", index, "name"});
        } else if (RetargetProfileSet::Find(profiles, profile.name) != index) {
            context.Add(CheckIssue::RepeatedProfileName, {"profiles", index, "name"});
        }

        if (profile.parent == Name{}) {
            return;
        }

        uint32 above = RetargetProfileSet::Find(profiles, profile.parent);
        if (above == RetargetProfileSet::NoProfile) {
            context.Add(CheckIssue::UnknownProfile, {"profiles", index, "parent"});
        }

        // 다른 프로필끼리 도는 고리로 들어가면 돌아오지 않는다. 프로필의 수만큼만 따라간다.
        for (usize step = 0; step < profiles.Size() && above != RetargetProfileSet::NoProfile;
             ++step) {
            if (above == index) {
                context.Add(CheckIssue::RecursiveProfile, {"profiles", index, "parent"});
                return;
            }

            above = RetargetProfileSet::Find(profiles, profiles[above].parent);
        }
    }

    static void CheckProfilePoses(RetargetValidateContext& context, const PoseRetarget& retarget,
                                  uint32 index) noexcept {
        const RetargetProfile& profile = retarget.profiles[index];
        const struct {
            const char* field;
            const Array<RetargetPose>& poses;
            bool isChanged;
            Name used;
        } used[] = {
            {"sourcePose", retarget.sourcePoses, profile.changesSourcePose, profile.sourcePose},
            {"targetPose", retarget.targetPoses, profile.changesTargetPose, profile.targetPose},
        };
        for (const auto& one : used) {
            if (one.isChanged && one.used != Name{} &&
                retarget_detail::FindRetargetPose(one.poses, one.used) == nullptr) {
                context.Add(CheckIssue::UnknownPose, {"profiles", index, one.field});
            }
        }
    }

    void CheckOverrideSteps(RetargetValidateContext& context, const RetargetProfile& profile,
                            uint32 index) const noexcept {
        char storage[NestedListBytes];
        const StringView list = OverrideList(index, storage);
        for (usize item = 0; item < profile.overrides.Size(); ++item) {
            const Name step = profile.overrides[item].step;
            if (step == Name{} || !retarget_detail::HasName(stepNames_.View(), step)) {
                context.Add(CheckIssue::UnknownStep, {list, item, "step"});
            }
        }
    }

    static StringView OverrideList(uint32 profile, Span<char> storage) noexcept {
        FixedStringBuilder text{storage};
        text.AppendFormat("profiles[{}].overrides", profile);
        return StringView(storage.Data(), text.View().ByteCount());
    }

    // 정의 하나를 프로필의 값을 쓰기 전과 쓴 뒤에 본 것이다.
    struct StepStates {
        // 켜져 있거나 매 프레임 켜질 수 있는지다. 목표 step은 그것을 담은 step도 그래야 한다.
        bool before = true;
        bool after = true;
    };

    Result<void> CheckProfileSteps(const PoseRetarget& retarget, const RetargetProfileSet& active,
                                   uint32 profile) noexcept {
        const Span<const ObjectHandle> steps = retarget.steps.View();
        for (usize index = 0; index < steps.Size(); ++index) {
            const uint32 number = static_cast<uint32>(index);
            StepStates states;
            Array<ObjectHandle> goalSteps(out_.GetAllocator());
            auto checked = CheckProfileStep<RetargetStepDefinition>(
                steps[index], active, profile, number, PoseRetargetIssue::None, states,
                [&](const RetargetStepDefinition& definition) noexcept {
                    return goalSteps.TryAppend(definition.GoalSteps());
                });
            if (!checked) {
                return checked;
            }

            for (usize goal = 0; goal < goalSteps.Size(); ++goal) {
                StepStates goalStates = states;
                checked = CheckProfileStep<RetargetGoalStepDefinition>(
                    goalSteps[goal], active, profile, number, static_cast<uint32>(goal), goalStates,
                    [](const RetargetGoalStepDefinition&) noexcept {
                        return Result<void>::Success();
                    });
                if (!checked) {
                    return checked;
                }
            }
        }

        return Result<void>::Success();
    }

    // 프로필이 쓰지 못한 값과, 프로필을 켜서 새로 생긴 잘못을 적는다. 켜기 전부터 있던 잘못은
    // 되풀이하지 않는다. states에는 이것을 담은 step의 상태를 주고, 이 step의 상태를 받는다.
    template <class Definition, class Then>
    Result<void> CheckProfileStep(ObjectHandle handle, const RetargetProfileSet& active,
                                  uint32 profile, uint32 step, uint32 goalStep, StepStates& states,
                                  Then&& then) noexcept {
        bool isRead = false;
        auto read = retarget_detail::ReadRetargetObject<Definition>(
            assets_, access_, handle, isRead, [&](const Definition& definition) noexcept {
                if (auto done = then(definition); !done) {
                    return done;
                }

                const bool isChanged = active.HasOverrides(definition.name);
                if (!isChanged && states.before == states.after) {
                    states.before = states.after = states.before && definition.isEnabled;
                    return Result<void>::Success();
                }

                Array<PoseRetargetIssue> before(out_.GetAllocator());
                Array<PoseRetargetIssue> after(out_.GetAllocator());
                RetargetValidateContext::Input scope = ScopeOf(step, goalStep);
                scope.profile = profile;
                auto compared = isChanged ? CompareCopy(handle, definition, active, profile, scope,
                                                        states, before, after)
                                          : CompareSame(definition, scope, states, before, after);
                return compared ? AddNewIssues(before, after) : Move(compared);
            });
        return retarget_detail::IsReadFailure(read, isRead) ? Move(read) : Result<void>::Success();
    }

    // 이 step의 값은 그대로이고, 담은 step이 켜지거나 꺼졌다.
    template <class Definition>
    static Result<void> CompareSame(const Definition& definition,
                                    const RetargetValidateContext::Input& scope, StepStates& states,
                                    Array<PoseRetargetIssue>& before,
                                    Array<PoseRetargetIssue>& after) noexcept {
        if (auto checked = ValidateInto(definition, scope, states.before, before); !checked) {
            return checked;
        }

        return ValidateInto(definition, scope, states.after, after);
    }

    template <class Definition>
    Result<void>
    CompareCopy(ObjectHandle handle, const Definition& definition, const RetargetProfileSet& active,
                uint32 profile, const RetargetValidateContext::Input& scope, StepStates& states,
                Array<PoseRetargetIssue>& before, Array<PoseRetargetIssue>& after) noexcept {
        RetargetStepCopy copy(assets_, access_, active.GameValues(), out_.GetAllocator());
        auto made = copy.Make(asset_, handle, definition.DrivenFields());
        // 앞의 프로필은 parent다. 그 잘못은 parent를 볼 때 적는다.
        const Span<const uint32> parents = active.Active().Left(active.Active().Size() - 1);
        for (usize index = 0; made && index < parents.Size(); ++index) {
            made = active.Apply(copy, parents[index], definition.name,
                                [](usize, RetargetStepCopy::Problem) noexcept {});
        }

        auto changed = copy.template Get<Definition>();
        if (!made || !changed) {
            const ErrorCode error = made ? changed.Error() : made.Error();
            if (error == ErrorCode::OutOfMemory) {
                return Result<void>::Failure(error);
            }

            // 프로필을 켜도 에셋의 값으로 돈다. parent의 값뿐이면 parent를 볼 때 알렸다.
            states.before = states.after = states.before && definition.isEnabled;
            if (!active.HasOverrides(profile, definition.name)) {
                return Result<void>::Success();
            }

            RetargetValidateContext context(scope);
            context.Add(CheckIssue::UncopiedStep, "");
            return context.Finish();
        }

        if (auto checked = ValidateInto(*changed.Value(), scope, states.before, before,
                                        copy.Drivers().enabled.IsDriven());
            !checked) {
            return checked;
        }

        // 이름이 같은 step이 여럿이면 값 하나의 같은 잘못이 step마다 나온다. 한 번만 적는다.
        Array<PoseRetargetIssue> rejected(out_.GetAllocator());
        RetargetValidateContext::Input asset = ScopeOf();
        RetargetValidateContext context({asset.assets, asset.access, asset.source, asset.target,
                                         asset.poses, asset.step, asset.goalStep, asset.profile,
                                         rejected});
        char storage[NestedListBytes];
        const StringView list = OverrideList(profile, storage);
        made = active.Apply(copy, profile, definition.name,
                            [&](usize index, RetargetStepCopy::Problem problem) noexcept {
                                AddOverrideIssue(context, {list, index}, problem);
                            });
        if (made) {
            made = context.Finish();
        }

        if (made) {
            made = AddNewIssues(out_, rejected);
        }

        return made ? ValidateInto(*changed.Value(), scope, states.after, after,
                                   copy.Drivers().enabled.IsDriven())
                    : Move(made);
    }

    static void AddOverrideIssue(RetargetValidateContext& context, RetargetFieldPath field,
                                 RetargetStepCopy::Problem problem) noexcept {
        switch (problem) {
        case RetargetStepCopy::Problem::None:
            break;
        case RetargetStepCopy::Problem::UnknownChain:
            field.itemField = "chain";
            context.Add(CheckIssue::UnknownChainRow, field);
            break;
        case RetargetStepCopy::Problem::UnknownField:
            field.itemField = "field";
            context.Add(CheckIssue::UnknownField, field);
            break;
        case RetargetStepCopy::Problem::LockedField:
            field.itemField = "field";
            context.Add(CheckIssue::LockedField, field);
            break;
        case RetargetStepCopy::Problem::InvalidValue:
            field.itemField = "value";
            context.Add(CheckIssue::InvalidValue, field);
            break;
        case RetargetStepCopy::Problem::UndrivableField:
            field.itemField = "field";
            context.Add(CheckIssue::UndrivableField, field);
            break;
        case RetargetStepCopy::Problem::MismatchedCurve:
            field.itemField = "curve";
            context.Add(CheckIssue::MismatchedCurve, field);
            break;
        case RetargetStepCopy::Problem::UnknownGameValue:
            field.itemField = "gameValue";
            context.Add(CheckIssue::UnknownGameValue, field);
            break;
        case RetargetStepCopy::Problem::MismatchedGameValue:
            field.itemField = "gameValue";
            context.Add(CheckIssue::MismatchedGameValue, field);
            break;
        }
    }

    // definition이 켜져 있거나 켜질 수 있으면(isDriven) 그 잘못을 out에 담는다. isOn에는 담은
    // step이 그런지를 주고 definition도 그런지를 받는다.
    template <class Definition>
    static Result<void>
    ValidateInto(const Definition& definition, const RetargetValidateContext::Input& scope,
                 bool& isOn, Array<PoseRetargetIssue>& out, bool isDriven = false) noexcept {
        isOn = isOn && (definition.isEnabled || isDriven);
        if (!isOn) {
            return Result<void>::Success();
        }

        RetargetValidateContext context({scope.assets, scope.access, scope.source, scope.target,
                                         scope.poses, scope.step, scope.goalStep, scope.profile,
                                         out});
        definition.Validate(context);
        return context.Finish();
    }

    // after 가운데 before에 없는 것을 옮긴다.
    Result<void> AddNewIssues(const Array<PoseRetargetIssue>& before,
                              Array<PoseRetargetIssue>& after) noexcept {
        for (PoseRetargetIssue& issue : after) {
            bool isOld = false;
            for (const PoseRetargetIssue& old : before) {
                isOld = isOld || (old.kind == issue.kind && old.path.View() == issue.path.View() &&
                                  old.message.View() == issue.message.View());
            }

            if (isOld) {
                continue;
            }

            if (auto added = out_.TryPushBack(Move(issue)); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    ObjectRegistry& assets_;
    const ObjectAccessContext& access_;
    ObjectHandle asset_;
    Array<PoseRetargetIssue>& out_;
    RigData source_;
    RigData target_;
    Array<Name> targetPoses_;
    // 앞에서 본 step과 목표 step의 이름이다.
    Array<Name> stepNames_;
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
                                                ObjectHandle handle, const PoseRetarget& retarget,
                                                Array<PoseRetargetIssue>& out) noexcept {
    PoseRetargetChecker checker(assets, access, handle, out);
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

    if (issue.profile != PoseRetargetIssue::None) {
        out.AppendFormat(" with profiles[{}]", issue.profile);
    }
}

void AppendPoseRetargetIssue(const PoseRetargetIssue& issue, StringBuilderBase& out) noexcept {
    const StringView problem = issue.kind == CheckIssue::StepProblem
                                   ? issue.message.View()
                                   : StringView(DescribePoseRetargetIssue(issue.kind));
    out.AppendFormat("{} (", problem);
    retarget_detail::AppendRetargetIssuePlace(issue, out);
    out.Append(")");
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
    case CheckIssue::RepeatedBone:
        return "an earlier entry turns the same bone; this one is used";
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
    case CheckIssue::StepProblem:
        return "the step has a problem";
    case CheckIssue::InvalidSetting:
        return "a value is not finite or a rotation has no length";
    case CheckIssue::EmptyProfileName:
        return "the profile has no name";
    case CheckIssue::RepeatedProfileName:
        return "an earlier profile has the same name";
    case CheckIssue::UnknownProfile:
        return "the parent profile is not in the list";
    case CheckIssue::RecursiveProfile:
        return "the parents of the profile lead back to it";
    case CheckIssue::UnknownStep:
        return "no step has the name";
    case CheckIssue::UnknownChainRow:
        return "the step has no entry for the chain";
    case CheckIssue::UnknownField:
        return "the step has no such field";
    case CheckIssue::LockedField:
        return "a profile can't change the field";
    case CheckIssue::InvalidValue:
        return "the text is not a value of the field";
    case CheckIssue::EmptyGameValueName:
        return "the game value has no name";
    case CheckIssue::RepeatedGameValueName:
        return "an earlier game value has the same name";
    case CheckIssue::UnknownGameValue:
        return "the game value is not in the list";
    case CheckIssue::UndrivableField:
        return "the field can't change every frame";
    case CheckIssue::MismatchedCurve:
        return "a curve can only drive a number or a switch";
    case CheckIssue::MismatchedGameValue:
        return "the game value has a different kind than the field";
    case CheckIssue::UncopiedStep:
        return "the step can't be copied, so the profile doesn't change it";
    }

    return "unknown issue";
}

Result<void> ValidatePoseRetarget(ObjectRegistry& assets, const ObjectAccessContext& access,
                                  ObjectHandle retarget, Array<PoseRetargetIssue>& out) noexcept {
    bool isRead = false;
    return retarget_detail::ReadRetargetObject<PoseRetarget>(
        assets, access, retarget, isRead, [&](const PoseRetarget& data) noexcept {
            return retarget_detail::CheckPoseRetarget(assets, access, retarget, data, out);
        });
}

} // namespace rocks
