#include "AnimationPoseMixer.h"
#include "BuiltInAnimationNodes.h"

#include <AnimationGraph/AnimationBindContext.h>
#include <AnimationGraph/AnimationEvaluateContext.h>
#include <AnimationGraph/AnimationInertialRequest.h>
#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationUpdateContext.h>
#include <AnimationGraph/Nodes/AnimationPoseNodeTable.h>
#include <AnimationGraph/Nodes/AnimationPropertyFields.h>
#include <AnimationGraph/Nodes/AnimationSlotNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSlotNodeProperties.h>
#include <AnimationRuntime/Blend/AnimationBlendWeight.h>
#include <AnimationRuntime/Composition/AnimationCompositionInertialRequest.h>
#include <AnimationRuntime/Composition/AnimationCompositionPlayer.h>
#include <AnimationRuntime/Composition/AnimationSlotEvaluation.h>
#include <AnimationRuntime/Composition/AnimationSlotScratch.h>
#include <AnimationRuntime/Composition/AnimationSlotSnapshot.h>
#include <AnimationRuntime/Composition/AnimationSlotWeights.h>
#include <AnimationRuntime/Pose.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/RequiredBones.h>
#include <Core/Math/MathUtility.h>
#include <Core/Optional.h>
#include <Meta/GeneratedType.h>

