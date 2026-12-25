// 텍스처 패치가 읽는 텍스처 풀기(Docs/Design/Terrain 15.5절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <Terrain/Patches/TerrainPatchImageSource.h>
#include <TerrainTools/Patch/TerrainPatchSet.h>
#include <TerrainTools/Patch/TerrainTexturePatchValue.h>

namespace rocks {

Result<void> TerrainPatchSet::LoadImages(Span<const Guid> layers,
                                         Span<const IntVec2> components) noexcept {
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

        if (patch.texture->height) {
            if (auto loaded = LoadLayer(patch, patch.texture->height->layer); !loaded) {
                return loaded;
            }
        }

        for (TerrainPatchWeightTexture& weight : patch.texture->weights) {
            if (auto loaded = LoadLayer(patch, weight.layer); !loaded) {
                return loaded;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainPatchSet::LoadLayer(const TerrainPatch& patch,
                                        TerrainPatchTextureLayer& layer) noexcept {
    LoadTexture(layer.value);
    if (auto reported = ReportTexture(patch, layer.value); !reported) {
        return reported;
    }

    if (!layer.alpha) {
        return Result<void>::Success();
    }

    LoadTexture(*layer.alpha);
    return ReportTexture(patch, *layer.alpha);
}

void TerrainPatchSet::LoadTexture(TerrainPatchTexture& texture) noexcept {
    // 크기를 모르면 자리도 정하지 못했으므로 다시 읽지 않는다.
    if (texture.failure == ErrorCode::None || !texture.IsDescribed() || images_ == nullptr) {
        return;
    }

    auto found = images_->Find(texture.asset, texture.channel);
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
    if (texture.failure == ErrorCode::None || reportedTextures_.Contains(texture.asset)) {
        return Result<void>::Success();
    }

    Log::Warning(LogTerrainTools,
                 "Terrain {Terrain} is not updated where patch {Patch} touches it: texture "
                 "{Texture} could not be read: {Error}",
                 terrainGuid_, patch.key, texture.asset, ErrorCodeName(texture.failure));
    return reportedTextures_.TryPushBack(texture.asset);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
