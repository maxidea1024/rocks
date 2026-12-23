#include "PublishRecord.h"

#include "../IgnisAllocator.h"

#include <AssetDatabase/ImportRecord.h>
#include <Core/Text/StringBuilder.h>
#include <StaticLighting/LevelLightingData.generated.h>
#include <StaticLighting/Lightmap/LightmapTextureSettings.h>
#include <Texture/Texture.generated.h>

namespace rocks::bake_publish {

namespace PublishRecord_cpp {

namespace {

// 만든 도구의 신원이다. 저장된 파일에 남으므로 바꾸지 않는다("IGNIS").
constexpr Guid ImporterId{0x49474e4953000000ull, 1};
constexpr StringView ImporterName = "Ignis";
constexpr uint32 ImporterVersion = 1;
constexpr StringView DataOutputKey = "Data";

} // namespace

} // namespace PublishRecord_cpp

Result<Array<uint8>> WriteLightingRecord(AssetId data,
                                         Span<const SavedLightmapTexture> textures) noexcept {
    using namespace PublishRecord_cpp;
    using Bytes = Result<Array<uint8>>;
    if (textures.Size() >= MaxImportOutputs) {
        return Bytes::Failure(ErrorCode::CapacityExceeded);
    }

    Allocator& allocator = detail::IgnisAllocator();
    Array<String> keys(allocator);
    Array<ImportOutputInput> outputs(allocator);
    if (!keys.TryReserve(textures.Size()) || !outputs.TryReserve(textures.Size() + 1)) {
        return Bytes::Failure(ErrorCode::OutOfMemory);
    }

    (void)outputs.TryPushBack({DataOutputKey, data, GeneratedType<LevelLightingData>::Id()});
    for (const SavedLightmapTexture& texture : textures) {
        auto key =
            TryFormat(allocator, "{}{}", LightmapTextureKindName(texture.kind), texture.atlas);
        if (!key) {
            return Bytes::Failure(key.Error());
        }

        (void)keys.TryPushBack(Move(key.Value()));
        (void)outputs.TryPushBack(
            {keys[keys.Size() - 1].View(), texture.id, GeneratedType<Texture2D>::Id()});
    }

    ImportRecordInput input;
    input.owner = data;
    input.importerId = ImporterId;
    input.importerName = ImporterName;
    input.importerVersion = ImporterVersion;
    input.outputs = outputs.View();
    return WriteImportRecord(allocator, data, input);
}

Result<Array<uint8>> WriteTextureRecord(AssetId texture, AssetId data) noexcept {
    ImportRecordInput input;
    input.owner = data;
    return WriteImportRecord(detail::IgnisAllocator(), texture, input);
}

} // namespace rocks::bake_publish
