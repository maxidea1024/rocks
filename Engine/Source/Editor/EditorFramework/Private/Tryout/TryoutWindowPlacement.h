#pragma once

#include <Core/Math/Rect.h>
#include <Core/Math/IntVector.h>

namespace rocks::editor {

struct TryoutPlaySettings;

// 새 Tryout 창의 게임 화면이 놓였던 자리다. 물리 픽셀이고 position은 바탕 화면 좌표다.
struct TryoutWindowPlacement {
    IntVec2 size{};
    IntVec2 position{};
};

// 창에서 게임 화면을 뺀 둘레(제목 막대와 테두리)다. 물리 픽셀이다.
struct TryoutWindowFrame {
    // 왼쪽과 위다.
    IntVec2 leading{};
    // 오른쪽과 아래다.
    IntVec2 trailing{};
};

// 설정에 적힌 자리가 가운데를 뜻하는지다: 늘 가운데이거나 자리가 (-1, -1)이다.
bool IsTryoutWindowCentered(const TryoutPlaySettings& settings) noexcept;

// 새 창의 게임 화면이 놓일 자리다(Docs/Design/RocksStrata 53.5c절 — UE CreatePIEWindow·
// SaneWindowPlacement). work는 창을 열 모니터의 작업 영역(바탕 화면 좌표)이고, visible은 적힌
// 자리가 어느 모니터의 작업 영역 안인지다.
// - 크기가 0 이하인 축은 작업 영역의 4분의 3이다.
// - 가운데이거나 적힌 자리가 화면 밖이면 창 전체를 작업 영역 가운데에 놓고, 넘치는 축은 줄인다.
// - 그 밖에는 적힌 자리 그대로다.
//
// 사용 예:
//   const TryoutWindowPlacement place = PlaceTryoutWindow(settings, work, frame, onScreen);
//   desc.desktopPosition = place.position - frame.leading;
TryoutWindowPlacement PlaceTryoutWindow(const TryoutPlaySettings& settings, const IntRect& work,
                                        const TryoutWindowFrame& frame, bool visible) noexcept;

} // namespace rocks::editor
