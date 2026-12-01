#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 검색 상자에 보일 결과 위치다(UE FSearchResultData — 26.6절). current는 1부터 센 지금 결과,
// total은 전체 결과 수다("current / total").
struct SearchResultInfo {
    uint32 current = 0;
    uint32 total = 0;
};

} // namespace rocks::ui
