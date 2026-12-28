// 텍스처 패치(Docs/Design/Terrain 15.5절 — UE LandscapeTexturePatch.cpp).
#include "TerrainTexturePatchEncoding.h"

#include <Core/Math/MathUtility.h>
#include <Terrain/Patches/TerrainTexturePatch.generated.h>
#include <Terrain/Patches/TerrainTexturePatch.h>
#include <World/ComponentValueChecks.h>

namespace rocks {

namespace {

bool IsUsablePatchAlpha(const TerrainPatchAlphaSettings& alpha) noexcept {
    return alpha.transform.IsFinite() && alpha.texture.Validate().IsOk();
}

bool IsUsableWeightPatch(const TerrainWeightPatch& patch) noexcept {
    return patch.transform.IsFinite() && patch.texture.Validate().IsOk() &&
           IsUsablePatchAlpha(patch.alpha);
}

// 데이터를 잃은 원소(프리팹)는 그대로 두고 다른 원소를 고치거나 지울 수 있다: 이미 가리키던
// 데이터는 없어도 받는다. 값과 alpha를 따로 본다.
bool KeepsWeightData(const Array<TerrainWeightPatch>& old, const Guid& data) noexcept {
    bool keeps = false;
    for (const TerrainWeightPatch& patch : old) {
        keeps = keeps || (patch.source == TerrainPatchSourceKind::Internal && patch.data == data);
    }

    return keeps && data != Guid{};
}

bool KeepsAlphaData(const Array<TerrainWeightPatch>& old, const Guid& data) noexcept {
    bool keeps = false;
    for (const TerrainWeightPatch& patch : old) {
        keeps = keeps || (patch.alpha.source == TerrainPatchAlphaSourceKind::Internal &&
                          patch.alpha.data == data);
    }

    return keeps && data != Guid{};
}

} // namespace

TerrainTexturePatch::TerrainTexturePatch(Allocator& allocator) noexcept
    : TerrainPatchComponent(allocator), heightTexture_(allocator), heightAlpha_(allocator),
      weightPatches_(allocator), weightAlpha_(allocator) {
}

Result<void> TerrainTexturePatch::SetUnscaledCoverage(const Vec2d& coverage) noexcept {
    if (!component_checks::NonNegative(coverage.x) || !component_checks::NonNegative(coverage.y)) {
        return component_checks::Invalid();
    }

    return AssignUnscaledCoverage(coverage);
}

Result<void> TerrainTexturePatch::SetBlendMode(TerrainPatchBlendMode mode) noexcept {
    return AssignBlendMode(mode);
}

Result<void> TerrainTexturePatch::SetFalloffMode(TerrainPatchFalloffMode mode) noexcept {
    return AssignFalloffMode(mode);
}

Result<void> TerrainTexturePatch::SetFalloff(float falloff) noexcept {
    return component_checks::NonNegative(falloff) ? AssignFalloff(falloff)
                                                  : component_checks::Invalid();
}

Result<void>
TerrainTexturePatch::SetHeightTexture(const SoftObjectRef<Texture2D>& texture) noexcept {
    if (auto valid = texture.Validate(); !valid) {
        return valid;
    }

    return AssignHeightTexture(texture);
}

Result<void> TerrainTexturePatch::SetHeightChannel(TerrainPatchTextureChannel channel) noexcept {
    return AssignHeightChannel(channel);
}

Result<void>
TerrainTexturePatch::SetHeightTransform(const TerrainPatchTextureTransform& transform) noexcept {
    return transform.IsFinite() ? AssignHeightTransform(transform) : component_checks::Invalid();
}

Result<void> TerrainTexturePatch::SetHeightAlpha(const TerrainPatchAlphaSettings& alpha) noexcept {
    return IsUsablePatchAlpha(alpha) && IsUsableData(alpha) ? AssignHeightAlpha(alpha)
                                                            : component_checks::Invalid();
}

Result<void> TerrainTexturePatch::SetHeightEncoding(TerrainPatchHeightEncoding encoding) noexcept {
    if (heightEncoding_ == encoding) {
        return Result<void>::Success();
    }

    const double oldZero = zeroInEncoding_;
    const double oldScale = worldSpaceScale_;
    double zero = oldZero;
    double scale = oldScale;
    (void)DefaultPatchEncodingValues(encoding, zero, scale);
    if (auto assigned = SetHeightEncodingValues(zero, scale); !assigned) {
        return assigned;
    }

    if (auto assigned = AssignHeightEncoding(encoding); !assigned) {
        (void)SetHeightEncodingValues(oldZero, oldScale);
        return assigned;
    }

    return Result<void>::Success();
}

Result<void> TerrainTexturePatch::SetHeightEncodingValues(double zeroInEncoding,
                                                          double worldSpaceScale) noexcept {
    if (!math::IsFinite(zeroInEncoding) || !math::IsFinite(worldSpaceScale)) {
        return component_checks::Invalid();
    }

    const double oldZero = zeroInEncoding_;
    if (auto assigned = AssignZeroInEncoding(zeroInEncoding); !assigned) {
        return assigned;
    }

    if (auto assigned = AssignWorldSpaceScale(worldSpaceScale); !assigned) {
        (void)AssignZeroInEncoding(oldZero);
        return assigned;
    }

    return Result<void>::Success();
}

Result<void> TerrainTexturePatch::SetZeroHeightMeaning(TerrainPatchZeroHeight meaning) noexcept {
    return AssignZeroHeightMeaning(meaning);
}

Result<void> TerrainTexturePatch::SetAppliesComponentZScale(bool applies) noexcept {
    return AssignAppliesComponentZScale(applies);
}

Result<void>
TerrainTexturePatch::SetWeightPatches(const Array<TerrainWeightPatch>& patches) noexcept {
    for (const TerrainWeightPatch& patch : patches) {
        const bool isUsable =
            (IsUsableData(patch) || KeepsWeightData(weightPatches_, patch.data)) &&
            (IsUsableData(patch.alpha) || KeepsAlphaData(weightPatches_, patch.alpha.data));
        if (!IsUsableWeightPatch(patch) || !isUsable) {
            return component_checks::Invalid();
        }
    }

    return AssignWeightPatches(patches);
}

Result<void> TerrainTexturePatch::SetWeightAlpha(const TerrainPatchAlphaSettings& alpha) noexcept {
    return IsUsablePatchAlpha(alpha) && IsUsableData(alpha) ? AssignWeightAlpha(alpha)
                                                            : component_checks::Invalid();
}

Result<void> TerrainTexturePatch::SetWeightBlendMode(TerrainPatchBlendMode mode) noexcept {
    return AssignWeightBlendMode(mode);
}

Result<void> TerrainTexturePatch::SetBasesResolutionOffTerrain(bool bases) noexcept {
    return AssignBasesResolutionOffTerrain(bases);
}

Result<void> TerrainTexturePatch::SetResolutionMultiplier(float multiplier) noexcept {
    return math::IsFinite(multiplier) ? AssignResolutionMultiplier(multiplier)
                                      : component_checks::Invalid();
}

Result<void> TerrainTexturePatch::SetInitSize(IntVec2 size) noexcept {
    if (size.x < 1 || size.y < 1) {
        return component_checks::Invalid();
    }

    const int32 oldX = initSizeX_;
    if (auto assigned = AssignInitSizeX(size.x); !assigned) {
        return assigned;
    }

    if (auto assigned = AssignInitSizeY(size.y); !assigned) {
        (void)AssignInitSizeX(oldX);
        return assigned;
    }

    return Result<void>::Success();
}

} // namespace rocks
