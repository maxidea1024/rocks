#include <RenderData/PostCurve.h>

#include <Core/Optional.h>
#include <Curves/TangentCurve.h>

namespace rocks::render {

Result<PostCurve> MakePostCurve(const TangentCurve& curve) noexcept {
    const Span<const TangentCurveKey> keys = curve.Keys();
    if (keys.Size() > PostCurveMaxKeys) {
        return Result<PostCurve>::Failure(ErrorCode::CapacityExceeded);
    }

    PostCurve out;
    out.present = true;
    out.hasDefaultValue = curve.defaultValue.HasValue();
    out.defaultValue = out.hasDefaultValue ? curve.defaultValue.Value() : 0.0f;
    out.preExtrapolation = curve.preExtrapolation;
    out.postExtrapolation = curve.postExtrapolation;
    out.keyCount = static_cast<uint32>(keys.Size());
    for (usize index = 0; index < keys.Size(); ++index) {
        out.keys[index] = keys[index];
    }

    return Result<PostCurve>::Success(out);
}

float EvaluatePostCurve(const PostCurve& curve, float time, float fallback) noexcept {
    if (!curve.present) {
        return fallback;
    }

    const Optional<float> defaultValue =
        curve.hasDefaultValue ? Optional<float>(curve.defaultValue) : Optional<float>();
    return EvaluateTangentCurveKeys(defaultValue, curve.preExtrapolation, curve.postExtrapolation,
                                    curve.Keys(), time, fallback);
}

} // namespace rocks::render
