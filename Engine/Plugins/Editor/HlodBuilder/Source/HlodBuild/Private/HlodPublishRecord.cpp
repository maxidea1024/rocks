#include <HlodBuild/HlodPublishRecord.h>

#include <AssetDatabase/ImportRecord.h>
#include <Core/Text/StringBuilder.h>
#include <LevelAssets/LevelHlodData.generated.h>

namespace rocks {

namespace {

// 만든 도구의 신원이다. 저장된 파일에 남으므로 바꾸지 않는다("HLOD").
constexpr Guid ImporterId{0x484c4f4400000000ull, 1};
constexpr StringView ImporterName = "Hlod";
constexpr uint32 ImporterVersion = 1;
constexpr StringView DataOutputKey = "Data";

} // namespace

Result<Array<uint8>> WriteHlodDataRecord(Allocator& allocator, AssetId data,
                                         Span<const HlodPublishedAsset> assets) noexcept {
    using Bytes = Result<Array<uint8>>;
    if (assets.Size() >= MaxImportOutputs) {
        return Bytes::Failure(ErrorCode::CapacityExceeded);
    }

    Array<String> keys(allocator);
    Array<ImportOutputInput> outputs(allocator);
    if (!keys.TryReserve(assets.Size()) || !outputs.TryReserve(assets.Size() + 1)) {
        return Bytes::Failure(ErrorCode::OutOfMemory);
    }

    (void)outputs.TryPushBack({DataOutputKey, data, GeneratedType<LevelHlodData>::Id()});
    for (usize index = 0; index < assets.Size(); ++index) {
        // 출력이 수십만 개일 수 있어 key를 번호로 짧게 적는다.
        auto key = TryFormat(allocator, "{}", index);
        if (!key) {
            return Bytes::Failure(key.Error());
        }

        (void)keys.TryPushBack(Move(key.Value()));
        (void)outputs.TryPushBack({keys[index].View(), assets[index].id, assets[index].type});
    }

    ImportRecordInput input;
    input.owner = data;
    input.importerId = ImporterId;
    input.importerName = ImporterName;
    input.importerVersion = ImporterVersion;
    input.outputs = outputs.View();
    return WriteImportRecord(allocator, data, input);
}

Result<Array<uint8>> WriteHlodAssetRecord(Allocator& allocator, AssetId asset,
                                          AssetId data) noexcept {
    ImportRecordInput input;
    input.owner = data;
    return WriteImportRecord(allocator, asset, input);
}

} // namespace rocks
