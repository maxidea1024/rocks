// 붓 그림 텍스처 읽기(Docs/Design/Terrain 8.9.4절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorAssetOpen.h"
#include "TerrainEditorLog.h"
#include "Tools/TerrainBrushImageDecode.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <TerrainEditor/TerrainEditorBrushImages.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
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
    using Made = Result<SharedPtr<const TerrainBrushImage>>;
    auto opened = TerrainEditorOpenAsset(services_, texture);
    if (!opened) {
        return Made::Failure(opened.Error());
    }

    EditorPackageSet& set = *opened.Value().set;
    auto asset = set.Registry().Resolve<Texture2D>(set.Access(), opened.Value().representative);
    if (!asset) {
        return Made::Failure(TerrainEditorAssetClassError(asset.Error()));
    }

    auto package = set.Registry().Resolve<Package>(set.Access(), opened.Value().package);
    if (!package) {
        return Made::Failure(package.Error());
    }

    auto value = asset.Value().Get();
    auto owner = package.Value().Get();
    if (!value || !owner) {
        return Made::Failure(!value ? value.Error() : owner.Error());
    }

    // 쿠킹한 데이터만 있는 텍스처는 쓰지 않는다(UE).
    const Texture2D& source = *value.Value();
    if (source.source.format == TextureSourceFormat::Invalid) {
        return Made::Failure(ErrorCode::NotFound);
    }

    auto bulk = owner.Value()->BulkBytes(source.source.bulk);
    if (!bulk) {
        return Made::Failure(bulk.Error());
    }

    return DecodeTerrainBrushImage(source.source, TextureSourceGammaOf(source), bulk.Value(),
                                   channel);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
