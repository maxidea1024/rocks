#include "SaveLightmapTexture.h"

#include "../IgnisAllocator.h"
#include "PublishRecord.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Text/StringBuilder.h>
#include <IgnisCore/Atlas/LightmapMipChain.h>
#include <Object/ObjectRegistry.h>
#include <StaticLighting/Lightmap/LightmapTextureSettings.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>

namespace rocks::bake_publish {

namespace SaveLightmapTexture_cpp {

namespace {

struct TextureFields {
    TextureSource source;
    LightmapTextureKind kind;
    bool compress;
};

Result<void> WriteFields(ObjectRegistry& registry, const ObjectAccessContext& access,
                         ObjectHandle asset, void* user) noexcept {
    const TextureFields& fields = *static_cast<const TextureFields*>(user);
    auto borrowed = registry.ResolveForWrite<Texture2D>(access, asset);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    value.Value()->source = fields.source;
    ConfigureLightmapTexture(*value.Value(), fields.kind, fields.compress);
    return Result<void>::Success();
}

} // namespace

} // namespace SaveLightmapTexture_cpp

Result<void> SaveLightmapTexture(const SaveLightmapTextureDesc& desc,
                                 SavedLightmapTexture& out) noexcept {
    using namespace SaveLightmapTexture_cpp;
    Allocator& allocator = detail::IgnisAllocator();
    const LightmapTextureImage& image = desc.image;
    out.atlas = desc.atlas;
    out.kind = image.kind;
    const char letter[] = {desc.letter, '\0'};
    auto text = TryFormat(allocator, "{}_{}{}_{}", desc.target.dataPath.View(),
                          LightmapTextureKindName(image.kind), desc.atlas, StringView(letter));
    if (!text) {
        return Result<void>::Failure(text.Error());
    }

    out.path = Move(text.Value());
    TextureFields fields;
    fields.kind = image.kind;
    fields.compress = desc.compress;
    fields.source.format = image.format;
    fields.source.sizeX = image.width;
    fields.source.sizeY = image.height;
    fields.source.numSlices = 1;
    fields.source.numMips = ignis::LightmapMipChain(image.width, image.height).LevelCount();
    if (image.texels->Size() != TextureSourceBytes(image.format, image.width, image.height, 1,
                                                   fields.source.numMips, false)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto path = ParseLogicalPath(allocator, out.path.View());
    if (!path) {
        return Result<void>::Failure(path.Error());
    }

    auto package = desc.packages.Create(path.Value(), GeneratedType<Texture2D>::Id());
    if (!package) {
        return Result<void>::Failure(package.Error());
    }

    out.id = desc.packages.FindByPackage(package.Value())->id;
    auto bulk = desc.packages.StageBulk(out.id, Move(*image.texels));
    if (!bulk) {
        return Result<void>::Failure(bulk.Error());
    }

    fields.source.bulk = bulk.Value();
    if (auto written = desc.packages.WriteSaveFields(out.id, &WriteFields, &fields); !written) {
        return written;
    }

    auto record = WriteTextureRecord(out.id, desc.target.data);
    if (!record) {
        return Result<void>::Failure(record.Error());
    }

    if (auto recorded =
            desc.packages.SetImportRecord(out.id, record.Value().View(), desc.target.data);
        !recorded) {
        return recorded;
    }

    return desc.packages.Save(out.id, desc.lock, EditorSaveOptions{});
}

} // namespace rocks::bake_publish
