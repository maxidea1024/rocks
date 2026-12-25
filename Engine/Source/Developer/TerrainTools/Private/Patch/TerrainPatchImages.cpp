// 텍스처 패치가 읽는 텍스처 풀기(Docs/Design/Terrain 15.5절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Object/AssetId.h>
#include <Terrain/Patches/TerrainPatchData.h>
#include <Terrain/Patches/TerrainPatchImage.h>
#include <Terrain/Patches/TerrainPatchImageChannel.h>
#include <Terrain/Patches/TerrainPatchImageSource.h>
#include <TerrainTools/Patch/TerrainPatchSet.h>
#include <TerrainTools/Patch/TerrainPatchTexture.h>
#include <TerrainTools/Patch/TerrainTexturePatchValue.h>

namespace rocks {

namespace {

// 크기를 아는 내부 데이터의 값이나 alpha를 푼다.
Result<SharedPtr<const TerrainPatchImage>>
InternalImage(const TerrainPatchTexture& texture) noexcept {
    return texture.channel == TerrainPatchImageChannel::Alpha ? texture.data->MakeAlphaImage()
                                                              : texture.data->MakeImage();
}

} // namespace

Result<void> TerrainPatchSet::MergedLayers(TerrainMergeKind kind, Array<Guid>& out) const noexcept {
    out.Clear();
    for (const PatchLayer& layer : layers_) {
        const float alpha =
            kind == TerrainMergeKind::Heightmap ? layer.heightAlpha : layer.weightAlpha;
        if (!layer.visible || alpha == 0.0f) {
            continue;
        }

        if (auto added = out.TryPushBack(layer.guid); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainPatchSet::LoadImages(Span<const Guid> layers, Span<const IntVec2> components,
                                         TerrainMergeKind kind) noexcept {
    const ContentHash none;
    for (TerrainPatch& patch : patches_) {
        if (!patch.texture) {
            continue;
        }

        bool isUsed = false;
        for (const Guid& layer : layers) {
            isUsed = isUsed || layer == patch.layer;
        }

        bool touchesAny = false;
        for (usize index = 0; isUsed && !touchesAny && index < components.Size(); ++index) {
            touchesAny = Touches(patch, components[index]);
        }

        if (!touchesAny) {
            continue;
        }

        // 풀지 못한 패치의 상태는 병합에 넣을 수 없으므로 모르는 것이다.
        if (kind == TerrainMergeKind::Heightmap && patch.texture->height) {
            if (auto loaded = LoadLayer(patch, patch.texture->height->layer, patch.heightFailure);
                !loaded) {
                return loaded;
            }

            patch.heightState = patch.heightFailure == ErrorCode::None ? patch.heightState : none;
        }

        if (kind == TerrainMergeKind::Weightmap) {
            for (TerrainPatchWeightTexture& weight : patch.texture->weights) {
                if (auto loaded = LoadLayer(patch, weight.layer, patch.weightFailure); !loaded) {
                    return loaded;
                }
            }

            patch.weightState = patch.weightFailure == ErrorCode::None ? patch.weightState : none;
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainPatchSet::LoadLayer(const TerrainPatch& patch, TerrainPatchTextureLayer& layer,
                                        ErrorCode& failure) noexcept {
    LoadTexture(layer.value);
    if (auto reported = ReportTexture(patch, layer.value); !reported) {
        return reported;
    }

    if (layer.alpha) {
        LoadTexture(*layer.alpha);
        if (auto reported = ReportTexture(patch, *layer.alpha); !reported) {
            return reported;
        }
    }

    failure = failure == ErrorCode::None ? layer.Failure() : failure;
    return Result<void>::Success();
}

void TerrainPatchSet::LoadTexture(TerrainPatchTexture& texture) noexcept {
    // 크기를 모르면 자리도 정하지 못했으므로 다시 읽지 않는다.
    if (texture.failure == ErrorCode::None || !texture.IsDescribed() ||
        (!texture.isInternal && images_ == nullptr)) {
        return;
    }

    auto found = texture.isInternal ? InternalImage(texture)
                                    : images_->Find(AssetId{texture.id}, texture.channel);
    if (!found) {
        texture.failure = found.Error();
        return;
    }

    // 모은 뒤에 에셋이 바뀌었다. 크기가 다르면 정한 자리가 맞지 않는다.
    if (!found.Value() || found.Value()->size != texture.size) {
        texture.failure = ErrorCode::DependencyFailed;
        return;
    }

    texture.image = Move(found.Value());
    texture.failure = ErrorCode::None;
}

Result<void> TerrainPatchSet::ReportTexture(const TerrainPatch& patch,
                                            const TerrainPatchTexture& texture) noexcept {
    if (texture.failure == ErrorCode::None || reportedTextures_.Contains(texture.id)) {
        return Result<void>::Success();
    }

    const bool reports = images_ == nullptr || images_->ShouldReport(AssetId{texture.id});
    if (reports && texture.isInternal) {
        Log::Warning(LogTerrainTools,
                     "Terrain {Terrain} is not updated where patch {Patch} touches it: its "
                     "internal data {Data} could not be read: {Error}",
                     terrainGuid_, patch.key, texture.id, ErrorCodeName(texture.failure));
    } else if (reports) {
        Log::Warning(LogTerrainTools,
                     "Terrain {Terrain} is not updated where patch {Patch} touches it: texture "
                     "{Texture} could not be read: {Error}",
                     terrainGuid_, patch.key, texture.id, ErrorCodeName(texture.failure));
    }

    return reportedTextures_.TryPushBack(texture.id);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
