#pragma once

#include <AssetDatabase/ImportRecord.h>
#include <AssetRuntime/BulkData.h>
#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Object/ObjectHandle.h>

namespace rocks {

namespace asset_database_detail {

// 출력 key 규칙이다(ImportRecord outputKey — 1–MaxImportOutputKeyBytes byte의 `[A-Za-z0-9_]`).
inline bool IsOutputKey(StringView key) noexcept {
    if (key.IsEmpty() || key.ByteCount() > MaxImportOutputKeyBytes) {
        return false;
    }

    for (usize index = 0; index < key.ByteCount(); ++index) {
        const char c = key.Data()[index];
        const bool word =
            (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
        if (!word) {
            return false;
        }
    }

    return true;
}

// 만든 출력 하나다.
struct MadeOutput {
    explicit MadeOutput(Allocator& allocator) noexcept
        : key(allocator), path(allocator), added(allocator) {
    }

    MadeOutput(MadeOutput&&) noexcept = default;
    MadeOutput& operator=(MadeOutput&&) noexcept = default;

    String key;
    String path;
    AssetId id{};
    TypeId type{};
    ObjectHandle asset{};
    // 이번에 더한 bulk raw의 합이다(패키지 파일 상한 — AddBulk).
    uint64 addedBytes = 0;
    // 이번에 더한 bulk다(열린 채 재임포트가 실패하면 되돌린다 — DropAddedBulks).
    Array<BulkDataRef> added;
    // 이번에 만든 패키지인지(거짓이면 재임포트의 기존 출력 — 실패해도 지우지 않는다)와 임포터가
    // 이번에 청했는지다(청하지 않은 기존 출력은 고아 경고).
    bool created = true;
    bool used = true;
};

// CreateCompanion으로 만든 독립 에셋 하나다(Docs/Design/Font 14.3절).
struct MadeCompanion {
    explicit MadeCompanion(Allocator& allocator) noexcept : suffix(allocator), path(allocator) {
    }

    MadeCompanion(MadeCompanion&&) noexcept = default;
    MadeCompanion& operator=(MadeCompanion&&) noexcept = default;

    String suffix;
    String path;
    AssetId id{};
};

// EditAsset으로 연 다른 에셋 하나다(7.1절 20 A2f4). wasOpen은 이번 실행 전부터 열려
// 있었는지다(실패하면 메모리 값이 디스크와 달라지므로 dirty로 둔다).
struct EditedAsset {
    AssetId id{};
    ObjectHandle asset{};
    bool wasOpen = false;
};

// before(id 순)에 id가 있는지다.
inline bool WasOpenBefore(Span<const AssetId> before, AssetId id) noexcept {
    const usize at = algo::LowerBound(before, id, [](AssetId left, AssetId key) noexcept {
        return GuidLess(left.value, key.value);
    });
    return at < before.Size() && before[at] == id;
}

} // namespace asset_database_detail

} // namespace rocks
