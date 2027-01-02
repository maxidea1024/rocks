#pragma once

#include "IndexFlagChange.h"
#include "IndexTablesEdit.h"

namespace rocks::asset_index_detail {

// 색인을 한 번 게시하는 계획이다. 필요한 메모리를 모두 잡아 두어 확정은 실패하지 않는다.
struct IndexPublishPlan {
    explicit IndexPublishPlan(Allocator& allocator) noexcept
        : tables(allocator), flags(allocator), neighbors(allocator), diagnosticOrder(allocator),
          diagnostics(allocator) {
    }

    IndexTablesEdit tables;
    Array<IndexFlagChange> flags;
    // 새로 정한 같은 id·경로 진단이다.
    Array<AssetIndexDiagnostic> neighbors;
    // 진단이 바뀔 때만 차 있다. 확정이 이 차례로 diagnostics에 옮긴다.
    bool hasDiagnostics = false;
    Array<AssetIndexDiagnostic*> diagnosticOrder;
    Array<AssetIndexDiagnostic> diagnostics;
};

} // namespace rocks::asset_index_detail
