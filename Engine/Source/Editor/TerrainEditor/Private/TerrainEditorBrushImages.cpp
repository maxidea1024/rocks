// 붓 그림 텍스처 읽기(Docs/Design/Terrain 8.9.4절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorLog.h"
#include "TerrainEditorTextureOpen.h"
#include "Tools/TerrainBrushImageDecode.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <TerrainEditor/TerrainEditorBrushImages.h>
#include <TextureTools/TextureLinearDecode.h>

namespace rocks {

const SharedPtr<const TerrainBrushImage>&
TerrainEditorBrushImages::Find(const AssetId& texture, TerrainImageChannel channel) noexcept {
    if (texture == texture_ && channel == channel_) {
        return image_;
    }

    texture_ = texture;
    channel_ = channel;
    image_ = {};
    if (texture.IsNull()) {
        return image_;
    }

    auto read = Read(texture, channel);
    if (read) {
        image_ = Move(read.Value());
    } else {
        Log::Error(LogTerrainEditor, "The terrain brush texture {Asset} could not be read: {Error}",
                   texture, ErrorCodeName(read.Error()));
    }

    return image_;
}

void TerrainEditorBrushImages::PackagesChanged(Span<const AssetId> packages) noexcept {
    if (texture_.IsNull()) {
        return;
    }

    bool isChanged = packages.IsEmpty();
    for (const AssetId& package : packages) {
        isChanged = isChanged || package == texture_;
    }

    if (isChanged) {
        Clear();
        onDropped_.ExecuteIfBound();
    }
}

void TerrainEditorBrushImages::Clear() noexcept {
    texture_ = AssetId{};
    image_ = {};
}

Result<SharedPtr<const TerrainBrushImage>>
TerrainEditorBrushImages::Read(const AssetId& texture, TerrainImageChannel channel) const noexcept {
    const auto decode = [channel](const Texture2D& value, Span<const uint8> bulk) noexcept {
        return DecodeTerrainBrushImage(value.source, TextureSourceGammaOf(value), bulk, channel);
    };
    return ReadTerrainEditorTexture<Result<SharedPtr<const TerrainBrushImage>>>(services_, texture,
                                                                                decode);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
