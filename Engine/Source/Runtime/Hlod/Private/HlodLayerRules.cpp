#include <Core/Math/MathUtility.h>
#include <Hlod/HlodLayerAsset.h>
#include <Hlod/HlodLayerRules.h>

namespace rocks {

namespace {

// 아래 범위는 각 필드의 Min·Max와 같다. 편집기 밖(스크립트, 소스 관리의 병합)에서 온 값도 막는다.
constexpr float MinPixelError = 0.01f;
constexpr int32 MaxTextureSize = 8192;

// NaN은 모든 비교가 거짓이므로 범위 밖이다.
bool InRange(float value, float low, float high) noexcept {
    return value >= low && value <= high;
}

bool InRange(int32 value, int32 low, int32 high) noexcept {
    return value >= low && value <= high;
}

bool IsAtLeast(float value, float low) noexcept {
    return math::IsFinite(value) && value >= low;
}

bool AreValuesValid(const HlodInstancesSettings& settings) noexcept {
    return IsAtLeast(settings.filterValue, 0.0f);
}

bool AreValuesValid(const HlodMergeSettings& settings) noexcept {
    return settings.specificLod >= 0 && IsAtLeast(settings.pixelError, MinPixelError);
}

bool AreValuesValid(const HlodSimplifySettings& settings) noexcept {
    return settings.specificLod >= 0 && IsAtLeast(settings.pixelError, MinPixelError) &&
           settings.maxTriangles >= 0 && IsAtLeast(settings.weldDistance, 0.0f);
}

bool AreValuesValid(const HlodWrapSettings& settings) noexcept {
    return settings.specificLod >= 0 && IsAtLeast(settings.pixelError, MinPixelError) &&
           IsAtLeast(settings.accuracy, 0.0f) && InRange(settings.maxVoxels, 16, 2048) &&
           InRange(settings.thickenRatio, 0.1f, 10.0f) &&
           InRange(settings.tinyPartRatio, 0.0f, 1.0f) &&
           InRange(settings.windingThreshold, 0.01f, 0.99f) &&
           IsAtLeast(settings.gapDistance, 0.01f) && settings.maxTriangles >= 0 &&
           InRange(settings.hardNormalAngle, 0.0f, 180.0f);
}

bool AreValuesValid(const HlodMaterialSettings& settings) noexcept {
    return InRange(settings.texelsPerPixel, 0.01f, 16.0f) &&
           InRange(settings.fixedSize, 1, MaxTextureSize) &&
           IsAtLeast(settings.texelsPerMeter, 0.01f) &&
           InRange(settings.minSize, 1, MaxTextureSize) &&
           InRange(settings.maxSize, settings.minSize, MaxTextureSize) &&
           InRange(settings.gutter, 1, 64) && InRange(settings.samples, 1, 64) &&
           InRange(settings.metallic, 0.0f, 1.0f) && InRange(settings.roughness, 0.0f, 1.0f) &&
           InRange(settings.specular, 0.0f, 1.0f);
}

HlodLayerProblem CheckReplacements(Span<const HlodMaterialReplacement> replacements) noexcept {
    for (usize index = 0; index < replacements.Size(); ++index) {
        const HlodMaterialReplacement& entry = replacements[index];
        if (entry.source.IsNull() || entry.replacement.IsNull()) {
            return HlodLayerProblem::EmptyReplacement;
        }

        for (usize other = 0; other < index; ++other) {
            if (replacements[other].source == entry.source) {
                return HlodLayerProblem::RepeatedReplacement;
            }
        }
    }

    return HlodLayerProblem::None;
}

} // namespace

HlodLayerMaterials HlodLayerMaterialsOf(const HlodLayerAsset& layer) noexcept {
    switch (layer.kind) {
    case HlodLayerKind::Instances:
        return HlodLayerMaterials::Source;
    case HlodLayerKind::Merge:
        return layer.merge.bakeMaterials ? HlodLayerMaterials::Baked : HlodLayerMaterials::Source;
    case HlodLayerKind::Simplify:
    case HlodLayerKind::Wrap:
        return HlodLayerMaterials::Baked;
    case HlodLayerKind::Custom:
        return HlodLayerMaterials::Unknown;
    }

    return HlodLayerMaterials::Unknown;
}

HlodLayerProblem CheckHlodLayer(const HlodLayerAsset& layer) noexcept {
    if (!AreValuesValid(layer.instances) || !AreValuesValid(layer.merge) ||
        !AreValuesValid(layer.simplify) || !AreValuesValid(layer.wrap) ||
        !AreValuesValid(layer.material)) {
        return HlodLayerProblem::ValueOutOfRange;
    }

    if (layer.kind == HlodLayerKind::Custom && layer.customBuilder.IsNone()) {
        return HlodLayerProblem::MissingCustomBuilder;
    }

    if (layer.simplify.lockBorders && layer.simplify.maxTriangles > 0) {
        return HlodLayerProblem::LockedBordersWithTriangleLimit;
    }

    return CheckReplacements(layer.material.replacements.View());
}

HlodLayerProblem CheckHlodLayerChain(Span<const HlodLayerLink> chain) noexcept {
    for (usize index = 1; index < chain.Size(); ++index) {
        for (usize other = 0; other < index; ++other) {
            if (chain[other].layer == chain[index].layer) {
                return HlodLayerProblem::ParentCycle;
            }
        }
    }

    if (chain.Size() > MaxHlodStages) {
        return HlodLayerProblem::TooManyStages;
    }

    for (usize index = 1; index < chain.Size(); ++index) {
        if (chain[index - 1].materials == HlodLayerMaterials::Baked &&
            chain[index].materials == HlodLayerMaterials::Source) {
            return HlodLayerProblem::ParentKeepsSourceMaterials;
        }
    }

    return HlodLayerProblem::None;
}

StringView HlodLayerProblemText(HlodLayerProblem problem) noexcept {
    switch (problem) {
    case HlodLayerProblem::None:
        return "";
    case HlodLayerProblem::ValueOutOfRange:
        return "a setting is outside its range";
    case HlodLayerProblem::MissingCustomBuilder:
        return "a custom layer needs the name of its builder";
    case HlodLayerProblem::LockedBordersWithTriangleLimit:
        return "Lock Borders cannot be used with a triangle limit";
    case HlodLayerProblem::EmptyReplacement:
        return "a material replacement has an empty side";
    case HlodLayerProblem::RepeatedReplacement:
        return "a material is replaced more than once";
    case HlodLayerProblem::ParentCycle:
        return "the parent layers form a cycle";
    case HlodLayerProblem::TooManyStages:
        return "there are more than 8 stages of parent layers";
    case HlodLayerProblem::ParentKeepsSourceMaterials:
        return "a layer that bakes materials cannot have a parent that keeps source materials";
    }

    return "";
}

} // namespace rocks
