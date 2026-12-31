#include "AnimationIndexedPins.h"
#include "BuiltInAnimationNodes.h"

#include <Animation/BranchFilter.generated.h>
#include <AnimationGraph/AnimationBindContext.h>
#include <AnimationGraph/AnimationEvaluateContext.h>
#include <AnimationGraph/AnimationGraphBinding.h>
#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationNodePinList.h>
#include <AnimationGraph/AnimationUpdateContext.h>
#include <AnimationGraph/Nodes/AnimationLayeredBlendProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationLayeredBlendProperties.h>
#include <AnimationGraph/Nodes/AnimationNodeLod.h>
#include <AnimationGraph/Nodes/AnimationPoseLayer.generated.h>
#include <AnimationGraph/Nodes/AnimationPoseNodeTable.h>
#include <AnimationGraph/Nodes/AnimationPropertyFields.h>
#include <AnimationRuntime/Attributes/AnimationAttributeBlender.h>
#include <AnimationRuntime/Blend/AnimationBlendWeight.h>
#include <AnimationRuntime/BoneMask.h>
#include <AnimationRuntime/CurveBlend.h>
#include <AnimationRuntime/PerBoneBlendScratch.h>
#include <AnimationRuntime/PoseBlendPerBone.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/RequiredBones.h>
#include <AnimationRuntime/SkeletonBoneTable.h>
#include <Core/Math/MathUtility.h>
#include <Meta/GeneratedType.h>

