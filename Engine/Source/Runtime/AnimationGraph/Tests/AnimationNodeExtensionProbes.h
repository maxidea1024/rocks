#pragma once

#include <AnimationGraph/AnimationBindContext.h>
#include <AnimationGraph/AnimationEvaluateContext.h>
#include <AnimationGraph/AnimationNodeAsset.h>
#include <AnimationGraph/AnimationNodeAssetField.h>
#include <AnimationGraph/AnimationNodeType.h>
#include <AnimationGraph/AnimationUpdateContext.h>
#include <AnimationGraph/Nodes/AnimationClipNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationClipNodeProperties.h>
#include <AnimationGraph/Nodes/AnimationCurveProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationCurveProperties.h>
#include <AnimationGraph/Nodes/AnimationPoseNodeTable.h>
#include <AnimationRuntime/Pose.h>
#include <AnimationRuntime/RequiredBones.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <Meta/GeneratedType.h>

// 다른 모듈이 더한 것처럼 쓰는 시험용 노드다(Docs/Design/AnimationGraph 22.4절). 모두 기준
// 자세에서 본 1의 이동을 (x, 0, 0)으로 바꾼 자세를 낸다.
namespace animation_node_probe {

using namespace rocks;

inline constexpr uint16 MovedBone = 1;

inline constexpr AnimationNodePin PoseOutput[] = {
    AnimationOutputPin("Pose", AnimationPinType::Pose),
};

inline Result<void> WriteOffsetPose(AnimationEvaluateContext& context, float x) noexcept {
    auto output = context.NewOutput();
    if (!output) {
        return Result<void>::Failure(output.Error());
    }

    const Span<Transform3f> local = output.Value()->Local();
    ResetToReferencePose(context.Bones(), context.Required().Evaluate(), local);
    local[MovedBone].translation = Vec3(x, 0.0f, 0.0f);
    return Result<void>::Success();
}

// --- 컴포넌트가 준 값을 읽는 노드 ---

struct OffsetInput {
    float x = 0.0f;
};

// OffsetInput의 x다. 없으면 0이다.
class InputOffsetNode {
public:
    Result<void> Update(AnimationUpdateContext&) noexcept {
        return Result<void>::Success();
    }

    Result<void> Evaluate(AnimationEvaluateContext& context) noexcept {
        const OffsetInput* const input = context.Options().inputs.Find<OffsetInput>();
        return WriteOffsetPose(context, input != nullptr ? input->x : 0.0f);
    }
};

inline constexpr StringView InputOffsetKey = "Test.InputOffset";

constexpr AnimationNodeType InputOffsetType() noexcept {
    AnimationNodeType type = animation_nodes::PoseNode<InputOffsetNode>(
        InputOffsetKey, "Input Offset", "Test", PoseOutput, AnimationPoseRule::Pose);
    type.usesInputs = true;
    type.needsEveryBone = true;
    return type;
}

// --- 에셋을 읽는 노드 ---

class FirstNodeAsset final : public AnimationNodeAssetOf<FirstNodeAsset> {
public:
    explicit FirstNodeAsset(float offset) noexcept : x(offset) {
    }

    const float x;
};

class SecondNodeAsset final : public AnimationNodeAssetOf<SecondNodeAsset> {
public:
    explicit SecondNodeAsset(float offset) noexcept : x(offset) {
    }

    const float x;
};

struct AssetOffsetSettings {
    uint32 asset = 0;
};

template <class NodeAsset>
class AssetOffsetNode {
public:
    using Settings = AssetOffsetSettings;

    struct Shared {
        explicit Shared(Allocator&) noexcept {
        }

        Result<void> Bind(AnimationBindContext& context, const Settings& settings) noexcept {
            const auto* const found = context.NodeAsset<NodeAsset>(settings.asset);
            if (found == nullptr) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            asset = found;
            return Result<void>::Success();
        }

        const NodeAsset* asset = nullptr;
    };

