#pragma once

#include <Core/Hash/ContentHash.h>
#include <IgnisCore/Backend/BakeSampleTotals.h>
#include <IgnisCore/Backend/BakeUnitFileField.h>

namespace rocks::ignis {

// 앞선 실행이 남긴 단위 파일을 읽은 결과다.
struct StoredBakeUnit {
    // 파일이 있고 모든 조건이 맞아 다시 계산하지 않아도 되는지다.
    bool isUsable = false;
    // 파일은 있지만 쓸 수 없는 이유다. 파일이 없거나 쓸 수 있으면 None이다.
    BakeUnitFileField mismatch = BakeUnitFileField::None;
    ContentHash hash;
    BakeSampleTotals totals;
};

} // namespace rocks::ignis
