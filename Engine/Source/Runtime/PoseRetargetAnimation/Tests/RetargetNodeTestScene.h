#pragma once

#include <Base/InitializerList.h>
#include <AnimationGraph/Tests/AnimationGraphPlayTestScene.h>
#include <Core/Math/Rotator.h>
#include <PoseRetarget/RetargetBindIssue.h>
#include <PoseRetarget/RetargetFrame.h>
#include <PoseRetarget/RetargetRunInfo.h>
#include <PoseRetarget/RetargetStep.h>
#include <PoseRetarget/RetargetTemplate.h>
#include <PoseRetargetAnimation/AnimationPoseRetargetProperties.generated.h>
#include <PoseRetargetAnimation/AnimationPoseRetargetProperties.h>
#include <PoseRetargetAnimation/AnimationRetargetValuePin.generated.h>
#include <PoseRetargetAnimation/AnimationRetargetValuePin.h>
#include <PoseRetargetAnimation/PoseRetargetAnimationModule.h>
#include <PoseRetargetAnimation/PoseRetargetNodeAsset.h>
#include <PoseRetargetAnimation/PoseRetargetNodeKeys.h>
#include <WorldIntegration/Components/ParentMeshPoseInput.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

// Pose Retarget 노드를 손으로 만든 그래프에서 재생하는 시험의 장면이다(Docs/Design/PoseRetarget
// 5.6절).
namespace pose_retarget_node_test {

using namespace animation_graph_play_test;

// FollowStep이 본 것이다. 한 스레드에서만 쓴다.
struct FollowLog {
    explicit FollowLog(Allocator& allocator) noexcept
        : values(allocator), curves(allocator), shown(allocator) {
    }

    const RetargetGameValue* Value(Name name) const noexcept {
        for (const RetargetGameValue& value : values) {
            if (value.name == name) {
                return &value;
            }
        }

        return nullptr;
    }

    uint32 runs = 0;
    uint32 forgets = 0;
    // 메시에 연결한 수다.
    uint32 binds = 0;
    // 마지막 Run의 것이다.
    double deltaSeconds = -1.0;
    Transform3d motion = Transform3d::Identity();
    uint32 lod = 0;
    bool isIkEnabled = false;
    Array<RetargetGameValue> values;
    Array<RetargetCurve> curves;
    // Run이 줄 답이다.
    bool succeeds = true;
    // Run이 없다고 알릴 이름이다.
    Name missingCurve;
    Name missingGameValue;
    // Describe가 더할 목표와 쉬는 까닭이다.
    RetargetRunInfo shown;
    // 거짓이면 Bind가 까닭 NoChains를 알리고 쉰다.
    bool isBound = true;
};

// 대상의 본을 번호가 같은 원본의 본에서 Shift만큼 떨어진 자리에 두는 step이다. 실제 step의 계산은
// PoseRetarget의 시험이 본다. log는 step보다 오래 살아야 한다.
class FollowStep final : public RetargetStep {
public:
    static constexpr Vec3d Shift{0.0, 0.0, 4.0};

    explicit FollowStep(FollowLog& log) noexcept : log_(log) {
    }

    static Result<UniquePtr<RetargetStep>> Make(FollowLog& log, Allocator& allocator) noexcept {
        auto made = UniquePtr<FollowStep>::TryMake(allocator, log);
        return made ? Result<UniquePtr<RetargetStep>>::Success(Move(made.Value()))
                    : Result<UniquePtr<RetargetStep>>::Failure(made.Error());
    }

    Result<UniquePtr<RetargetStep>> CloneUnbound(Allocator& allocator) const noexcept override {
        return Make(log_, allocator);
    }

    Result<bool> Bind(RetargetBindContext& context) noexcept override {
        ++log_.binds;
        if (!log_.isBound) {
            context.Report(RetargetBindIssue::Kind::NoChains);
        }

        return Result<bool>::Success(log_.isBound);
    }

    Result<UniquePtr<RetargetStepWork>> CreateWork(Allocator& allocator) const noexcept override {
        auto made = UniquePtr<Work>::TryMake(allocator, log_);
        return made ? Result<UniquePtr<RetargetStepWork>>::Success(Move(made.Value()))
                    : Result<UniquePtr<RetargetStepWork>>::Failure(made.Error());
    }

    bool Run(RetargetFrame& frame, RetargetStepWork&) const noexcept override {
        ++log_.runs;
        log_.deltaSeconds = frame.deltaSeconds;
        log_.motion = frame.componentMotion;
        log_.lod = frame.lod;
        log_.isIkEnabled = frame.isIkEnabled;
        frame.missingCurve = log_.missingCurve;
        frame.missingGameValue = log_.missingGameValue;
        log_.values.Clear();
        log_.curves.Clear();
        CHECK((log_.values.TryAppend(frame.gameValues) && log_.curves.TryAppend(frame.curves)));
        for (uint32 bone = 0; bone < frame.target.Hierarchy().BoneCount(); ++bone) {
            if (frame.target.IsEvaluated(bone) && bone < frame.source.Size()) {
                Transform3d moved = frame.source[bone];
                moved.translation = moved.translation + Shift;
                (void)frame.target.MoveBone(bone, moved);
            }
        }

        return log_.succeeds;
    }

