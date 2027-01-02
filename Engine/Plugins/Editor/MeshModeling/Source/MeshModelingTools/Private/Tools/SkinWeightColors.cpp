#include "SkinWeightColors.h"

#include <Core/Math/MathUtility.h>
#include <CurveAssets/ColorCurveSource.generated.h>
#include <MeshModelingTools/Tools/EditSkinWeightsToolSettings.generated.h>
#include <MeshModelingTools/Tools/EditSkinWeightsToolSettings.h>
#include <MeshOperations/EditedBoneWeights.h>

namespace rocks::editor {

namespace skin_weight_colors_file {

// 본마다 색상을 황금비만큼 돌린다(UE SkeletalDebugRendering::GetSemiRandomColorForBone).
constexpr double BoneHueStep = 1.618034 * 90.0;
constexpr double FullTurn = 360.0;
constexpr float BoneSaturation = 0.75f;
constexpr float CurrentBoneValue = 1.0f;
constexpr float OtherBoneValue = 0.6f;

LinearColor BoneColor(uint32 bone, bool isCurrent) noexcept {
    const double hue = math::Fmod(static_cast<double>(bone) * BoneHueStep, FullTurn);
    return LinearColor(static_cast<float>(hue), BoneSaturation,
                       isCurrent ? CurrentBoneValue : OtherBoneValue)
        .HSVToLinearRGB();
}

} // namespace skin_weight_colors_file

using namespace skin_weight_colors_file;

SkinWeightColors::SkinWeightColors(Allocator& allocator) noexcept : ramp_(allocator) {
}

Result<bool> SkinWeightColors::Update(const EditSkinWeightsToolSettings& settings,
                                      const Optional<uint32>& bone) noexcept {
    const TangentCurve* const from[] = {&settings.colorRamp.r, &settings.colorRamp.g,
                                        &settings.colorRamp.b};
    TangentCurve* const to[] = {&ramp_.r, &ramp_.g, &ramp_.b};
    bool isNewRamp = false;
    for (usize index = 0; index < 3; ++index) {
        if (to[index]->IsIdenticalTo(*from[index])) {
            continue;
        }

        if (auto copied = to[index]->TryCopyFrom(*from[index]); !copied) {
            return Result<bool>::Failure(copied.Error());
        }

        isNewRamp = true;
    }

    const bool isNewBone = bone.HasValue() != bone_.HasValue() || (bone && *bone != *bone_);
    const bool isNewMode = !isStarted_ || settings.colorMode != mode_;
    isStarted_ = true;
    mode_ = settings.colorMode;
    bone_ = bone;
    // 머티리얼 그대로면 본도 띠도 보이지 않는다.
    const bool shows = isNewMode || (AreShown() && isNewBone) ||
                       (mode_ == EditSkinWeightsColor::Ramp && isNewRamp);
    return Result<bool>::Success(shows);
}

LinearColor SkinWeightColors::ColorOf(const EditedBoneWeights& weights) const noexcept {
    LinearColor color(0.0f, 0.0f, 0.0f);
    if (mode_ == EditSkinWeightsColor::BoneColors) {
        for (const EditedBoneWeight& item : weights.Items()) {
            const LinearColor bone = BoneColor(item.bone, bone_ && *bone_ == item.bone);
            color.r += bone.r * item.weight;
            color.g += bone.g * item.weight;
            color.b += bone.b * item.weight;
        }

        return color;
    }

    if (!bone_) {
        return color;
    }

    const float weight = weights.WeightOf(*bone_);
    if (mode_ == EditSkinWeightsColor::Ramp) {
        color = ramp_.EvaluateInline(weight);
        color.a = 1.0f;
        return color;
    }

    return LinearColor(weight, weight, weight);
}

} // namespace rocks::editor
