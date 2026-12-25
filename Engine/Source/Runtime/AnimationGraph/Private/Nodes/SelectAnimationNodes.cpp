#include "AnimationIndexedPins.h"
#include "AnimationNodeEasing.h"
#include "AnimationPoseMixer.h"
#include "AnimationPoseNodeTable.h"
#include "AnimationPropertyFields.h"
#include "BuiltInAnimationNodes.h"

#include <AnimationGraph/AnimationEvaluateContext.h>
#include <AnimationGraph/AnimationInertialRequest.h>
#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationNodePinList.h>
#include <AnimationGraph/AnimationUpdateContext.h>
#include <AnimationGraph/Nodes/AnimationSelectBlend.generated.h>
#include <AnimationGraph/Nodes/AnimationSelectBlend.h>
#include <AnimationGraph/Nodes/AnimationSelectByBoolProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSelectByBoolProperties.h>
#include <AnimationGraph/Nodes/AnimationSelectByIntProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSelectByIntProperties.h>
#include <AnimationGraph/Nodes/AnimationSelectByNameProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSelectByNameProperties.h>
#include <AnimationRuntime/Blend/AnimationBlendWeight.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Meta/GeneratedType.h>

// 고르기 노드 셋이다(Docs/Design/AnimationGraph 14.8절, UE FAnimNode_BlendListBase).
namespace rocks::animation_nodes {
namespace {

// 시간 핀의 기본값(초)이다.
constexpr AnimationValueSlot DefaultDuration = AnimationValueSlot::FromFloat(0.1f);

constexpr AnimationNodePin DurationPin(StringView key, StringView displayName) noexcept {
    AnimationNodePin pin = AnimationInputPin(key, AnimationPinType::Float, DefaultDuration);
    pin.displayName = displayName;
    return pin;
}

constexpr AnimationNodePin SelectByBoolPins[] = {
    AnimationInputPin("True", AnimationPinType::Pose),
    AnimationInputPin("False", AnimationPinType::Pose),
    AnimationInputPin("Condition", AnimationPinType::Bool),
    DurationPin("TrueDuration", "True Blend Duration"),
    DurationPin("FalseDuration", "False Blend Duration"),
    AnimationOutputPin("Pose", AnimationPinType::Pose),
};

constexpr AnimationNodePin SelectByIntPins[] = {
    AnimationInputPin("Index", AnimationPinType::Int),
    AnimationOutputPin("Pose", AnimationPinType::Pose),
};

constexpr AnimationNodePin SelectByNamePins[] = {
    AnimationInputPin("Default", AnimationPinType::Pose),
    AnimationInputPin("Value", AnimationPinType::Name),
    DurationPin("DefaultDuration", "Default Blend Duration"),
    AnimationOutputPin("Pose", AnimationPinType::Pose),
};

constexpr IndexedPinNames SelectPoseKeys("Pose");
constexpr IndexedPinNames SelectPoseNames("Pose ");
constexpr IndexedPinNames DurationKeys("Duration");
constexpr IndexedPinNames DurationNames("Duration ");

// 셋이 함께 쓰는 설정이다.
struct SelectSettings {
    uint32 inputCount = 2;
    EasingSettings easing;
    AnimationSelectTransition transition = AnimationSelectBlend().transition;
    AnimationSelectUpdateMode updateMode = AnimationSelectBlend().updateMode;
    // SelectByName만 쓴다. 입력 1부터의 이름이다.
    Span<const Name> names;
};

Result<nodegraph::NodePropertyReader>
OpenSelectBlend(nodegraph::NodePropertyReader& properties) noexcept {
    return properties.OpenStruct("blend", GeneratedType<AnimationSelectBlend>::Schema());
}

Result<void> ReadSelectBlend(AnimationSettingsReader& reader, SelectSettings& out) noexcept {
    auto opened = OpenSelectBlend(reader.Properties());
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    AnimationPropertyFields fields(opened.Value());
    fields.Enum("transition", AnimationSelectTransitionCount, out.transition);
    fields.Enum("updateMode", AnimationSelectUpdateModeCount, out.updateMode);
    if (auto read = fields.Finish(); !read) {
        return read;
    }

    AnimationSettingsReader nested = reader.Nested(opened.Value());
    return ReadEasing(nested, out.easing);
}

Result<void> CollectSelectReference(nodegraph::NodePropertyReader& properties,
                                    AnimationReferenceSink& references) noexcept {
    auto opened = OpenSelectBlend(properties);
    return opened ? CollectEasingReference(opened.Value(), references)
                  : Result<void>::Failure(opened.Error());
}

Result<void> ReadSelectCount(nodegraph::NodePropertyReader& properties, uint32& count) noexcept {
    count = AnimationSelectByIntProperties().inputCount;
    AnimationPropertyFields fields(properties);
    fields.Count("inputCount", 1, MaxIndexedPins, count);
    return fields.Finish();
}

Result<void> ReadSelectByInt(AnimationSettingsReader& reader, SelectSettings& out) noexcept {
    if (auto read = ReadSelectCount(reader.Properties(), out.inputCount); !read) {
        return read;
    }

    return ReadSelectBlend(reader, out);
}

// 이름의 원문을 texts에 읽는다. 상한을 넘으면 InvalidArgument다.
Result<void> ReadSelectNames(nodegraph::NodePropertyReader& properties,
                             Array<StringView>& texts) noexcept {
    if (auto read = properties.ReadTextArray("names", texts); !read) {
        return read;
    }

    return texts.Size() <= MaxIndexedPins ? Result<void>::Success()
                                          : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> ReadSelectByName(AnimationSettingsReader& reader, SelectSettings& out) noexcept {
    // 프로그램을 만드는 동안만 쓰는 자리라 프로그램의 할당기를 쓰지 않는다.
    SystemAllocator scratch;
    Array<StringView> texts(scratch);
    if (auto read = ReadSelectNames(reader.Properties(), texts); !read) {
        return read;
    }

    auto names = reader.NewArray<Name>(texts.Size());
    if (!names) {
        return Result<void>::Failure(names.Error());
    }

    for (usize index = 0; index < texts.Size(); ++index) {
        auto name = reader.InternName(texts[index]);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        // 비었거나 앞의 것과 같으면 고를 수 없는 입력이 생긴다.
        bool valid = !name.Value().IsNone();
        for (usize before = 0; before < index; ++before) {
            valid = valid && names.Value()[before] != name.Value();
        }

        if (!valid) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        names.Value()[index] = name.Value();
    }

    out.names = names.Value();
    out.inputCount = static_cast<uint32>(texts.Size()) + 1;
    return ReadSelectBlend(reader, out);
}

// 입력 index의 pose와 시간 핀을 더한다.
Result<void> AddSelectInput(uint32 index, StringView displayName,
                            AnimationNodePinList& pins) noexcept {
    AnimationNodePin pose = AnimationInputPin(SelectPoseKeys[index], AnimationPinType::Pose);
    pose.displayName = displayName;
    if (auto added = pins.Add(pose); !added) {
        return added;
    }

    return pins.Add(DurationPin(DurationKeys[index], DurationNames[index]));
}

Result<void> DescribeSelectByInt(nodegraph::NodePropertyReader& properties,
                                 AnimationNodePinList& pins) noexcept {
    uint32 count = 0;
    if (auto read = ReadSelectCount(properties, count); !read) {
        return read;
    }

    for (uint32 index = 0; index < count; ++index) {
        if (auto added = AddSelectInput(index, SelectPoseNames[index], pins); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> DescribeSelectByName(nodegraph::NodePropertyReader& properties,
                                  AnimationNodePinList& pins) noexcept {
    // 핀을 적는 동안만 쓰는 자리다.
    SystemAllocator scratch;
    Array<StringView> texts(scratch);
    if (auto read = ReadSelectNames(properties, texts); !read) {
        return read;
    }

    for (uint32 index = 0; index < texts.Size(); ++index) {
        // 아직 적지 않은 이름은 번호로 보인다.
        const StringView name = texts[index].IsEmpty() ? SelectPoseNames[index] : texts[index];
        if (auto added = AddSelectInput(index, name, pins); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 고른 입력으로 옮겨 가는 가중이다. 노드의 종류마다 고르는 방법만 다르다.
class SelectNode {
public:
    using Settings = SelectSettings;

    static bool MakesInertialRequests(const Settings& settings) noexcept {
        return settings.transition == AnimationSelectTransition::Inertial;
    }

    explicit SelectNode(Allocator& allocator) noexcept
        : from_(allocator), weights_(allocator), mixer_(allocator) {
    }

    Result<void> Create(const AnimationGraphBinding& binding, const Settings& settings) noexcept {
        if (auto checked = CheckEasing(binding, settings.easing); !checked) {
            return checked;
        }

        if (auto sized = from_.TryResize(settings.inputCount); !sized) {
            return sized;
        }

        if (auto sized = weights_.TryResize(settings.inputCount); !sized) {
            return sized;
        }

        return mixer_.Reserve(settings.inputCount);
    }

    void Reset() noexcept {
        for (uint32 index = 0; index < weights_.Size(); ++index) {
            from_[index] = 0.0f;
            weights_[index] = 0.0f;
        }

        hasSelected_ = false;
        selected_ = 0;
        elapsed_ = 0.0;
        duration_ = 0.0;
    }

    Result<void> Evaluate(AnimationEvaluateContext& context, const Settings&) noexcept {
        return mixer_.Mix(context, weights_.View());
    }

protected:
    // 입력 selected로 옮긴다. duration(초)은 가중이 0이던 입력으로 다 옮기는 데 걸리는 시간이다.
    // 오류: 할당 실패.
    Result<void> Select(AnimationUpdateContext& context, const Settings& settings, uint32 selected,
                        float duration) noexcept {
        if (!hasSelected_ || selected != selected_) {
            if (auto started = Start(context, settings, selected, math::Max(duration, 0.0f));
                !started) {
                return started;
            }
        }

        Advance(context, settings);
        for (uint32 index = 0; index < weights_.Size(); ++index) {
            AnimationPoseUpdate options;
            options.inactive = index != selected_;
            if (weights_[index] > ZeroAnimationBlendWeight) {
                context.UpdatePose(index, weights_[index], options);
            } else if (settings.updateMode == AnimationSelectUpdateMode::Always) {
                options.rootMotion = 0.0f;
                options.evaluate = false;
                context.UpdatePose(index, AlwaysUpdateWeight, options);
            }
        }

        return Result<void>::Success();
    }

private:
    Result<void> Start(AnimationUpdateContext& context, const Settings& settings, uint32 selected,
                       float duration) noexcept {
        const float weight = weights_[selected];
        const bool isInertial = settings.transition == AnimationSelectTransition::Inertial;
        // 요청하지 못했으면 다음 갱신이 다시 바꾸도록 상태보다 먼저 한다.
        if (isInertial && hasSelected_ && duration > 0.0f) {
            AnimationInertialRequest request;
            request.seconds = duration;
            if (auto asked = context.RequestInertialBlend(request); !asked) {
                return asked;
            }
        }

        if (settings.updateMode == AnimationSelectUpdateMode::ResetOnActivate &&
            weight <= ZeroAnimationBlendWeight) {
            context.ResetPose(selected);
        }

        for (uint32 index = 0; index < weights_.Size(); ++index) {
            from_[index] = weights_[index];
        }

        // 돌아가는 중에 되돌리면 남은 만큼만 걸린다.
        duration_ =
            hasSelected_ && !isInertial ? static_cast<double>(duration) * (1.0 - weight) : 0.0;
        elapsed_ = 0.0;
        selected_ = selected;
        hasSelected_ = true;
        return Result<void>::Success();
    }

    void Advance(const AnimationUpdateContext& context, const Settings& settings) noexcept {
        elapsed_ += context.DeltaSeconds();
        if (elapsed_ >= duration_) {
            for (uint32 index = 0; index < weights_.Size(); ++index) {
                weights_[index] = index == selected_ ? 1.0f : 0.0f;
            }

            return;
        }

        const float alpha =
            Ease(context.Binding(), settings.easing, static_cast<float>(elapsed_ / duration_));
        float sum = 0.0f;
        for (uint32 index = 0; index < weights_.Size(); ++index) {
            weights_[index] = math::Lerp(from_[index], index == selected_ ? 1.0f : 0.0f, alpha);
            sum += weights_[index];
        }

        // 시작한 가중의 합이 1이므로 반올림 오차만 남는다.
        for (float& weight : weights_) {
            weight /= sum;
        }
    }

    // 마지막으로 바뀐 순간의 가중이다.
    Array<float> from_;
    Array<float> weights_;
    PoseMixer mixer_;
    uint32 selected_ = 0;
    bool hasSelected_ = false;
    double elapsed_ = 0.0;
    double duration_ = 0.0;
};

class SelectByBoolNode : public SelectNode {
public:
    using SelectNode::SelectNode;

    Result<void> Update(AnimationUpdateContext& context, const Settings& settings) noexcept {
        const uint32 selected = context.Value(0).AsBool() ? 0 : 1;
        return Select(context, settings, selected, context.Value(1 + selected).AsFloat());
    }
};

class SelectByIntNode : public SelectNode {
public:
    using SelectNode::SelectNode;

    Result<void> Update(AnimationUpdateContext& context, const Settings& settings) noexcept {
        const int32 last = static_cast<int32>(settings.inputCount) - 1;
        const uint32 selected = static_cast<uint32>(math::Clamp(context.Value(0).AsInt(), 0, last));
        return Select(context, settings, selected, context.Value(1 + selected).AsFloat());
    }
};

class SelectByNameNode : public SelectNode {
public:
    using SelectNode::SelectNode;

    Result<void> Update(AnimationUpdateContext& context, const Settings& settings) noexcept {
        const AnimationValueSlot value = context.Value(0);
        uint32 selected = 0;
        for (uint32 index = 0; index < settings.names.Size(); ++index) {
            if (AnimationValueSlot::FromName(settings.names[index]) == value) {
                selected = index + 1;
                break;
            }
        }

        return Select(context, settings, selected, context.Value(1 + selected).AsFloat());
    }
};

constexpr AnimationNodeType SelectTable[] = {
    WithReferences(WithSettings<SelectSettings, &ReadSelectBlend>(
                       PoseNode<SelectByBoolNode>(AnimationSelectByBoolNodeKey,
                                                  "Select Pose (Boolean)", PoseBlendCategory,
                                                  SelectByBoolPins, AnimationPoseRule::SameAsInputs,
                                                  "Blends to one of two poses by a condition."),
                       &GeneratedType<AnimationSelectByBoolProperties>::Schema),
                   &CollectSelectReference),
    WithReferences(WithDescribedPins(
                       WithSettings<SelectSettings, &ReadSelectByInt>(
                           PoseNode<SelectByIntNode>(
                               AnimationSelectByIntNodeKey, "Select Pose (Integer)",
                               PoseBlendCategory, SelectByIntPins, AnimationPoseRule::SameAsInputs,
                               "Blends to a pose by its index."),
                           &GeneratedType<AnimationSelectByIntProperties>::Schema),
                       &DescribeSelectByInt),
                   &CollectSelectReference),
    WithReferences(WithDescribedPins(
                       WithSettings<SelectSettings, &ReadSelectByName>(
                           PoseNode<SelectByNameNode>(
                               AnimationSelectByNameNodeKey, "Select Pose (Name)",
                               PoseBlendCategory, SelectByNamePins, AnimationPoseRule::SameAsInputs,
                               "Blends to a pose by its name. Other names give the default."),
                           &GeneratedType<AnimationSelectByNameProperties>::Schema),
                       &DescribeSelectByName),
                   &CollectSelectReference),
};

} // namespace

Span<const AnimationNodeType> SelectNodes() noexcept {
    return SelectTable;
}

} // namespace rocks::animation_nodes