    Result<void> Update(AnimationUpdateContext&, const Settings&, const Shared&) noexcept {
        return Result<void>::Success();
    }

    Result<void> Evaluate(AnimationEvaluateContext& context, const Settings&,
                          const Shared& shared) noexcept {
        return WriteOffsetPose(context, shared.asset->x);
    }
};

inline Result<void> ReadAssetOffset(AnimationSettingsReader& reader, StringView field,
                                    AssetOffsetSettings& out) noexcept {
    auto asset = reader.ReadReference(field, AnimationReferenceKind::NodeAsset);
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    out.asset = asset.Value();
    return Result<void>::Success();
}

inline Result<void> ReadFirstOffset(AnimationSettingsReader& reader,
                                    AssetOffsetSettings& out) noexcept {
    return ReadAssetOffset(reader, "curve", out);
}

inline Result<void> ReadSecondOffset(AnimationSettingsReader& reader,
                                     AssetOffsetSettings& out) noexcept {
    return ReadAssetOffset(reader, "clip", out);
}

inline constexpr StringView FirstOffsetKey = "Test.FirstOffset";
inline constexpr StringView SecondOffsetKey = "Test.SecondOffset";

// fields는 curve 속성에서 FirstNodeAsset을 만드는 칸이다.
constexpr AnimationNodeType FirstOffsetType(Span<const AnimationNodeAssetField> fields,
                                            StringView key = FirstOffsetKey) noexcept {
    AnimationNodeType type = animation_nodes::WithSettings<AssetOffsetSettings, &ReadFirstOffset>(
        animation_nodes::PoseNode<AssetOffsetNode<FirstNodeAsset>>(
            key, "First Offset", "Test", PoseOutput, AnimationPoseRule::Pose),
        &GeneratedType<AnimationCurveProperties>::Schema);
    type.assetFields = fields;
    return type;
}

// fields는 clip 속성에서 SecondNodeAsset을 만드는 칸이다.
constexpr AnimationNodeType SecondOffsetType(Span<const AnimationNodeAssetField> fields) noexcept {
    AnimationNodeType type = animation_nodes::WithSettings<AssetOffsetSettings, &ReadSecondOffset>(
        animation_nodes::PoseNode<AssetOffsetNode<SecondNodeAsset>>(
            SecondOffsetKey, "Second Offset", "Test", PoseOutput, AnimationPoseRule::Pose),
        &GeneratedType<AnimationClipNodeProperties>::Schema);
    type.assetFields = fields;
    return type;
}

// --- 상태를 보이는 노드 ---

struct OffsetView {
    float x = 0.0f;
    uint32 updates = 0;
};

// OffsetInput의 x를 기억하고 OffsetView로 보인다.
class ShownOffsetNode {
public:
    // 참이면 갱신이 실패한다. 한 스레드에서만 쓴다.
    static inline bool failsUpdate = false;

    explicit ShownOffsetNode(Allocator&) noexcept {
    }

    void Reset() noexcept {
        view_ = {};
    }

    Result<void> Update(AnimationUpdateContext&) noexcept {
        ++view_.updates;
        return failsUpdate ? Result<void>::Failure(ErrorCode::OutOfMemory)
                           : Result<void>::Success();
    }

    Result<void> Evaluate(AnimationEvaluateContext& context) noexcept {
        const OffsetInput* const input = context.Options().inputs.Find<OffsetInput>();
        view_.x = input != nullptr ? input->x : 0.0f;
        return WriteOffsetPose(context, view_.x);
    }

    OffsetView Describe() const noexcept {
        return view_;
    }

private:
    OffsetView view_;
};

inline constexpr StringView ShownOffsetKey = "Test.ShownOffset";

constexpr AnimationNodeType ShownOffsetType() noexcept {
    AnimationNodeType type = animation_nodes::PoseNode<ShownOffsetNode>(
        ShownOffsetKey, "Shown Offset", "Test", PoseOutput, AnimationPoseRule::Pose);
    type.usesInputs = true;
    return type;
}

} // namespace animation_node_probe
