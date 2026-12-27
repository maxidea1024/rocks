#include <AnimationGraph/AnimationUpdateContext.h>
#include <AnimationGraph/Nodes/AnimationNodeWeight.h>
#include <AnimationGraph/Nodes/AnimationPropertyFields.h>
#include <AnimationGraph/Nodes/AnimationWeightInput.generated.h>
#include <Core/Math/InterpTo.h>
#include <Core/Math/MathUtility.h>
#include <Meta/GeneratedType.h>

namespace rocks::animation_nodes {

namespace animation_node_weight {

// 들어오는 범위의 폭이 이보다 작으면 폭이 없는 것으로 본다(UE UE_SMALL_NUMBER).
inline constexpr double RangeTolerance = 1.0e-8;

Result<nodegraph::NodePropertyReader>
OpenWeight(nodegraph::NodePropertyReader& properties) noexcept {
    return properties.OpenStruct("weight", GeneratedType<AnimationWeightInput>::Schema());
}

// 폭이 없으면 최대 이상에서 1, 아니면 0이다(UE FMath::GetRangePct). 범위 밖에서 자르지 않는다.
double MapRange(const AnimationWeightInput& input, double value) noexcept {
    const double inMin = input.inMin;
    const double inMax = input.inMax;
    const double outMin = input.outMin;
    const double outMax = input.outMax;
    const double width = inMax - inMin;
    const double ratio =
        math::Abs(width) <= RangeTolerance ? (value >= inMax ? 1.0 : 0.0) : (value - inMin) / width;
    return outMin + ratio * (outMax - outMin);
}

} // namespace animation_node_weight

Result<void> ReadWeight(AnimationSettingsReader& reader, WeightSettings& out) noexcept {
    auto opened = animation_node_weight::OpenWeight(reader.Properties());
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    AnimationWeightInput& input = out.input;
    AnimationPropertyFields fields(opened.Value());
    fields.Enum("source", AnimationWeightSourceCount, input.source);
    fields.Bool("mapRange", input.mapRange);
    fields.Float("inMin", input.inMin);
    fields.Float("inMax", input.inMax);
    fields.Float("outMin", input.outMin);
    fields.Float("outMax", input.outMax);
    fields.Float("scale", input.scale);
    fields.Float("bias", input.bias);
    fields.Bool("clamp", input.clamp);
    fields.Float("clampMin", input.clampMin);
    fields.Float("clampMax", input.clampMax);
    fields.Bool("smooth", input.smooth);
    fields.Float("increaseSpeed", input.increaseSpeed);
    fields.Float("decreaseSpeed", input.decreaseSpeed);
    fields.Float("blendInDuration", input.blendInDuration);
    fields.Float("blendOutDuration", input.blendOutDuration);
    if (auto read = fields.Finish(); !read) {
        return read;
    }

    AnimationSettingsReader nested = reader.Nested(opened.Value());
    if (input.source == AnimationWeightSource::Bool) {
        return ReadEasing(nested, out.easing);
    }

    if (input.source == AnimationWeightSource::Curve) {
        auto name = nested.ReadName("curveName");
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (name.Value().IsNone()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        input.curveName = name.Value();
    }

    return Result<void>::Success();
}

Result<void> DescribeWeightPin(nodegraph::NodePropertyReader& properties, float defaultWeight,
                               AnimationNodePinList& pins) noexcept {
    auto opened = animation_node_weight::OpenWeight(properties);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    AnimationWeightInput input;
    AnimationPropertyFields fields(opened.Value());
    fields.Enum("source", AnimationWeightSourceCount, input.source);
    if (auto read = fields.Finish(); !read) {
        return read;
    }

    switch (input.source) {
    case AnimationWeightSource::Float:
        return pins.Add(AnimationInputPin("Weight", AnimationPinType::Float,
                                          AnimationValueSlot::FromFloat(defaultWeight)));
    case AnimationWeightSource::Bool:
        return pins.Add(AnimationInputPin("Enabled", AnimationPinType::Bool,
                                          AnimationValueSlot::FromBool(defaultWeight > 0.0f)));
    case AnimationWeightSource::Curve:
        break;
    }

    return Result<void>::Success();
}

Result<void> CollectWeightReference(nodegraph::NodePropertyReader& properties,
                                    AnimationReferenceSink& references) noexcept {
    auto opened = animation_node_weight::OpenWeight(properties);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    AnimationWeightInput input;
    AnimationPropertyFields fields(opened.Value());
    fields.Enum("source", AnimationWeightSourceCount, input.source);
    if (auto read = fields.Finish(); !read || input.source != AnimationWeightSource::Bool) {
        return read;
    }

    return CollectEasingReference(opened.Value(), references);
}

float NodeWeight::Update(AnimationUpdateContext& context, const WeightSettings& settings) noexcept {
    const AnimationWeightInput& input = settings.input;
    switch (input.source) {
    case AnimationWeightSource::Float:
        value_ = FollowValue(context, input, context.Value(0).AsFloat());
        break;
    case AnimationWeightSource::Bool:
        value_ = BlendSwitch(context, settings, context.Value(0).AsBool());
        break;
    case AnimationWeightSource::Curve:
        value_ = FollowValue(context, input, context.PoseCurve(input.curveName));
        break;
    }

    started_ = true;
    return math::Clamp(value_, 0.0f, 1.0f);
}

// 순서는 UE FInputScaleBiasClampState::ApplyTo와 같다.
float NodeWeight::FollowValue(AnimationUpdateContext& context, const AnimationWeightInput& input,
                              float value) noexcept {
    double target = value;
    if (input.mapRange) {
        target = animation_node_weight::MapRange(input, target);
    }

    target = target * input.scale + input.bias;
    if (input.clamp) {
        target = math::Clamp(target, static_cast<double>(input.clampMin),
                             static_cast<double>(input.clampMax));
    }

    if (input.smooth && started_) {
        const double current = value_;
        const float speed = target >= current ? input.increaseSpeed : input.decreaseSpeed;
        target =
            math::FInterpTo(current, target, context.DeltaSeconds(), static_cast<double>(speed));
    }

    const float result = static_cast<float>(target);
    if (!math::IsFinite(result)) {
        context.ReportInvalid();
        return 0.0f;
    }

    return result;
}

// 바뀔 때 지금 값에서 새 목표까지 정한 시간을 처음부터 다시 센다(UE FInputAlphaBoolBlend::ApplyTo).
float NodeWeight::BlendSwitch(AnimationUpdateContext& context, const WeightSettings& settings,
                              bool enabled) noexcept {
    const float target = enabled ? 1.0f : 0.0f;
    if (!started_) {
        enabled_ = enabled;
        return target;
    }

    if (enabled != enabled_) {
        enabled_ = enabled;
        from_ = value_;
        elapsed_ = 0.0;
        duration_ = enabled ? settings.input.blendInDuration : settings.input.blendOutDuration;
    }

    elapsed_ += context.DeltaSeconds();
    if (elapsed_ >= duration_) {
        return target;
    }

    const float alpha = static_cast<float>(elapsed_ / duration_);
    return math::Lerp(from_, target, Ease(context.Binding(), settings.easing, alpha));
}

} // namespace rocks::animation_nodes
