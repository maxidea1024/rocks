#pragma once

#include <Base/Types.h>

namespace rocks::asset_index_detail {

// 정렬된 테이블을 고칠 때 통째로 옮기는 구간이다.
struct IndexTableRun {
    usize first = 0;
    usize count = 0;
    usize target = 0;
};

} // namespace rocks::asset_index_detail
