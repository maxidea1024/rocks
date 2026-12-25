#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// Outliner 정렬 기준 열이다(Docs/Design/RocksStrata/24-LevelOutliner.ko.md STD64 — UE 기본은 Item
// Label 오름차순). Visibility는 숨긴 것 먼저가 오름차순이다(44.4.2절 4).
enum class OutlinerSortColumn : uint8 {
    Visibility,
    Label,
    Type
};

} // namespace rocks::editor
