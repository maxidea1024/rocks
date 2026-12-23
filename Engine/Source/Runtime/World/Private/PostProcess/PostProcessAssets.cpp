#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <World/ComponentValueChecks.h>
#include <World/PostProcess/PostProcessAssets.h>

// 후처리 에셋 값의 복사와 검사다(Docs/Design/Renderer 51.9.3절).
namespace rocks {

namespace {

using PostProcessAssetMember = SoftObjectRef<Object> PostProcessAssets::*;

constexpr PostProcessAssetMember PostProcessAssetMembers[] = {
    &PostProcessAssets::colorGradingLut,
    &PostProcessAssets::bloomConvolutionTexture,
    &PostProcessAssets::bloomDirtMask,
    &PostProcessAssets::autoExposureMeterMask,
    &PostProcessAssets::autoExposureBiasCurve,
    &PostProcessAssets::localExposureHighlightContrastCurve,
    &PostProcessAssets::localExposureShadowContrastCurve,
    &PostProcessAssets::lensFlareBokehShape,
    &PostProcessAssets::vignetteTexture,
    &PostProcessAssets::filmGrainTexture,
    &PostProcessAssets::ambientCubemap};

} // namespace

Result<void> PostProcessAssets::TryCopyFrom(const PostProcessAssets& other) noexcept {
    if (this == &other) {
        return Result<void>::Success();
    }

    // 경로 복사가 실패할 수 있어 사본을 다 만든 뒤 바꾼다.
    PostProcessAssets copy(colorGradingLut.objectPath.GetAllocator());
    for (PostProcessAssetMember member : PostProcessAssetMembers) {
        if (auto assigned = (copy.*member).TryAssign(other.*member); !assigned) {
            return assigned;
        }
    }

    if (auto reserved = copy.weightedBlendables.TryReserve(other.weightedBlendables.Size());
        !reserved) {
        return reserved;
    }

    for (const WeightedBlendable& from : other.weightedBlendables) {
        WeightedBlendable blendable(copy.weightedBlendables.GetAllocator());
        blendable.weight = from.weight;
        if (auto assigned = blendable.material.TryAssign(from.material); !assigned) {
            return assigned;
        }

        if (auto pushed = copy.weightedBlendables.TryPushBack(Move(blendable)); !pushed) {
            return Result<void>::Failure(pushed.Error());
        }
    }

    copy.overrideColorGradingLut = other.overrideColorGradingLut;
    copy.overrideColorGradingIntensity = other.overrideColorGradingIntensity;
    copy.colorGradingIntensity = other.colorGradingIntensity;
    copy.overrideBloomConvolutionTexture = other.overrideBloomConvolutionTexture;
    copy.overrideBloomDirtMask = other.overrideBloomDirtMask;
    copy.overrideAutoExposureMeterMask = other.overrideAutoExposureMeterMask;
    copy.overrideAutoExposureBiasCurve = other.overrideAutoExposureBiasCurve;
    copy.overrideLocalExposureHighlightContrastCurve =
        other.overrideLocalExposureHighlightContrastCurve;
    copy.overrideLocalExposureShadowContrastCurve = other.overrideLocalExposureShadowContrastCurve;
    copy.overrideLensFlareBokehShape = other.overrideLensFlareBokehShape;
    copy.overrideVignetteTexture = other.overrideVignetteTexture;
    copy.overrideFilmGrainTexture = other.overrideFilmGrainTexture;
    copy.overrideAmbientCubemapTint = other.overrideAmbientCubemapTint;
    copy.ambientCubemapTint = other.ambientCubemapTint;
    copy.overrideAmbientCubemapIntensity = other.overrideAmbientCubemapIntensity;
    copy.ambientCubemapIntensity = other.ambientCubemapIntensity;
    *this = Move(copy);
    return Result<void>::Success();
}

bool PostProcessAssets::IsValid() const noexcept {
    for (PostProcessAssetMember member : PostProcessAssetMembers) {
        if (!(this->*member).Validate()) {
            return false;
        }
    }

    for (const WeightedBlendable& blendable : weightedBlendables) {
        if (!component_checks::InRange(blendable.weight, 0.0f, 1.0f) ||
            !blendable.material.Validate()) {
            return false;
        }
    }

    return component_checks::InRange(colorGradingIntensity, 0.0f, 1.0f) &&
           component_checks::NonNegative(ambientCubemapIntensity) && ambientCubemapTint.IsFinite();
}

bool PostProcessAssets::ClampValues() noexcept {
    bool changed = false;
    const auto move = [&changed](float& value, float settled) noexcept {
        changed = changed || value != settled;
        value = settled;
    };
    move(colorGradingIntensity, math::Clamp(colorGradingIntensity, 0.0f, 1.0f));
    move(ambientCubemapIntensity, math::Max(ambientCubemapIntensity, 0.0f));
    for (WeightedBlendable& blendable : weightedBlendables) {
        move(blendable.weight, math::Clamp(blendable.weight, 0.0f, 1.0f));
    }

    return changed;
}

} // namespace rocks