// 컴포지션을 보이는 슬롯 노드다(Docs/Design/AnimationGraph 15.7절, UE FAnimNode_Slot).
namespace rocks::animation_nodes {
namespace {

constexpr AnimationNodePin SlotPins[] = {
    AnimationInputPin("Source", AnimationPinType::Pose),
    AnimationOutputPin("Pose", AnimationPinType::Pose),
};

struct SlotSettings {
    Name slot;
    bool alwaysUpdateSource = false;
};

Result<void> ReadSlot(AnimationSettingsReader& reader, SlotSettings& out) noexcept {
    auto slot = reader.ReadName("slot");
    if (!slot) {
        return Result<void>::Failure(slot.Error());
    }

    out.slot = slot.Value();
    if (out.slot.IsNone()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    AnimationPropertyFields fields(reader.Properties());
    fields.Bool("alwaysUpdateSource", out.alwaysUpdateSource);
    return fields.Finish();
}

class SlotShared {
public:
    explicit SlotShared(Allocator&) noexcept {
    }

    Result<void> Bind(AnimationBindContext& context, const SlotSettings& settings) noexcept {
        const Name* group = context.FindSlotGroup(settings.slot);
        if (group == nullptr) {
            return context.WarnMissingSlot(settings.slot);
        }

        group_.Emplace(*group);
        return context.AddSlot(settings.slot);
    }

    // 슬롯이 속한 그룹이다. 스켈레톤에 없는 슬롯이면 비어 있다.
    const Optional<Name>& Group() const noexcept {
        return group_;
    }

private:
    Optional<Name> group_;
};

class SlotNode {
public:
    using Settings = SlotSettings;
    using Shared = SlotShared;

    explicit SlotNode(Allocator& allocator) noexcept
        : snapshot_(allocator), scratch_(allocator), noChannels_(allocator) {
    }

    void Reset() noexcept {
        snapshot_.Clear();
        slotWeight_ = 0.0f;
        sourceWeight_ = 0.0f;
    }

    Result<void> Update(AnimationUpdateContext& context, const Settings& settings,
                        const Shared& shared) noexcept {
        if (auto taken = TakeSnapshot(context, settings, shared); !taken) {
            return taken;
        }

        if (auto passed = PassInertialRequests(context, shared); !passed) {
            return passed;
        }

        const float previous = sourceWeight_;
        const AnimationSlotWeights weights =
            ComputeAnimationSlotWeights(snapshot_.playbacks.View());
        slotWeight_ = 0.0f;
        for (const AnimationSlotPlayback& playback : snapshot_.playbacks) {
            slotWeight_ += weights.Of(playback);
        }

        sourceWeight_ = weights.source;
        UpdateSource(context, settings, previous);
        return context.ShareSlot(settings.slot);
    }

    Result<void> Evaluate(AnimationEvaluateContext& context, const Settings&,
                          const Shared&) noexcept {
        if (slotWeight_ <= ZeroAnimationBlendWeight) {
            auto output = context.TakeInput(0);
            return output ? Result<void>::Success() : Result<void>::Failure(output.Error());
        }

        auto output = context.NewOutput();
        if (!output) {
            return Result<void>::Failure(output.Error());
        }

        Span<const Transform3f> source;
        const PoseChannels* sourceChannels = &noChannels_;
        if (context.IsInputEvaluated(0)) {
            source = context.Input(0).Local();
            sourceChannels = &context.Input(0).Channels();
        } else {
            // 바탕의 가중이 0에 가까워 평가하지 않았다. 결과에 보이지 않는 값을 준다(UE와 같다).
            auto reference = context.WorkPose();
            if (!reference) {
                return Result<void>::Failure(reference.Error());
            }

            ResetToReferencePose(context.Bones(), context.Required().Evaluate(), reference.Value());
            source = reference.Value();
        }

        AnimationSlotOptions options;
        options.extractRootMotion = context.LocksSlotRoot();
        options.attributeModes = context.Options().attributeModes;
        PoseChannels& channels = output.Value()->Channels();
        auto evaluated = EvaluateAnimationSlot(
            context.Bones(), context.Required(), snapshot_.playbacks.View(), options, source,
            *sourceChannels, output.Value()->Local(), channels, scratch_);
        if (!context.Options().evaluatesCurves) {
            channels.curves.Clear();
        }

        return evaluated;
    }

private:
    // 평가가 읽을 재생의 상태를 적어 둔다. 재생기는 갱신하는 동안만 읽을 수 있다.
    Result<void> TakeSnapshot(const AnimationUpdateContext& context, const Settings& settings,
                              const Shared& shared) noexcept {
        const AnimationCompositionPlayer* compositions = context.Compositions();
        if (compositions == nullptr || !shared.Group()) {
            snapshot_.Clear();
            return Result<void>::Success();
        }

        return compositions->SnapshotSlot(settings.slot, snapshot_);
    }

    // 이 슬롯의 그룹이 동작을 바로 바꿨으면 관성으로 잇게 한다. 끊긴 재생과 새 재생이 그룹의 다른
    // 슬롯을 쓸 수 있어 슬롯이 아니라 그룹을 본다(UE와 같다).
    static Result<void> PassInertialRequests(AnimationUpdateContext& context,
                                             const Shared& shared) noexcept {
        const AnimationCompositionPlayer* compositions = context.Compositions();
        if (compositions == nullptr || !shared.Group()) {
            return Result<void>::Success();
        }

        for (const AnimationCompositionInertialRequest& asked : compositions->InertialRequests()) {
            if (asked.slotGroup != *shared.Group()) {
                continue;
            }

            AnimationInertialRequest request;
            request.seconds = asked.duration;
            request.boneProfile = asked.boneProfile;
            request.fromComposition = true;
            if (auto passed = context.RequestInertialBlend(request); !passed) {
                return passed;
            }
        }

        return Result<void>::Success();
    }

    void UpdateSource(AnimationUpdateContext& context, const Settings& settings,
                      float previousWeight) noexcept {
        AnimationPoseUpdate options;
        options.inactive =
            sourceWeight_ < previousWeight || slotWeight_ >= 1.0f - ZeroAnimationBlendWeight;
        if (sourceWeight_ > ZeroAnimationBlendWeight) {
            context.UpdatePose(0, sourceWeight_, options);
            return;
        }

        if (settings.alwaysUpdateSource) {
            options.rootMotion = 0.0f;
            options.evaluate = false;
            context.UpdatePose(0, AlwaysUpdateWeight, options);
        }
    }

    AnimationSlotSnapshot snapshot_;
    // 재생들이 차지하는 비율과 바탕의 비율이다. 가산 재생은 바탕을 덮지 않으므로 합이 1을 넘을 수
    // 있다. 초기화한 뒤의 첫 갱신이 바탕을 비활성으로 보지 않도록 0에서 시작한다(UE와 같다).
    float slotWeight_ = 0.0f;
    float sourceWeight_ = 0.0f;
    AnimationSlotScratch scratch_;
    const PoseChannels noChannels_;
};

constexpr AnimationNodeType SlotTable[] = {
    WithSettings<SlotSettings, &ReadSlot>(
        PoseNode<SlotNode>(AnimationSlotNodeKey, "Slot", PoseCategory, SlotPins,
                           AnimationPoseRule::Pose,
                           "Shows the animation compositions that play in a slot over the source."),
        &GeneratedType<AnimationSlotNodeProperties>::Schema),
};

} // namespace

Span<const AnimationNodeType> SlotNodes() noexcept {
    return SlotTable;
}

} // namespace rocks::animation_nodes
