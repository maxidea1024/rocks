#include "AnimationSyncFields.h"
#include "AnimationPlayReferences.h"
#include "BuiltInAnimationNodes.h"

#include <AnimationGraph/AnimationBlendPlayback.h>
#include <AnimationGraph/AnimationClipPlayback.h>
#include <AnimationGraph/AnimationEvaluateContext.h>
#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationUpdateContext.h>
#include <AnimationGraph/Nodes/AnimationBlendSampleProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationBlendSampleProperties.h>
#include <AnimationGraph/Nodes/AnimationClipSampleProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationClipSampleProperties.h>
#include <AnimationGraph/Nodes/AnimationPoseNodeTable.h>
#include <AnimationGraph/Nodes/AnimationPropertyFields.h>
#include <Meta/GeneratedType.h>

// 시간이나 위치를 값으로 받는 표본 노드다(Docs/Design/AnimationGraph 14.8절).
namespace rocks::animation_nodes {
namespace {

constexpr AnimationNodePin ClipSamplePins[] = {
    AnimationInputPin("Time", AnimationPinType::Float),
    AnimationOutputPin("Pose", AnimationPinType::Pose),
};

constexpr AnimationNodePin BlendSamplePins[] = {
    AnimationInputPin("X", AnimationPinType::Float),
    AnimationInputPin("Y", AnimationPinType::Float),
    AnimationInputPin("Position", AnimationPinType::Float),
    AnimationOutputPin("Pose", AnimationPinType::Pose),
};

// asset은 종류 안의 번호다.
struct SampleSettings {
    uint32 asset = 0;
    bool loop = true;
    bool advance = false;
    AnimationSyncSettings sync;
};

Result<void> ReadSample(AnimationSettingsReader& reader, StringView field,
                        AnimationReferenceKind kind, SampleSettings& out) noexcept {
    auto asset = reader.ReadReference(field, kind);
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    out.asset = asset.Value();
    AnimationPropertyFields fields(reader.Properties());
    fields.Bool("loop", out.loop);
    fields.Bool("advance", out.advance);
    if (auto read = fields.Finish(); !read) {
        return read;
    }

    return ReadSampleSync(reader, out.sync);
}

Result<void> ReadClipSample(AnimationSettingsReader& reader, SampleSettings& out) noexcept {
    return ReadSample(reader, "clip", AnimationReferenceKind::Clip, out);
}

Result<void> ReadBlendSample(AnimationSettingsReader& reader, SampleSettings& out) noexcept {
    return ReadSample(reader, "blend", AnimationReferenceKind::Blend, out);
}

class ClipSampleNode {
public:
    using Settings = SampleSettings;

    explicit ClipSampleNode(Allocator&) noexcept {
    }

    void Reset() noexcept {
        playback_.Reset();
    }

    Result<void> Update(AnimationUpdateContext& context, const Settings& settings) noexcept {
        AnimationClipSampleStep step;
        step.clip = settings.asset;
        step.seconds = context.Value(0).AsFloat();
        step.loop = settings.loop;
        step.advance = settings.advance;
        step.sync = settings.sync;
        return context.Sample(playback_, step);
    }

    Result<void> Evaluate(AnimationEvaluateContext& context, const Settings&) noexcept {
        return context.Evaluate(playback_);
    }

private:
    AnimationClipPlayback playback_;
};

class BlendSampleNode {
public:
    using Settings = SampleSettings;

    explicit BlendSampleNode(Allocator& allocator) noexcept : playback_(allocator) {
    }

    Result<void> Create(const AnimationGraphBinding& binding, const Settings& settings) noexcept {
        return playback_.Create(binding, settings.asset);
    }

    void Reset() noexcept {
        playback_.Reset();
    }

    Result<void> Update(AnimationUpdateContext& context, const Settings& settings) noexcept {
        AnimationBlendSampleStep step;
        step.input = Vec2(context.Value(0).AsFloat(), context.Value(1).AsFloat());
        step.position = context.Value(2).AsFloat();
        step.loop = settings.loop;
        step.advance = settings.advance;
        step.sync = settings.sync;
        return context.Sample(playback_, step);
    }

    Result<void> Evaluate(AnimationEvaluateContext& context, const Settings&) noexcept {
        return context.Evaluate(playback_);
    }

private:
    AnimationBlendPlayback playback_;
};

constexpr AnimationNodeType SampleTable[] = {
    WithReferences(WithSettings<SampleSettings, &ReadClipSample>(
                       PoseNode<ClipSampleNode>(
                           AnimationClipSampleNodeKey, "Sample Clip", PoseCategory, ClipSamplePins,
                           AnimationPoseRule::Asset, "The pose of a clip at a time that you give."),
                       &GeneratedType<AnimationClipSampleProperties>::Schema),
                   &CollectClipReference),
    WithReferences(WithSettings<SampleSettings, &ReadBlendSample>(
                       PoseNode<BlendSampleNode>(
                           AnimationBlendSampleNodeKey, "Sample Blend", PoseCategory,
                           BlendSamplePins, AnimationPoseRule::Asset,
                           "The pose of a blend at a position from 0 to 1 that you give."),
                       &GeneratedType<AnimationBlendSampleProperties>::Schema),
                   &CollectBlendReference),
};

} // namespace

Span<const AnimationNodeType> SampleNodes() noexcept {
    return SampleTable;
}

} // namespace rocks::animation_nodes
