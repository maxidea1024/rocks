#include "AnimationSyncFields.h"
#include "AnimationPlayReferences.h"
#include "BuiltInAnimationNodes.h"

#include <AnimationGraph/AnimationBlendPlayback.h>
#include <AnimationGraph/AnimationClipPlayback.h>
#include <AnimationGraph/AnimationEvaluateContext.h>
#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationReferenceSink.h>
#include <AnimationGraph/AnimationUpdateContext.h>
#include <AnimationGraph/Nodes/AnimationBlendNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationBlendNodeProperties.h>
#include <AnimationGraph/Nodes/AnimationClipNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationClipNodeProperties.h>
#include <AnimationGraph/Nodes/AnimationPoseNodeTable.h>
#include <AnimationRuntime/Pose.h>
#include <AnimationRuntime/PoseAdditive.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/RequiredBones.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyReader.h>

// 자세를 만들어 내는 노드다: 참조 pose, 움직임 없음, 클립과 블렌드의
// 재생(Docs/Design/AnimationGraph 13.5·14.8절).
namespace rocks::animation_nodes {

Result<void> CollectClipReference(nodegraph::NodePropertyReader& properties,
                                  AnimationReferenceSink& references) noexcept {
    auto clip = properties.ReadGuid("clip", Guid{});
    return clip ? references.Add(AnimationReferenceKind::Clip, clip.Value())
                : Result<void>::Failure(clip.Error());
}

Result<void> CollectBlendReference(nodegraph::NodePropertyReader& properties,
                                   AnimationReferenceSink& references) noexcept {
    auto blend = properties.ReadGuid("blend", Guid{});
    return blend ? references.Add(AnimationReferenceKind::Blend, blend.Value())
                 : Result<void>::Failure(blend.Error());
}

namespace {

constexpr AnimationNodePin PoseOnlyPins[] = {
    AnimationOutputPin("Pose", AnimationPinType::Pose),
};

constexpr AnimationNodePin PlayClipPins[] = {
    AnimationInputPin("Rate", AnimationPinType::Float, AnimationValueSlot::FromFloat(1.0f)),
    AnimationInputPin("Start", AnimationPinType::Float),
    AnimationOutputPin("Pose", AnimationPinType::Pose),
};

constexpr AnimationNodePin PlayBlendPins[] = {
    AnimationInputPin("X", AnimationPinType::Float),
    AnimationInputPin("Y", AnimationPinType::Float),
    AnimationInputPin("Rate", AnimationPinType::Float, AnimationValueSlot::FromFloat(1.0f)),
    AnimationInputPin("Start", AnimationPinType::Float),
    AnimationOutputPin("Pose", AnimationPinType::Pose),
};

class ReferencePoseNode {
public:
    Result<void> Update(AnimationUpdateContext&) noexcept {
        return Result<void>::Success();
    }

    Result<void> Evaluate(AnimationEvaluateContext& context) noexcept {
        auto output = context.NewOutput();
        if (!output) {
            return Result<void>::Failure(output.Error());
        }

        ResetToReferencePose(context.Bones(), context.Required().Evaluate(),
                             output.Value()->Local());
        return Result<void>::Success();
    }
};

class AdditiveIdentityNode {
public:
    Result<void> Update(AnimationUpdateContext&) noexcept {
        return Result<void>::Success();
    }

    Result<void> Evaluate(AnimationEvaluateContext& context) noexcept {
        auto output = context.NewOutput();
        if (!output) {
            return Result<void>::Failure(output.Error());
        }

        ResetToAdditiveIdentity(context.Required().Evaluate(), output.Value()->Local());
        return Result<void>::Success();
    }
};

// 재생 노드의 설정이다. asset은 종류 안의 번호다.
struct PlaybackSettings {
    uint32 asset = 0;
    bool loop = true;
    bool resetOnRelevant = false;
    bool ignoreForAutomatic = false;
    AnimationSyncSettings sync;
};

Result<void> ReadPlaybackSettings(AnimationSettingsReader& reader, StringView field,
                                  AnimationReferenceKind kind, PlaybackSettings& out) noexcept {
    auto asset = reader.ReadReference(field, kind);
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    auto loop = reader.Properties().ReadBool("loop", out.loop);
    if (!loop) {
        return Result<void>::Failure(loop.Error());
    }

    auto reset = reader.Properties().ReadBool("resetOnRelevant", out.resetOnRelevant);
    if (!reset) {
        return Result<void>::Failure(reset.Error());
    }

    auto ignore = reader.Properties().ReadBool("ignoreForAutomatic", out.ignoreForAutomatic);
    if (!ignore) {
        return Result<void>::Failure(ignore.Error());
    }

    out.ignoreForAutomatic = ignore.Value();
    out.asset = asset.Value();
    out.loop = loop.Value();
    out.resetOnRelevant = reset.Value();
    return ReadPlaybackSync(reader, out.sync);
}

class PlayClipNode {
public:
    using Settings = PlaybackSettings;

