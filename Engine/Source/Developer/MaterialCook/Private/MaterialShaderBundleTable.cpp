#include <Core/Move.h>
#include <MaterialCook/MaterialShaderBundleTable.h>

// 쿠킹 실행 안 셰이더 묶음 표다(Docs/Design/MaterialSystem 12.8절 MS3d4).
namespace rocks {

MaterialShaderBundleTable::MaterialShaderBundleTable(Allocator& allocator) noexcept
    : allocator_(&allocator), entries_(allocator) {
}

Result<void> MaterialShaderBundleTable::Put(AssetId asset, const Sha256Digest& cookKey,
                                            MaterialShaderBundleRecord&& record) noexcept {
    auto made = UniquePtr<MaterialShaderBundleRecord>::TryMake(*allocator_, *allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    MaterialShaderBundleRecord& stored = *made.Value();
    stored.sets = Move(record.sets);
    stored.entries = Move(record.entries);
    stored.vertexInputTypes = Move(record.vertexInputTypes);
    for (Entry& entry : entries_) {
        if (entry.asset == asset && entry.cookKey == cookKey) {
            entry.record = Move(made.Value());
            return Result<void>::Success();
        }
    }

    return entries_.TryPushBack(Entry{asset, cookKey, Move(made.Value())});
}

const MaterialShaderBundleRecord*
MaterialShaderBundleTable::Find(AssetId asset, const Sha256Digest& cookKey) const noexcept {
    for (const Entry& entry : entries_) {
        if (entry.asset == asset && entry.cookKey == cookKey) {
            return entry.record.Get();
        }
    }

    return nullptr;
}

} // namespace rocks
