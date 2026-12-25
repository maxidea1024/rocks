#include "AnimationNodeEasing.h"
#include "AnimationPropertyFields.h"

#include <AnimationGraph/AnimationGraphBinding.h>
#include <AnimationRuntime/Composition/AnimationCompositionWeight.h>
#include <Core/Diagnostics/Log.h>

namespace rocks::animation_nodes {

inline constexpr LogCategory LogAnimationNodeEasing{"AnimationGraph"};

Result<void> ReadEasing(AnimationSettingsReader& reader, EasingSettings& out) noexcept {
    AnimationPropertyFields fields(reader.Properties());
    fields.Enum("easing", BlendEasingCount, out.easing);
    if (auto read = fields.Finish(); !read || out.easing != BlendEasing::Custom) {
        return read;
    }

    auto curve = reader.ReadReference("customCurve", AnimationReferenceKind::Curve);
    if (!curve) {
        return Result<void>::Failure(curve.Error());
    }

    out.curve = curve.Value();
    return Result<void>::Success();
}

Result<void> CollectEasingReference(nodegraph::NodePropertyReader& properties,
                                    AnimationReferenceSink& references) noexcept {
    EasingSettings settings;
    AnimationPropertyFields fields(properties);
    fields.Enum("easing", BlendEasingCount, settings.easing);
    if (auto read = fields.Finish(); !read || settings.easing != BlendEasing::Custom) {
        return read;
    }

    auto curve = properties.ReadGuid("customCurve", Guid{});
    return curve ? references.Add(AnimationReferenceKind::Curve, curve.Value())
                 : Result<void>::Failure(curve.Error());
}

Result<void> CheckEasing(const AnimationGraphBinding& binding,
                         const EasingSettings& settings) noexcept {
    if (settings.easing != BlendEasing::Custom ||
        binding.Data().curves[settings.curve].KeyCount() > 0) {
        return Result<void>::Success();
    }

    Log::Error(LogAnimationNodeEasing,
               "A custom blend curve used by an animation graph has no keys (curve {Index})",
               settings.curve);
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

float Ease(const AnimationGraphBinding& binding, const EasingSettings& settings,
           float alpha) noexcept {
    const TangentCurve* curve =
        settings.easing == BlendEasing::Custom ? &binding.Data().curves[settings.curve] : nullptr;
    return EvaluateBlendEasing(settings.easing, alpha, curve);
}

} // namespace rocks::animation_nodes