    explicit PlayClipNode(Allocator&) noexcept {
    }

    static bool CountsForRemainingTime(const Settings& settings) noexcept {
        return !settings.ignoreForAutomatic;
    }

    void Reset() noexcept {
        playback_.Reset();
    }

    Result<void> Update(AnimationUpdateContext& context, const Settings& settings) noexcept {
        if (settings.resetOnRelevant && context.IsRestarted()) {
            playback_.Reset();
        }

        AnimationClipPlayStep step;
        step.clip = settings.asset;
        step.rate = context.Value(0).AsFloat();
        step.start = context.Value(1).AsFloat();
        step.loop = settings.loop;
        step.sync = settings.sync;
        return context.Play(playback_, step);
    }

    Result<void> Evaluate(AnimationEvaluateContext& context, const Settings&) noexcept {
        return context.Evaluate(playback_);
    }

private:
    AnimationClipPlayback playback_;
};

class PlayBlendNode {
public:
    using Settings = PlaybackSettings;

    explicit PlayBlendNode(Allocator& allocator) noexcept : playback_(allocator) {
    }

    static bool CountsForRemainingTime(const Settings& settings) noexcept {
        return !settings.ignoreForAutomatic;
    }

    Result<void> Create(const AnimationGraphBinding& binding, const Settings& settings) noexcept {
        return playback_.Create(binding, settings.asset);
    }

    void Reset() noexcept {
        playback_.Reset();
    }

    Result<void> Update(AnimationUpdateContext& context, const Settings& settings) noexcept {
        if (settings.resetOnRelevant && context.IsRestarted()) {
            playback_.Reset();
        }

        AnimationBlendPlayStep step;
        step.input = Vec2(context.Value(0).AsFloat(), context.Value(1).AsFloat());
        step.rate = context.Value(2).AsFloat();
        step.start = context.Value(3).AsFloat();
        step.loop = settings.loop;
        step.sync = settings.sync;
        return context.Play(playback_, step);
    }

    Result<void> Evaluate(AnimationEvaluateContext& context, const Settings&) noexcept {
        return context.Evaluate(playback_);
    }

private:
    AnimationBlendPlayback playback_;
};

Result<void> ReadPlayClipSettings(AnimationSettingsReader& reader, PlaybackSettings& out) noexcept {
    return ReadPlaybackSettings(reader, "clip", AnimationReferenceKind::Clip, out);
}

Result<void> ReadPlayBlendSettings(AnimationSettingsReader& reader,
                                   PlaybackSettings& out) noexcept {
    return ReadPlaybackSettings(reader, "blend", AnimationReferenceKind::Blend, out);
}

constexpr AnimationNodeType PlaybackTable[] = {
    PoseNode<ReferencePoseNode>(AnimationReferencePoseNodeKey, "Reference Pose", PoseCategory,
                                PoseOnlyPins, AnimationPoseRule::Pose),
    PoseNode<AdditiveIdentityNode>(AnimationAdditiveIdentityNodeKey, "Additive Identity",
                                   PoseCategory, PoseOnlyPins, AnimationPoseRule::AnyAdditive,
                                   "An additive pose that changes nothing."),
    WithReferences(WithSettings<PlaybackSettings, &ReadPlayClipSettings>(
                       PoseNode<PlayClipNode>(AnimationClipNodeKey, "Play Clip", PoseCategory,
                                              PlayClipPins, AnimationPoseRule::Asset),
                       &GeneratedType<AnimationClipNodeProperties>::Schema),
                   &CollectClipReference),
    WithReferences(WithSettings<PlaybackSettings, &ReadPlayBlendSettings>(
                       PoseNode<PlayBlendNode>(AnimationBlendNodeKey, "Play Blend", PoseCategory,
                                               PlayBlendPins, AnimationPoseRule::Asset),
                       &GeneratedType<AnimationBlendNodeProperties>::Schema),
                   &CollectBlendReference),
};

} // namespace

Span<const AnimationNodeType> PlaybackNodes() noexcept {
    return PlaybackTable;
}

} // namespace rocks::animation_nodes
