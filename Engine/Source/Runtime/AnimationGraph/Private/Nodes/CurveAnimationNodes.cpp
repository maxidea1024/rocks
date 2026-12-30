#include "AnimationIndexedPins.h"
#include "AnimationNodeNames.h"
#include "BuiltInAnimationNodes.h"

#include <AnimationGraph/AnimationEvaluateContext.h>
#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationNodePinList.h>
#include <AnimationGraph/AnimationProgramLimits.h>
#include <AnimationGraph/AnimationUpdateContext.h>
#include <AnimationGraph/Nodes/AnimationModifyCurvesProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationModifyCurvesProperties.h>
#include <AnimationGraph/Nodes/AnimationNodeLod.h>
#include <AnimationGraph/Nodes/AnimationPoseNodeTable.h>
#include <AnimationGraph/Nodes/AnimationPropertyFields.h>
#include <AnimationGraph/Nodes/AnimationRemoveCurvesProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationRemoveCurvesProperties.h>
#include <AnimationRuntime/Blend/AnimationBlendWeight.h>
#include <AnimationRuntime/CurveSet.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Meta/GeneratedType.h>

// 커브 바꾸기와 지우기 노드다(Docs/Design/AnimationGraph 17.8절).
namespace rocks::animation_nodes {
namespace {

constexpr StringView PoseCurveCategory = "Poses|Curves";

constexpr usize MaxModifiedCurves = AnimationMaxModifiedCurves;
constexpr usize MaxRemovedCurves = 256;

constexpr IndexedPinNames CurveValueKeys("Value");
constexpr IndexedPinNames CurveValueNames("Value ");

// 값 입력의 번호다. 커브의 값은 그 뒤로 이어진다.
constexpr uint32 AlphaInput = 0;
constexpr uint32 FirstCurveInput = 1;

constexpr AnimationNodePin ModifyCurvesPins[] = {
    AnimationInputPin("Source", AnimationPinType::Pose),
    AnimationInputPin("Alpha", AnimationPinType::Float, AnimationValueSlot::FromFloat(1.0f)),
    AnimationOutputPin("Pose", AnimationPinType::Pose),
};

constexpr AnimationNodePin RemoveCurvesPins[] = {
    AnimationInputPin("Source", AnimationPinType::Pose),
    AnimationInputPin("Enabled", AnimationPinType::Bool, AnimationValueSlot::FromBool(true)),
    AnimationOutputPin("Pose", AnimationPinType::Pose),
};

struct ModifyCurvesSettings {
    AnimationCurveModifyMode mode = AnimationCurveModifyMode::Blend;
    Span<const Name> curves;
    int32 maxLod = EveryLod;
};

struct RemoveCurvesSettings {
    bool keepOnly = false;
    Span<const Name> curves;
    int32 maxLod = EveryLod;
};

Result<void> ReadModifyCurves(AnimationSettingsReader& reader, ModifyCurvesSettings& out) noexcept {
    AnimationPropertyFields fields(reader.Properties());
    fields.Enum("mode", AnimationCurveModifyModeCount, out.mode);
    ReadMaxLod(fields, out.maxLod);
    if (auto read = fields.Finish(); !read) {
        return read;
    }

    return ReadUniqueNames(reader, "curves", MaxModifiedCurves, out.curves);
}

Result<void> ReadRemoveCurves(AnimationSettingsReader& reader, RemoveCurvesSettings& out) noexcept {
    AnimationPropertyFields fields(reader.Properties());
    fields.Bool("keepOnly", out.keepOnly);
    ReadMaxLod(fields, out.maxLod);
    if (auto read = fields.Finish(); !read) {
        return read;
    }

    return ReadUniqueNames(reader, "curves", MaxRemovedCurves, out.curves);
}

Result<void> DescribeModifyCurves(nodegraph::NodePropertyReader& properties,
                                  AnimationNodePinList& pins) noexcept {
    // 핀을 적는 동안만 쓰는 자리다.
    SystemAllocator scratch;
    Array<StringView> texts(scratch);
    if (auto read = ReadNameTexts(properties, "curves", MaxModifiedCurves, texts); !read) {
        return read;
    }

    for (uint32 index = 0; index < texts.Size(); ++index) {
        AnimationNodePin value = AnimationInputPin(CurveValueKeys[index], AnimationPinType::Float);
        // 아직 적지 않은 이름은 번호로 보인다.
        value.displayName = texts[index].IsEmpty() ? CurveValueNames[index] : texts[index];
        if (auto added = pins.Add(value); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 방법마다의 식이다(UE FAnimNode_ModifyCurve::ProcessCurveOperation).
float ModifyCurve(AnimationCurveModifyMode mode, float current, float value) noexcept {
    // 값이 1에 가까울 때 나눗셈이 커지지 않게 하는 폭이다.
    constexpr float MinRemapWidth = 0.01f;
    switch (mode) {
    case AnimationCurveModifyMode::Add:
        return current + value;
    case AnimationCurveModifyMode::Scale:
        return current * value;
    case AnimationCurveModifyMode::Blend:
        return value;
    case AnimationCurveModifyMode::Remap:
        return math::Min(math::Max(current - value, 0.0f) / math::Max(1.0f - value, MinRemapWidth),
                         1.0f);
    }

    return current;
}

class ModifyCurvesNode {
public:
    using Settings = ModifyCurvesSettings;

    explicit ModifyCurvesNode(Allocator& allocator) noexcept : values_(allocator) {
    }

    Result<void> Create(const AnimationGraphBinding&, const Settings& settings) noexcept {
        return values_.TryResize(settings.curves.Size());
    }

    void Reset() noexcept {
        alpha_ = 0.0f;
    }

    Result<void> Update(AnimationUpdateContext& context, const Settings& settings) noexcept {
        context.UpdatePose(0, 1.0f);
        alpha_ = IsPastMaxLod(context, settings.maxLod)
                     ? 0.0f
                     : math::Clamp(context.Value(AlphaInput).AsFloat(), 0.0f, 1.0f);
        for (uint32 index = 0; index < values_.Size(); ++index) {
            values_[index] = context.Value(FirstCurveInput + index).AsFloat();
        }

        return Result<void>::Success();
    }

    Result<void> Evaluate(AnimationEvaluateContext& context, const Settings& settings) noexcept {
        auto output = context.TakeInput(0);
        if (!output) {
            return Result<void>::Failure(output.Error());
        }

        if (alpha_ <= ZeroAnimationBlendWeight || !context.Options().evaluatesCurves) {
            return Result<void>::Success();
        }

        CurveSet& curves = output.Value()->Channels().curves;
        for (uint32 index = 0; index < values_.Size(); ++index) {
            const Name name = settings.curves[index];
            const float current = curves.Get(name);
            const float modified =
                math::Lerp(current, ModifyCurve(settings.mode, current, values_[index]), alpha_);
            if (!math::IsFinite(modified)) {
                // 넘친 값은 쓰지 않는다. 커브는 지금 값 그대로다.
                context.ReportInvalid();
                continue;
            }

            if (auto set = curves.TrySet(name, modified); !set) {
                return set;
            }
        }

        return Result<void>::Success();
    }

private:
    // 마지막 갱신의 핀 값이다.
    Array<float> values_;
    float alpha_ = 0.0f;
};

class RemoveCurvesNode {
public:
    using Settings = RemoveCurvesSettings;

    explicit RemoveCurvesNode(Allocator&) noexcept {
    }

    void Reset() noexcept {
        enabled_ = false;
    }

    Result<void> Update(AnimationUpdateContext& context, const Settings& settings) noexcept {
        context.UpdatePose(0, 1.0f);
        enabled_ = !IsPastMaxLod(context, settings.maxLod) && context.Value(0).AsBool();
        return Result<void>::Success();
    }

    Result<void> Evaluate(AnimationEvaluateContext& context, const Settings& settings) noexcept {
        auto output = context.TakeInput(0);
        if (!output) {
            return Result<void>::Failure(output.Error());
        }

        if (!enabled_) {
            return Result<void>::Success();
        }

        CurveSet& curves = output.Value()->Channels().curves;
        if (!settings.keepOnly) {
            for (const Name name : settings.curves) {
                curves.Remove(name);
            }

            return Result<void>::Success();
        }

        for (uint32 index = curves.Size(); index > 0; --index) {
            const Name name = curves.Values()[index - 1].name;
            if (!IsListed(settings, name)) {
                curves.Remove(name);
            }
        }

        return Result<void>::Success();
    }

private:
    static bool IsListed(const Settings& settings, Name name) noexcept {
        for (const Name listed : settings.curves) {
            if (listed == name) {
                return true;
            }
        }

        return false;
    }

    bool enabled_ = false;
};

constexpr AnimationNodeType CurveTable[] = {
    WithDescribedPins(WithSettings<ModifyCurvesSettings, &ReadModifyCurves>(
                          PoseNode<ModifyCurvesNode>(AnimationModifyCurvesNodeKey, "Modify Curves",
                                                     PoseCurveCategory, ModifyCurvesPins,
                                                     AnimationPoseRule::SameAsInputs,
                                                     "Changes animation curves of a pose."),
                          &GeneratedType<AnimationModifyCurvesProperties>::Schema),
                      &DescribeModifyCurves),
    WithSettings<RemoveCurvesSettings, &ReadRemoveCurves>(
        PoseNode<RemoveCurvesNode>(AnimationRemoveCurvesNodeKey, "Remove Curves", PoseCurveCategory,
                                   RemoveCurvesPins, AnimationPoseRule::SameAsInputs,
                                   "Removes animation curves from a pose, or keeps only some."),
        &GeneratedType<AnimationRemoveCurvesProperties>::Schema),
};

} // namespace

Span<const AnimationNodeType> CurveNodes() noexcept {
    return CurveTable;
}

} // namespace rocks::animation_nodes