    Result<void> Describe(const RetargetStepWork&, uint32,
                          RetargetRunInfo& out) const noexcept override {
        return out.goals.TryAppend(log_.shown.goals.View()) &&
                       out.resting.TryAppend(log_.shown.resting.View())
                   ? Result<void>::Success()
                   : Result<void>::Failure(ErrorCode::OutOfMemory);
    }

private:
    struct Work final : RetargetStepWork {
        explicit Work(FollowLog& log) noexcept : log(log) {
        }

        void Forget() noexcept override {
            ++log.forgets;
        }

        FollowLog& log;
    };

    FollowLog& log_;
};

// 핀으로 줄 게임 값이다.
struct ValuePin {
    StringView name;
    RetargetGameValueKind kind = RetargetGameValueKind::Number;
};

struct RetargetNodeOptions {
    RetargetSourceMode sourceMode = RetargetSourceMode::ParentMesh;
    bool groundedPin = false;
    int32 maxLod = -1;
    int32 ikMaxLod = -1;
};

inline constexpr float FollowTolerance = 1.0e-3f;

inline bool Near(const Vec3& left, const Vec3& right) noexcept {
    return (left - right).Length() < FollowTolerance;
}

inline bool Near(const Vec3d& left, const Vec3d& right) noexcept {
    return (left - right).Length() < static_cast<double>(FollowTolerance);
}

// 장면의 본은 root, child, tip이고 기준 자세에서 child는 (0, 10, 0), tip은 (0, 20, 0)에 있다.
// 에셋의 게임 값은 "Speed"(수), "Crouched"(참·거짓), "Aim"(벡터), "Lean"(회전)이다. 원본의 커브는
// 같은 이름으로 모두 넘긴다.
struct RetargetNodeScene : PlayScene {
    static constexpr float ClipX = 3.0f;
    static constexpr uint32 Node = 1;

    RetargetNodeScene() noexcept
        : log(clips.allocator), sourcePose(clips.allocator), sourceCurves(clips.allocator),
          sourceAttributes(clips.allocator) {
        // 본만 옮기므로 속성은 입력의 값에 남는다.
        checksAttributes = false;
        ready = ready && nodes.Register(PoseRetargetAnimationNodeType(), ModuleLease()).IsOk() &&
                AddHold(ClipX) && clips.AddCurve(0, "Smile", 0.5f, 0.5f) && AddRetarget();
    }

    // --- 준비 ---

    bool AddRetarget() noexcept {
        auto made = SharedPtr<RetargetTemplate>::TryMake(Memory(), Memory());
        auto step = FollowStep::Make(log, Memory());
        if (!made || !step || !made.Value()->name.TryAssign("HeroToGoblin") ||
            !made.Value()->steps.TryPushBack({.step = Move(step.Value())})) {
            return false;
        }

        made.Value()->curves.copiesSource = true;
        Array<PoseRetargetNodeAsset::GameValue> known(Memory());
        for (const auto& [name, kind] : {ValuePin{"Speed", RetargetGameValueKind::Number},
                                         ValuePin{"Crouched", RetargetGameValueKind::Bool},
                                         ValuePin{"Aim", RetargetGameValueKind::Vector},
                                         ValuePin{"Lean", RetargetGameValueKind::Rotation}}) {
            if (!known.TryPushBack({.name = N(name), .kind = kind})) {
                return false;
            }
        }

        auto asset = SharedPtr<PoseRetargetNodeAsset>::TryMake(
            Memory(), ObjectHandle{}, SharedPtr<const RetargetTemplate>(Move(made.Value())),
            Move(known));
        return asset &&
               nodeAssets.TryPushBack(SharedPtr<const AnimationNodeAsset>(Move(asset.Value())));
    }

    Array<uint8> PropertyRecord(Span<const ValuePin> pins,
                                const RetargetNodeOptions& options = {}) noexcept {
        Array<Array<uint8>> rows(Memory());
        for (const ValuePin& pin : pins) {
            CHECK(rows.TryPushBack(
                Record<AnimationRetargetValuePin>([&](NodePropertyWriter& writer) noexcept {
                    return writer.WriteText("name", pin.name) && writer.WriteEnum("kind", pin.kind);
                })));
        }

        return Record<AnimationPoseRetargetProperties>([&](NodePropertyWriter& writer) noexcept {
            return writer.WriteGuid("retarget", NodeAssetGuid(0)) &&
                   writer.WriteEnum("sourceMode", options.sourceMode) &&
                   writer.WriteRecordArray("gameValues",
                                           GeneratedType<AnimationRetargetValuePin>::Schema(),
                                           rows.View()) &&
                   writer.WriteBool("groundedPin", options.groundedPin) &&
                   writer.WriteInteger("maxLod", options.maxLod) &&
                   writer.WriteInteger("ikMaxLod", options.ikMaxLod);
        });
    }

