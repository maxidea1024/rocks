#include "AnimationSyncFields.h"
#include "BuiltInAnimationNodes.h"

#include <AnimationGraph/AnimationEvaluateContext.h>
#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationPoseSync.h>
#include <AnimationGraph/AnimationUpdateContext.h>
#include <AnimationGraph/Nodes/AnimationPoseNodeTable.h>
#include <AnimationGraph/Nodes/AnimationPropertyFields.h>
#include <AnimationGraph/Nodes/AnimationSyncNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSyncNodeProperties.h>
#include <Meta/GeneratedType.h>

// 아래의 재생에 동기 그룹을 정해 주는 노드와, 재생 노드가 함께 쓰는 동기
// 속성이다(Docs/Design/AnimationGraph 18.2절).
namespace rocks::animation_nodes {
namespace {

constexpr AnimationNodePin SyncPins[] = {
    AnimationInputPin("Source", AnimationPinType::Pose),
    AnimationOutputPin("Pose", AnimationPinType::Pose),
};

Result<void> ReadSyncFields(AnimationSettingsReader& reader, AnimationSyncSettings& out) noexcept {
    AnimationPropertyFields fields(reader.Properties());
    fields.Enum("syncMethod", AnimationSyncMethodCount, out.method);
    fields.Enum("syncRole", AnimationSyncRoleCount, out.role);
    if (auto read = fields.Finish(); !read) {
        return read;
    }

    auto group = reader.ReadName("syncGroup");
    if (!group) {
        return Result<void>::Failure(group.Error());
    }

    out.group = group.Value();
    return Result<void>::Success();
}

Result<void> ReadSync(AnimationSettingsReader& reader, AnimationPoseSync& out) noexcept {
    AnimationPropertyFields fields(reader.Properties());
    fields.Enum("syncRole", AnimationSyncRoleCount, out.role);
    if (auto read = fields.Finish(); !read) {
        return read;
    }

    auto group = reader.ReadName("syncGroup");
    if (!group) {
        return Result<void>::Failure(group.Error());
    }

    out.group = group.Value();
    return Result<void>::Success();
}

class SyncNode {
public:
    using Settings = AnimationPoseSync;

    Result<void> Update(AnimationUpdateContext& context, const Settings& settings) noexcept {
        AnimationPoseUpdate options;
        options.sync = settings;
        context.UpdatePose(0, 1.0f, options);
        return Result<void>::Success();
    }

    Result<void> Evaluate(AnimationEvaluateContext& context, const Settings&) noexcept {
        auto output = context.TakeInput(0);
        return output ? Result<void>::Success() : Result<void>::Failure(output.Error());
    }
};

constexpr AnimationNodeType SyncTable[] = {
    WithSettings<AnimationPoseSync, &ReadSync>(
        PoseNode<SyncNode>(AnimationSyncNodeKey, "Sync", PoseCategory, SyncPins,
                           AnimationPoseRule::SameAsInputs,
                           "Puts the clips and blends below that use the Graph method in a sync "
                           "group."),
        &GeneratedType<AnimationSyncNodeProperties>::Schema),
};

} // namespace

Result<void> ReadPlaybackSync(AnimationSettingsReader& reader,
                              AnimationSyncSettings& out) noexcept {
    if (auto read = ReadSyncFields(reader, out); !read) {
        return read;
    }

    AnimationPropertyFields fields(reader.Properties());
    fields.Bool("startAtOwnPosition", out.startAtOwnPosition);
    return fields.Finish();
}

Result<void> ReadSampleSync(AnimationSettingsReader& reader, AnimationSyncSettings& out) noexcept {
    if (auto read = ReadSyncFields(reader, out); !read) {
        return read;
    }

    return CanSampleTakeSyncRole(out.role) ? Result<void>::Success()
                                           : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Span<const AnimationNodeType> SyncNodes() noexcept {
    return SyncTable;
}

} // namespace rocks::animation_nodes