// 본별 섞기 노드다(Docs/Design/AnimationGraph 14.8절, UE FAnimNode_LayeredBoneBlend).
namespace rocks::animation_nodes {
namespace {

constexpr AnimationNodePin LayeredBlendPins[] = {
    AnimationInputPin("Base", AnimationPinType::Pose),
    AnimationOutputPin("Pose", AnimationPinType::Pose),
};

constexpr IndexedPinNames LayerKeys("Layer");
constexpr IndexedPinNames LayerNames("Layer ");
constexpr IndexedPinNames LayerWeightKeys("Weight");
constexpr IndexedPinNames LayerWeightNames("Weight ");

static_assert(static_cast<uint8>(AnimationLayerCurveBlend::Override) ==
                  static_cast<uint8>(CurveBlendOption::Override) &&
              static_cast<uint8>(AnimationLayerCurveBlend::DoNotOverride) ==
                  static_cast<uint8>(CurveBlendOption::DoNotOverride) &&
              static_cast<uint8>(AnimationLayerCurveBlend::NormalizeByWeight) ==
                  static_cast<uint8>(CurveBlendOption::NormalizeByWeight) &&
              static_cast<uint8>(AnimationLayerCurveBlend::BlendByWeight) ==
                  static_cast<uint8>(CurveBlendOption::BlendByWeight) &&
              static_cast<uint8>(AnimationLayerCurveBlend::UseBasePose) ==
                  static_cast<uint8>(CurveBlendOption::UseBasePose) &&
              static_cast<uint8>(AnimationLayerCurveBlend::UseMaxValue) ==
                  static_cast<uint8>(CurveBlendOption::UseMaxValue) &&
              static_cast<uint8>(AnimationLayerCurveBlend::UseMinValue) ==
                  static_cast<uint8>(CurveBlendOption::UseMinValue));

struct LayerSettings {
    Span<const BranchFilter> branches;
    Name mask;
};

struct LayeredBlendSettings {
    Span<const LayerSettings> layers;
    AnimationLayerMode mode = AnimationLayerMode::Branch;
    PerBoneBlendFlags flags = PerBoneBlendFlags::None;
    CurveBlendOption curveBlend = CurveBlendOption::Override;
    int32 maxLod = EveryLod;
};

Result<nodegraph::NodePropertyList> OpenLayers(nodegraph::NodePropertyReader& properties) noexcept {
    using Layers = Result<nodegraph::NodePropertyList>;
    auto layers = properties.OpenStructArray("layers", GeneratedType<AnimationPoseLayer>::Schema());
    if (layers && layers.Value().Count() > MaxIndexedPins) {
        return Layers::Failure(ErrorCode::InvalidArgument);
    }

    return layers;
}

Result<void> ReadBranches(AnimationSettingsReader& layer, Span<const BranchFilter>& out) noexcept {
    auto opened =
        layer.Properties().OpenStructArray("branches", GeneratedType<BranchFilter>::Schema());
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    auto branches = layer.NewArray<BranchFilter>(opened.Value().Count());
    if (!branches) {
        return Result<void>::Failure(branches.Error());
    }

    for (usize index = 0; index < branches.Value().Size(); ++index) {
        auto element = opened.Value().Element(index);
        if (!element) {
            return Result<void>::Failure(element.Error());
        }

        AnimationSettingsReader branch = layer.Nested(element.Value());
        auto name = branch.ReadName("boneName");
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        BranchFilter& filter = branches.Value()[index];
        auto depth = element.Value().ReadInteger("blendDepth", filter.blendDepth);
        if (!depth) {
            return Result<void>::Failure(depth.Error());
        }

        filter.boneName = name.Value();
        filter.blendDepth = static_cast<int32>(depth.Value());
    }

    out = branches.Value();
    return Result<void>::Success();
}

Result<void> ReadLayers(AnimationSettingsReader& reader, Span<const LayerSettings>& out) noexcept {
    auto opened = OpenLayers(reader.Properties());
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    auto layers = reader.NewArray<LayerSettings>(opened.Value().Count());
    if (!layers) {
        return Result<void>::Failure(layers.Error());
    }

    for (usize index = 0; index < layers.Value().Size(); ++index) {
        auto element = opened.Value().Element(index);
        if (!element) {
            return Result<void>::Failure(element.Error());
        }

        LayerSettings& layer = layers.Value()[index];
        AnimationSettingsReader nested = reader.Nested(element.Value());
        auto mask = nested.ReadName("mask");
        if (!mask) {
            return Result<void>::Failure(mask.Error());
        }

        layer.mask = mask.Value();
        if (auto read = ReadBranches(nested, layer.branches); !read) {
            return read;
        }
    }

    out = layers.Value();
    return Result<void>::Success();
}

Result<void> ReadLayeredBlend(AnimationSettingsReader& reader, LayeredBlendSettings& out) noexcept {
    bool meshSpaceRotation = false;
    bool rootSpaceRotation = false;
    bool meshSpaceScale = false;
    AnimationPropertyFields fields(reader.Properties());
    fields.Enum("mode", AnimationLayerModeCount, out.mode);
    fields.Bool("meshSpaceRotation", meshSpaceRotation);
    fields.Bool("rootSpaceRotation", rootSpaceRotation);
    fields.Bool("meshSpaceScale", meshSpaceScale);
    fields.Enum("curveBlend", AnimationLayerCurveBlendCount, out.curveBlend);
    ReadMaxLod(fields, out.maxLod);
    if (auto read = fields.Finish(); !read) {
        return read;
    }

    if (meshSpaceRotation) {
        // 루트 공간은 메시 공간을 켰을 때만 듣는다(UE와 같다).
        out.flags = rootSpaceRotation ? PerBoneBlendFlags::RootSpaceRotation
                                      : PerBoneBlendFlags::MeshSpaceRotation;
    }

    if (meshSpaceScale) {
        out.flags = out.flags | PerBoneBlendFlags::MeshSpaceScale;
    }

    return ReadLayers(reader, out.layers);
}

Result<void> DescribeLayeredBlend(nodegraph::NodePropertyReader& properties,
                                  AnimationNodePinList& pins) noexcept {
    auto layers = OpenLayers(properties);
    if (!layers) {
        return Result<void>::Failure(layers.Error());
    }

    for (uint32 index = 0; index < layers.Value().Count(); ++index) {
        AnimationNodePin pose = AnimationInputPin(LayerKeys[index], AnimationPinType::Pose);
        pose.displayName = LayerNames[index];
        if (auto added = pins.Add(pose); !added) {
            return added;
        }

        AnimationNodePin weight = AnimationInputPin(LayerWeightKeys[index], AnimationPinType::Float,
                                                    AnimationValueSlot::FromFloat(1.0f));
        weight.displayName = LayerWeightNames[index];
        if (auto added = pins.Add(weight); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 본에 연결한 커브 하나와 그 본을 덮는 층이다.
struct LayerCurveOwner {
    Name curve;
    uint32 layer = 0;
};

// 메시마다 한 번 구하는 본별 가중이다. 층의 가중은 갱신마다 곱한다.
class LayeredBlendShared {
public:
    explicit LayeredBlendShared(Allocator& allocator) noexcept
        : weights_(allocator), curveOwners_(allocator) {
    }

    Result<void> Bind(AnimationBindContext& context,
                      const LayeredBlendSettings& settings) noexcept {
        Array<BoneMaskWeight> skeletonWeights(weights_.GetAllocator());
        auto made = settings.mode == AnimationLayerMode::Branch
                        ? BindBranches(context, settings, skeletonWeights)
                        : BindMasks(context, settings, skeletonWeights);
        if (!made) {
            return made;
        }

        if (auto sized = weights_.TryResize(context.Bones().BoneCount()); !sized) {
            return sized;
        }

        MapMaskWeightsToPose(context.SkeletonBones(), context.Bones(), skeletonWeights.View(),
                             weights_.View());
        return BindCurves(context);
    }

    // 본마다 덮는 층과 그 가중이다.
    Span<const BoneMaskWeight> Weights() const noexcept {
        return weights_.View();
    }

    // 층이 덮는 본에 연결한 커브다. 여기에 없는 커브는 모든 입력의 것을 합친다.
    Span<const LayerCurveOwner> CurveOwners() const noexcept {
        return curveOwners_.View();
    }

private:
    Result<void> BindBranches(AnimationBindContext& context, const LayeredBlendSettings& settings,
                              Array<BoneMaskWeight>& out) noexcept {
        Array<Span<const BranchFilter>> branches(weights_.GetAllocator());
        for (const LayerSettings& layer : settings.layers) {
            for (const BranchFilter& branch : layer.branches) {
                if (branch.boneName.IsNone() ||
                    context.SkeletonBones().FindBone(branch.boneName) >= 0) {
                    continue;
                }

                if (auto warned = context.WarnMissingBone(branch.boneName); !warned) {
                    return warned;
                }
            }

            if (auto added = branches.TryPushBack(layer.branches); !added) {
                return added;
            }
        }

        return CreateBranchMaskWeights(context.SkeletonBones(), branches.View(), out);
    }

    Result<void> BindMasks(AnimationBindContext& context, const LayeredBlendSettings& settings,
                           Array<BoneMaskWeight>& out) noexcept {
        Array<Span<const BlendMaskEntry>> masks(weights_.GetAllocator());
        for (const LayerSettings& layer : settings.layers) {
            const AnimationBoneMask* mask =
                layer.mask.IsNone() ? nullptr : context.FindMask(layer.mask);
            if (mask == nullptr && !layer.mask.IsNone()) {
                if (auto warned = context.WarnMissingMask(layer.mask); !warned) {
                    return warned;
                }
            }

            // 마스크가 없는 층은 아무 본도 덮지 않는다.
            if (auto added = masks.TryPushBack(mask != nullptr ? mask->entries.View()
                                                               : Span<const BlendMaskEntry>());
                !added) {
                return added;
            }
        }

        return CreateBlendMaskWeights(context.SkeletonBones(), masks.View(), out);
    }

    // 본을 여럿 연결한 커브는 가중이 있는 첫 본의 층이 갖는다(UE와 같다).
    Result<void> BindCurves(const AnimationBindContext& context) noexcept {
        for (const AnimationBoneCurve& linked : context.BoneCurves()) {
            const BoneMaskWeight& weight = weights_[linked.bone];
            if (weight.weight <= 0.0f || HasOwner(linked.curve)) {
                continue;
            }

            LayerCurveOwner owner;
            owner.curve = linked.curve;
            owner.layer = static_cast<uint32>(weight.sourceIndex);
            if (auto added = curveOwners_.TryPushBack(owner); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    bool HasOwner(Name curve) const noexcept {
        for (const LayerCurveOwner& owner : curveOwners_) {
            if (owner.curve == curve) {
                return true;
            }
        }

        return false;
    }

    Array<BoneMaskWeight> weights_;
    Array<LayerCurveOwner> curveOwners_;
};

class LayeredBlendNode {
public:
    using Settings = LayeredBlendSettings;
    using Shared = LayeredBlendShared;

    explicit LayeredBlendNode(Allocator& allocator) noexcept
        : layerWeights_(allocator), boneWeights_(allocator), maxWeights_(allocator),
          poses_(allocator), curves_(allocator), filtered_(allocator), noCurves_(allocator),
          scratch_(allocator) {
    }

    Result<void> Create(const AnimationGraphBinding& binding, const Settings& settings,
                        const Shared& shared) noexcept {
        const usize layers = settings.layers.Size();
        if (auto sized = layerWeights_.TryResize(layers); !sized) {
            return sized;
        }

        if (auto sized = maxWeights_.TryResize(layers); !sized) {
            return sized;
        }

        if (auto sized = poses_.TryResize(layers); !sized) {
            return sized;
        }

        if (auto sized = curves_.TryResize(layers); !sized) {
            return sized;
        }

        if (auto sized = boneWeights_.TryResize(binding.Bones().BoneCount()); !sized) {
            return sized;
        }

        // 바탕이 처음이고 그 뒤가 층이다.
        while (!shared.CurveOwners().IsEmpty() && filtered_.Size() < layers + 1) {
            if (auto added = filtered_.TryEmplaceBack(filtered_.GetAllocator()); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        return Result<void>::Success();
    }

    void Reset() noexcept {
    }

    Result<void> Update(AnimationUpdateContext& context, const Settings& settings,
                        const Shared& shared) noexcept {
        const bool skips = IsPastMaxLod(context, settings.maxLod);
        for (uint32 layer = 0; layer < layerWeights_.Size(); ++layer) {
            const float weight = math::Clamp(context.Value(layer).AsFloat(), 0.0f, 1.0f);
            layerWeights_[layer] = !skips && weight > ZeroAnimationBlendWeight ? weight : 0.0f;
        }

        // 루트 본을 덮은 만큼 층의 이동을 쓰고 나머지는 바탕의 이동이다.
        const BoneMaskWeight& root = shared.Weights()[RootBone];
        const float rootWeight = math::Clamp(root.weight, 0.0f, 1.0f);
        float baseRootMotion = 1.0f;
        for (uint32 layer = 0; layer < layerWeights_.Size(); ++layer) {
            const float weight = layerWeights_[layer];
            if (weight == 0.0f) {
                continue;
            }

            AnimationPoseUpdate options;
            options.rootMotion =
                static_cast<uint32>(root.sourceIndex) == layer ? weight * rootWeight : 0.0f;
            baseRootMotion -= *options.rootMotion;
            context.UpdatePose(1 + layer, weight, options);
        }

        AnimationPoseUpdate base;
        base.rootMotion = baseRootMotion;
        context.UpdatePose(0, 1.0f, base);
        return Result<void>::Success();
    }

    Result<void> Evaluate(AnimationEvaluateContext& context, const Settings& settings,
                          const Shared& shared) noexcept {
        if (!HasLayers()) {
            auto output = context.TakeInput(0);
            return output ? Result<void>::Success() : Result<void>::Failure(output.Error());
        }

        auto output = context.NewOutput();
        if (!output) {
            return Result<void>::Failure(output.Error());
        }

        auto base = CollectInputs(context, shared);
        if (!base) {
            return Result<void>::Failure(base.Error());
        }

        UpdateDesiredBoneWeights(shared.Weights(), layerWeights_.View(), boneWeights_.View());
        if (auto blended = BlendPosesPerBoneFilter(
                context.Bones(), context.Input(0).Local(), poses_.View(), boneWeights_.View(),
                settings.flags, context.Required().Evaluate(), output.Value()->Local(),
                maxWeights_.View(), scratch_);
            !blended) {
            return blended;
        }

        PoseChannels& channels = output.Value()->Channels();
        if (auto blended =
                BlendCurvesPerBoneFilter(*base.Value(), curves_.View(), maxWeights_.View(),
                                         settings.curveBlend, channels.curves);
            !blended) {
            return blended;
        }

        return BlendAttributes(context, channels.attributes);
    }

private:
    static constexpr uint32 RootBone = 0;

    bool HasLayers() const noexcept {
        for (const float weight : layerWeights_) {
            if (weight > 0.0f) {
                return true;
            }
        }

        return false;
    }

    // 본마다 자세를 섞은 가중으로 섞는다. 본 하나는 바탕과 층 하나만 섞는다.
    Result<void> BlendAttributes(AnimationEvaluateContext& context,
                                 AnimationAttributeSet& out) const noexcept {
        const auto weightOfLayer = [this](uint16 bone) noexcept {
            return math::Clamp(boneWeights_[bone].weight, 0.0f, 1.0f);
        };
        const auto weightOfBase = [&weightOfLayer](uint16 bone) noexcept {
            return 1.0f - weightOfLayer(bone);
        };
        AnimationAttributeBlender& blender = context.AttributeBlender();
        blender.Begin();
        if (auto added = blender.TryAdd(context.Input(0).Channels().attributes, weightOfBase);
            !added) {
            return added;
        }

        for (uint32 layer = 0; layer < layerWeights_.Size(); ++layer) {
            if (layerWeights_[layer] == 0.0f) {
                continue;
            }

            const auto weightOf = [this, layer, &weightOfLayer](uint16 bone) noexcept {
                return static_cast<uint32>(boneWeights_[bone].sourceIndex) == layer
                           ? weightOfLayer(bone)
                           : 0.0f;
            };
            if (auto added =
                    blender.TryAdd(context.Input(1 + layer).Channels().attributes, weightOf);
                !added) {
                return added;
            }
        }

        return blender.TryFinish(
            [&](uint16 bone) noexcept {
                return AnimationAttributeBlender::CountedWeight(weightOfBase(bone)) +
                       AnimationAttributeBlender::CountedWeight(weightOfLayer(bone));
            },
            out);
    }

    // 층의 자세와 커브를 모으고 바탕의 커브를 돌려준다.
    Result<const CurveSet*> CollectInputs(const AnimationEvaluateContext& context,
                                          const Shared& shared) noexcept {
        const AnimationPoseBuffer& base = context.Input(0);
        for (uint32 layer = 0; layer < layerWeights_.Size(); ++layer) {
            // 쓰지 않는 층의 가중은 0이라 자세를 읽지 않지만 함수는 층의 수만큼 받는다.
            poses_[layer] = base.Local();
            curves_[layer] = &noCurves_;
            if (layerWeights_[layer] == 0.0f) {
                continue;
            }

            const AnimationPoseBuffer& input = context.Input(1 + layer);
            auto curves = FilterCurves(input.Channels().curves, 1 + layer, shared);
            if (!curves) {
                return curves;
            }

            poses_[layer] = input.Local();
            curves_[layer] = curves.Value();
        }

        return FilterCurves(base.Channels().curves, 0, shared);
    }

    // 다른 입력이 갖는 커브를 뺀다. input은 pose 입력의 번호다.
    Result<const CurveSet*> FilterCurves(const CurveSet& curves, uint32 input,
                                         const Shared& shared) noexcept {
        using Filtered = Result<const CurveSet*>;
        if (shared.CurveOwners().IsEmpty()) {
            return Filtered::Success(&curves);
        }

        CurveSet& filtered = filtered_[input];
        if (auto copied = OverrideCurves(filtered, curves); !copied) {
            return Filtered::Failure(copied.Error());
        }

        for (const LayerCurveOwner& owner : shared.CurveOwners()) {
            // 층을 쓰지 않는 동안에는 바탕의 것을 쓴다.
            const uint32 source = layerWeights_[owner.layer] > 0.0f ? 1 + owner.layer : 0;
            if (source != input) {
                filtered.Remove(owner.curve);
            }
        }

        return Filtered::Success(&filtered);
    }

    // 0에서 1이고, 의미가 없으면 꼭 0이다.
    Array<float> layerWeights_;
    // 평가 하나 안에서만 쓰는 자리다.
    Array<BoneMaskWeight> boneWeights_;
    Array<float> maxWeights_;
    Array<Span<const Transform3f>> poses_;
    Array<const CurveSet*> curves_;
    Array<CurveSet> filtered_;
    const CurveSet noCurves_;
    PerBoneBlendScratch scratch_;
};

constexpr AnimationNodeType LayeredTable[] = {
    WithDescribedPins(
        WithSettings<LayeredBlendSettings, &ReadLayeredBlend>(
            PoseNode<LayeredBlendNode>(AnimationLayeredBlendNodeKey, "Layered Blend Per Bone",
                                       PoseBlendCategory, LayeredBlendPins, AnimationPoseRule::Pose,
                                       "Replaces parts of the body with other poses."),
            &GeneratedType<AnimationLayeredBlendProperties>::Schema),
        &DescribeLayeredBlend),
};

} // namespace

Span<const AnimationNodeType> LayeredNodes() noexcept {
    return LayeredTable;
}

} // namespace rocks::animation_nodes
