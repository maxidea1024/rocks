#include <ScriptLevelHooks/ScriptAssetIndexLookup.h>

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Error.h>

// 저작 색인의 편집 모드 에셋 조회(Docs/Design/ScriptRuntime/51-EditAssets.ko.md ea-D4).
namespace rocks {

ScriptAssetIndexLookup::ScriptAssetIndexLookup(Allocator& allocator,
                                               const AssetIndex& index) noexcept
    : allocator_(allocator), index_(index) {
}

Result<AssetId> ScriptAssetIndexLookup::FindByPath(StringView path) const noexcept {
    auto parsed = ParseLogicalPath(allocator_, path);
    if (!parsed) {
        return Result<AssetId>::Failure(
            parsed.Error() == ErrorCode::OutOfMemory ? parsed.Error() : ErrorCode::InvalidArgument);
    }

    auto found = index_.FindByPath(parsed.Value());
    return found ? Result<AssetId>::Success(found.Value()->id)
                 : Result<AssetId>::Failure(found.Error());
}

Result<TypeId> ScriptAssetIndexLookup::AssetType(AssetId asset) const noexcept {
    auto found = index_.FindById(asset);
    return found ? Result<TypeId>::Success(found.Value()->type)
                 : Result<TypeId>::Failure(found.Error());
}

} // namespace rocks
