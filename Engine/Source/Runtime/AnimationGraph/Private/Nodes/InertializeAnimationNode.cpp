#include "BuiltInAnimationNodes.h"

#include <AnimationGraph/AnimationBindContext.h>
#include <AnimationGraph/AnimationEvaluateContext.h>
#include <AnimationGraph/AnimationInertialRequest.h>
#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationUpdateContext.h>
#include <AnimationGraph/Nodes/AnimationInertializeNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationInertializeNodeProperties.h>
#include <AnimationGraph/Nodes/AnimationPoseNodeTable.h>
#include <AnimationRuntime/PoseInertializer.h>
#include <AnimationRuntime/PoseInertializerFrame.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <Meta/GeneratedType.h>

// 관성 노드다(Docs/Design/AnimationGraph 15.8절, UE FAnimNode_Inertialization). 계산은
// PoseInertializer가 한다.
namespace rocks::animation_nodes {
namespace {

constexpr AnimationNodePin InertializePins[] = {
    AnimationInputPin("Source", AnimationPinType::Pose),
    AnimationOutputPin("Pose", AnimationPinType::Pose),
};

struct InertializeSettings {
    // 비어 있어도 된다.
    Name boneProfile;
};

Result<void> ReadInertialize(AnimationSettingsReader& reader, InertializeSettings& out) noexcept {
    auto profile = reader.ReadName("boneProfile");
    if (!profile) {
        return Result<void>::Failure(profile.Error());
    }

    out.boneProfile = profile.Value();
    return Result<void>::Success();
}

class InertializeShared {
public:
    explicit InertializeShared(Allocator&) noexcept {
    }

    // 메시에 없는 프로필은 PoseInertializer가 없는 것으로 본다.
    Result<void> Bind(AnimationBindContext& context, const InertializeSettings& settings) noexcept {
        const bool exists = settings.boneProfile.IsNone() ||
                            context.Bones().FindBlendProfile(settings.boneProfile) != nullptr;
        return exists ? Result<void>::Success()
                      : context.WarnMissingBlendProfile(settings.boneProfile);
    }
};

class InertializeNode {
public:
    using Settings = InertializeSettings;
    using Shared = InertializeShared;

    explicit InertializeNode(Allocator& allocator) noexcept : inertializer_(allocator) {
    }

    Result<void> Create(const AnimationGraphBinding&, const Settings& settings,
                        const Shared&) noexcept {
        defaultProfile_ = settings.boneProfile;
        return Result<void>::Success();
    }

    void Reset() noexcept {
        inertializer_.Reset();
        fromComposition_ = false;
    }

    Result<void> Update(AnimationUpdateContext& context, const Settings&, const Shared&) noexcept {
        // 쓰이지 않는 동안 기억한 pose는 지금 보이는 것과 이어지지 않는다.
        if (context.IsRestarted()) {
            Reset();
        }

        inertializer_.AddTime(static_cast<float>(context.DeltaSeconds()));
        fromComposition_ = fromComposition_ && inertializer_.IsActive();
        if (fromComposition_) {
            context.ReportCompositionInertia();
        }

        context.UpdatePose(0, 1.0f);
        return Result<void>::Success();
    }

    Result<void> RequestInertialBlend(const AnimationInertialRequest& request) noexcept {
        const Name profile = request.boneProfile.IsNone() ? defaultProfile_ : request.boneProfile;
        auto requested = inertializer_.Request(request.seconds, profile);
        if (requested) {
            fromComposition_ = fromComposition_ || request.fromComposition;
        }

        return requested;
    }

    Result<void> Evaluate(AnimationEvaluateContext& context, const Settings&,
                          const Shared&) noexcept {
        auto output = context.TakeInput(0);
        if (!output) {
            return Result<void>::Failure(output.Error());
        }

        const AnimationGraphEvaluation& options = context.Options();
        if (options.isQuery) {
            return Result<void>::Success();
        }

        PoseInertializerFrame frame;
        frame.bones = &context.Bones();
        frame.required = &context.Required();
        frame.componentToWorld = options.componentToWorld;
        frame.attachParent = options.attachParent;
        frame.teleportDistance = options.teleportDistance;
        // 속성은 새 동작의 값 그대로다.
        return inertializer_.Apply(frame, output.Value()->Local(),
                                   output.Value()->Channels().curves);
    }

private:
    PoseInertializer inertializer_;
    Name defaultProfile_;
    // 진행 중이거나 기다리는 관성에 컴포지션이 부탁한 것이 있다.
    bool fromComposition_ = false;
};

constexpr AnimationNodeType InertializeTable[] = {
    WithSettings<InertializeSettings, &ReadInertialize>(
        PoseNode<InertializeNode>(
            AnimationInertializeNodeKey, "Inertialization", PoseCategory, InertializePins,
            AnimationPoseRule::Pose,
            "Blends out the difference when a node below switches its pose at once."),
        &GeneratedType<AnimationInertializeNodeProperties>::Schema),
};

} // namespace

Span<const AnimationNodeType> InertializeNodes() noexcept {
    return InertializeTable;
}

} // namespace rocks::animation_nodes
