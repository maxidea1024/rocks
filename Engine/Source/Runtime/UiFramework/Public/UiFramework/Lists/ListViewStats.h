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
    // RefreshItems 뒤 남긴 행 중 순서가 바뀌어 자식 자리를 옮긴 행 수다(떼지 않고 옮긴다 — 초점·
    // 입력 상태가 남는다).
    uint64 rowsMoved = 0;
    // 잰 높이 모드의 위치 누적 트리 다시 만들기 수다(항목 수에 비례 — RebuildTops). 스크롤·새로
    // 잰 높이는 트리를 고칠 뿐 다시 만들지 않는다.
    uint64 topRebuilds = 0;
    // 잰 높이 표(키별)가 커진 수다(새 키를 잴 때 표가 두 배로 자란다 — 할당 하나). 표는 잰 키
    // 수에 비례하고 항목 수와 무관하다(50.6절 — 크기별 할당 비교는 이것을 뺀다). 표에서 키를
    // 지우지 않는다는 전제로 할당 수와 1:1이다(지우면 같은 크기 재해시가 할당만 늘린다). 표에는
    // 상한이 없어 스크롤로 잰 키 수만큼 자란다.
    uint64 heightCacheGrowths = 0;
    // TreeView 펼친 행 목록 다시 만들기 수다(항목 수에 비례 — RebuildHierarchy).
    uint64 hierarchyRebuilds = 0;
};

} // namespace rocks::ui
