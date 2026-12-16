#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 목록·트리 가상화의 진단 횟수다(Docs/Design/UiToolkit 50.2절 VirtualList — 비용이 보이는 줄 수에만
// 비례하는지 시간 대신 횟수로 본다). ListView::Stats로 읽고 ResetStats로 0으로 되돌린다. 값은
// 만든 뒤(또는 마지막 ResetStats 뒤) 누적이다.
struct ListViewStats {
    // 원본 CreateRowOfKind로 새로 만든 행 수다.
    uint64 rowsCreated = 0;
    // 반납 행 풀에서 다시 쓴 행 수다.
    uint64 rowsReused = 0;
    // Refresh 호출 수다(배치 중이라 미룬 호출도 센다). 항목 수에 비례하는 다시 채우기다.
    uint64 refreshes = 0;
    // RefreshItems 호출 수다(배치 중이라 미룬 호출도 센다). 붙은 행을 키로 남긴다.
    uint64 itemRefreshes = 0;
    // RefreshItems 뒤 같은 키라 다시 묶지 않고 남긴 행 수다.
    uint64 rowsKept = 0;
    // 잰 높이 모드의 행 위치표 다시 만들기 수다(항목 수에 비례 — RebuildTops).
    uint64 topRebuilds = 0;
    // TreeView 펼친 행 목록 다시 만들기 수다(항목 수에 비례 — RebuildHierarchy).
    uint64 hierarchyRebuilds = 0;
};

} // namespace rocks::ui
