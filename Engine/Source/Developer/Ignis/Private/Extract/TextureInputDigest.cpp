#include "TextureInputDigest.h"

#include "../Texture/BakeTextureSource.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetNugget/NuggetKey.h>
#include <AssetNugget/NuggetReflected.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Texture/TextureBuildSettings.generated.h>
#include <TextureTools/TextureBuild.h>

namespace rocks::bake_extract {

namespace texture_input_digest_cpp {

namespace {

void WriteBulk(NuggetKeyWriter& writer, const BulkDataRef& bulk) noexcept {
    writer.WriteDigest(bulk.hash);
    writer.WriteU64(bulk.rawBytes);
}

void WriteSampler(NuggetKeyWriter& writer,
                  const bake_texture::BakeTextureSampler& sampler) noexcept {
    writer.WriteU32(static_cast<uint32>(sampler.filter));
    writer.WriteU32(static_cast<uint32>(sampler.addressU));
    writer.WriteU32(static_cast<uint32>(sampler.addressV));
    writer.WriteU32(static_cast<uint32>(sampler.addressW));
    writer.WriteF32(sampler.border.r);
    writer.WriteF32(sampler.border.g);
    writer.WriteF32(sampler.border.b);
    writer.WriteF32(sampler.border.a);
}

// 원본 없는 텍스처의 저장된 mip이다.
void WriteCooked(NuggetKeyWriter& writer, const TexturePlatformData& data) noexcept {
    writer.WriteU32(static_cast<uint32>(data.dimension));
    writer.WriteU32(data.pixelFormat);
    writer.WriteBool(data.srgb);
    writer.WriteU32(static_cast<uint32>(data.swizzleR));
    writer.WriteU32(static_cast<uint32>(data.swizzleG));
    writer.WriteU32(static_cast<uint32>(data.swizzleB));
    writer.WriteU32(static_cast<uint32>(data.swizzleA));
    WriteBulk(writer, data.tailBulk);
    writer.WriteList(data.mips.Size());
    for (const TextureMipData& mip : data.mips) {
        writer.WriteU32(mip.sizeX);
        writer.WriteU32(mip.sizeY);
        writer.WriteU32(mip.sizeZ);
        writer.WriteU64(mip.byteSize);
        WriteBulk(writer, mip.bulk);
        writer.WriteU64(mip.tailOffset);
    }
}

// 원본의 형식·크기는 유효 설정에 있다.
Result<void> WriteBuild(NuggetKeyWriter& writer, Allocator& allocator, EditorPackageSet& packages,
                        const bake_texture::BakeTextureSource& source) noexcept {
    ObjectRegistry& registry = packages.Registry();
    auto lease = registry.Types().AcquireValueType(GeneratedType<TextureBuildSettings>::Id(),
                                                   TypeKind::Struct);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    writer.WriteU32(TextureBuildVersion);
    WriteBulk(writer, source.sourceBulk);
    writer.WriteBool(source.composite);
    if (source.composite) {
        WriteBulk(writer, source.compositeBulk);
    }

    TextureBuildSettings settings = source.settings;
    return WriteReflected(
        writer, reflection_text::AssignmentTarget::Value(registry, packages.Access(), lease.Value(),
                                                         &settings, allocator));
}

} // namespace

} // namespace texture_input_digest_cpp

Result<ContentHash> TextureInputDigest(Allocator& allocator, EditorPackageSet& packages,
                                       const bake_texture::BakeTextureSource& source) noexcept {
    using namespace texture_input_digest_cpp;
    NuggetKeyWriter writer;
    writer.WriteU32(static_cast<uint32>(source.kind));
    writer.WriteU32(source.sizeX);
    writer.WriteU32(source.sizeY);
    writer.WriteU32(source.sizeZ);
    writer.WriteU32(source.slices);
    // OnlyFirstMip이면 1이다.
    writer.WriteU32(source.mips);
    writer.WriteU32(static_cast<uint32>(source.format));
    WriteSampler(writer, source.sampler);
    writer.WriteBool(source.cooked);
    if (source.cooked) {
        WriteCooked(writer, source.platform);
    } else if (auto written = WriteBuild(writer, allocator, packages, source); !written) {
        return Result<ContentHash>::Failure(written.Error());
    }

    return writer.Finish();
}

} // namespace rocks::bake_extract
