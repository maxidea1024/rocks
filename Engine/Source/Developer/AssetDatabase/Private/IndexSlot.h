#pragma once

#include "IndexReference.h"

#include <AssetDatabase/AssetIndex.h>

namespace rocks::asset_index_detail {

// 색인 항목 하나와 그 항목이 가리키는 에셋의 목록이다. 항목마다 따로 할당하므로 다른 항목이
// 바뀌어도 주소가 그대로다. 조회 테이블과 참조자 목록은 이 주소를 담는다.
struct IndexSlot final : AssetIndexEntry {
    IndexSlot(Allocator& allocator, AssetIndexEntry&& entry) noexcept;

    // entry를 옮겨 담은 항목을 만든다. 오류: 할당 실패(entry는 이미 옮겨 갔을 수 있다).
    static Result<IndexSlot*> TryMake(Allocator& allocator, AssetIndexEntry&& entry) noexcept;

    // TryMake로 만든 것을 같은 allocator로 돌려준다.
    static void Destroy(Allocator& allocator, AssetIndexEntry* entry) noexcept;

    // 대상마다 하나다(AssetId 순).
    Array<IndexReference> references;
};

} // namespace rocks::asset_index_detail
