#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

struct AssetIndexEntry;

namespace asset_index_detail {

struct IndexReference;
class IndexTablesEdit;

} // namespace asset_index_detail

// 색인 항목을 소유하고 찾는 테이블을 함께 둔다(Docs/Design/AssetSystem 7.1절 34). AssetIndex만
// 쓴다.
//
// 항목마다 따로 할당하므로 다른 항목을 더하거나 빼도 주소가 그대로다. 고칠 때는 바뀐 항목의 자리만
// 찾아 옮긴다. 준비(Plan)에서 모두 할당하고 확정(Apply)은 실패하지 않는다.
class ROCKS_ASSETDATABASE_API AssetIndexTables {
public:
    explicit AssetIndexTables(Allocator& allocator) noexcept;
    ~AssetIndexTables();
    AssetIndexTables(const AssetIndexTables&) = delete;
    AssetIndexTables& operator=(const AssetIndexTables&) = delete;

    // 비교 키, 파일 이름 순이다.
    Span<AssetIndexEntry* const> ByPath() const noexcept {
        return byPath_.View();
    }

    // id, 경로 순이다.
    Span<AssetIndexEntry* const> ById() const noexcept {
        return byId_.View();
    }

    // 다른 에셋이 소유하는 항목만 소유자, 경로 순으로 둔다.
    Span<AssetIndexEntry* const> ByOwner() const noexcept {
        return byOwner_.View();
    }

    // target을 kinds 종류로 가리키는 항목을 경로 순으로 out에 붙인다. 색인에 없는 target도 된다.
    // 가리키는 항목의 수만큼만 든다. 오류: 할당 실패.
    Result<void> FindReferencers(AssetId target, uint32 kinds,
                                 Array<const AssetIndexEntry*>& out) const noexcept;

    // removed(이 테이블의 서로 다른 항목)를 빼고 added를 더하는 계획을 만든다. added의 값은
    // 옮겨 간다. 담긴 항목과 그 차례는 바꾸지 않는다. 오류: 할당 실패.
    Result<void> Plan(Span<AssetIndexEntry* const> removed, Array<AssetIndexEntry>& added,
                      asset_index_detail::IndexTablesEdit& edit) noexcept;

    // 계획을 확정하고 뺀 항목을 없앤다. 계획한 뒤로 바뀌지 않았어야 한다. 할당하지 않는다.
    void Apply(asset_index_detail::IndexTablesEdit& edit) noexcept;

    void Clear() noexcept;

    // allocator가 같은 것끼리 내용을 바꾼다.
    void Swap(AssetIndexTables& other) noexcept;

private:
    asset_index_detail::IndexReference** BucketOf(AssetId target) noexcept;
    void Link(AssetIndexEntry& entry) noexcept;
    void Unlink(AssetIndexEntry& entry) noexcept;

    Allocator* allocator_;
    Array<AssetIndexEntry*> byPath_;
    Array<AssetIndexEntry*> byId_;
    Array<AssetIndexEntry*> byOwner_;
    // 가리키는 대상의 해시 테이블이다. 크기는 0이거나 2의 거듭제곱이고, 칸마다 연결 목록 하나다.
    Array<asset_index_detail::IndexReference*> buckets_;
    usize referenceCount_ = 0;
};

} // namespace rocks
