// 텍스처 패치(Docs/Design/Terrain 15.5절 — UE LandscapeTexturePatch.cpp).
#include <Core/Math/MathUtility.h>
#include <Meta/GeneratedType.h>
#include <Meta/TypeSchema.h>
#include <Object/EditChange.h>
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

// 부호화를 고를 때 놓는 두 값이다. 거짓이면 값을 그대로 둔다(UE ResetHeightEncodingMode).
bool DefaultPatchEncodingValues(TerrainPatchHeightEncoding encoding, double& zero,
                                double& scale) noexcept {
    switch (encoding) {
    case TerrainPatchHeightEncoding::ZeroToOne:
        zero = TerrainTexturePatch::DefaultZeroToOneZero;
        scale = TerrainTexturePatch::DefaultZeroToOneScale;
        return true;
    case TerrainPatchHeightEncoding::WorldUnits:
        zero = 0.0;
        scale = 1.0;
        return true;
    case TerrainPatchHeightEncoding::NativePackedHeight:
        break;
    }

    return false;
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

Result<void> TerrainTexturePatch::SetHeightSource(TerrainPatchSourceKind source) noexcept {
    return AssignHeightSource(source);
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
    return IsUsablePatchAlpha(alpha) ? AssignHeightAlpha(alpha) : component_checks::Invalid();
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
        if (!IsUsableWeightPatch(patch)) {
            return component_checks::Invalid();
        }
    }

    return AssignWeightPatches(patches);
}

Result<void> TerrainTexturePatch::SetWeightAlpha(const TerrainPatchAlphaSettings& alpha) noexcept {
    return IsUsablePatchAlpha(alpha) ? AssignWeightAlpha(alpha) : component_checks::Invalid();
}

Result<void> TerrainTexturePatch::SetWeightBlendMode(TerrainPatchBlendMode mode) noexcept {
    return AssignWeightBlendMode(mode);
}

#if ROCKS_WITH_EDITOR_DATA

namespace {

struct TexturePatchFieldIds {
    Guid encoding;
    Guid zero;
    Guid scale;
};

const TexturePatchFieldIds& TexturePatchFields() noexcept {
    static const TexturePatchFieldIds ids = []() noexcept {
        TexturePatchFieldIds found;
        for (const FieldSchema& field : GeneratedType<TerrainTexturePatch>::Schema().fields) {
            const StringView name(field.toolName.Data(), field.toolName.Size());
            if (name == "heightEncoding") {
                found.encoding = field.id;
            } else if (name == "zeroInEncoding") {
                found.zero = field.id;
            } else if (name == "worldSpaceScale") {
                found.scale = field.id;
            }
        }

        return found;
    }();
    return ids;
}

} // namespace

Result<void> TerrainTexturePatch::CollectEditCompanions(EditCompanions& out) const noexcept {
    const EditChange& change = out.Change();
    const TexturePatchFieldIds& ids = TexturePatchFields();
    if (change.origin != EditOrigin::User || change.memberField != ids.encoding) {
        return Result<void>::Success();
    }

    if (auto added = out.Add(ids.zero); !added) {
        return added;
    }

    return out.Add(ids.scale);
}

void TerrainTexturePatch::AfterEdit(const EditChange& change) noexcept {
    if (change.origin == EditOrigin::User && change.memberField == TexturePatchFields().encoding &&
        change.changed && !change.cancelled) {
        (void)DefaultPatchEncodingValues(heightEncoding_, zeroInEncoding_, worldSpaceScale_);
    }
}

#endif

} // namespace rocks