    // 출력과 리타깃 노드, InputPose면 클립을 놓고 시작한다. inputs는 Grounded와 게임 값의 핀이다.
    bool StartNode(const RetargetNodeOptions& options = {},
                   std::initializer_list<ValuePin> pins = {},
                   std::initializer_list<AnimationValueRef> inputs = {}) noexcept {
        (void)t.Pose(AnimationOutputNodeKey, {Node});
        PlaceNode(options, pins, inputs);
        return Start() && MakeSource();
    }

    void PlaceNode(const RetargetNodeOptions& options, std::initializer_list<ValuePin> pins,
                   std::initializer_list<AnimationValueRef> inputs) noexcept {
        const bool takesInput = options.sourceMode == RetargetSourceMode::InputPose;
        if (takesInput) {
            (void)t.Pose(PoseRetargetNodeKey, {Next() + 1}, inputs);
        } else {
            (void)t.Pose(PoseRetargetNodeKey, {}, inputs);
        }

        t.tables.poses.Last().properties =
            t.Append(PropertyRecord(Span<const ValuePin>(pins.begin(), pins.size()), options));
        if (takesInput) {
            (void)PlayClip(0);
        }
    }

    AnimationValueRef Vector(StringView name, const Vec3& value) noexcept {
        return Param(name, AnimationValueType::Vec3, Slot::FromFloat(value.x, value.y, value.z));
    }

    AnimationValueRef Bool(StringView name, bool value) noexcept {
        return Param(name, AnimationValueType::Bool, Slot::FromBool(value));
    }

    // --- 원본 ---

    // 같은 뼈대의 원본 메시를 새로 만들어 쓴다. 메시를 만든 뒤에 부른다(Start).
    bool MakeSource() noexcept {
        auto made = SharedPtr<SkinnedMeshShared>::TryMake(Memory(), Memory());
        PoseSkeletonReport report(Memory());
        if (!made || !BuildPoseSkeleton(clips.mesh, clips.skeleton, made.Value()->bones, report)) {
            return false;
        }

        made.Value()->names = &clips.names;
        source = SharedPtr<const SkinnedMeshShared>(Move(made.Value()));
        sourcePose.Clear();
        for (const float y : {0.0f, 7.0f, 14.0f}) {
            if (!sourcePose.TryPushBack(
                    Transform3f(Quat::Identity(), Vec3(1.0f, y, 0.0f), Vec3::One()))) {
                return false;
            }
        }

        return true;
    }

    SkeletalMeshPoseView SourceView() const noexcept {
        return {.mesh = source,
                .component = sourcePose.View(),
                .evaluated = {},
                .curves = &sourceCurves,
                .attributes = &sourceAttributes};
    }

    // --- 평가 ---

    bool EvaluateWith(const AnimationGraphEvaluation& options) noexcept {
        return graph->Evaluate(clips.required, pose, poseChannels, options).IsOk();
    }

    // 부모 메시의 자세를 주고 평가한다.
    bool EvaluateFrom(const SkeletalMeshPoseView& view,
                      AnimationGraphEvaluation options = {}) noexcept {
        const ParentMeshPoseInput parent{.mesh = {}, .pose = view};
        return options.inputs.Add(parent) && EvaluateWith(options);
    }

    bool Follow(const AnimationGraphEvaluation& options = {}) noexcept {
        return EvaluateFrom(SourceView(), options);
    }

    bool Step(double seconds = 0.125) noexcept {
        return Update(seconds) && Follow();
    }

    // 본의 component 자리다.
    Vec3 At(uint16 bone) const noexcept {
        Transform3d at = Transform3d::Identity();
        for (uint16 parent = 0; parent <= bone; ++parent) {
            at = Transform3d::MultiplyDiscardShear(pose.Local()[parent].ToTransform3d(), at);
        }

        return Vec3(at.translation);
    }

    bool IsReferencePose() const noexcept {
        return Near(At(Root), Vec3::Zero()) && Near(At(Child), Vec3(0.0f, 10.0f, 0.0f)) &&
               Near(At(Tip), Vec3(0.0f, 20.0f, 0.0f));
    }

    // 모든 본이 원본의 자리에서 step의 거리만큼 떨어져 있는지다.
    bool FollowsSource() const noexcept {
        bool follows = true;
        for (uint16 bone = 0; bone < PlayBoneCount; ++bone) {
            follows =
                follows && Near(At(bone), sourcePose[bone].translation + Vec3(FollowStep::Shift));
        }

        return follows;
    }

    FollowLog log;
    SharedPtr<const SkinnedMeshShared> source;
    Array<Transform3f> sourcePose;
    CurveSet sourceCurves;
    AnimationAttributeSet sourceAttributes;
};

} // namespace pose_retarget_node_test
