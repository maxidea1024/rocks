#pragma once

#include <Core/Memory/Allocator.h>

namespace rocks::ui {

class UiWindowSet;

} // namespace rocks::ui

namespace rocks::editor {

class ShellSceneRendering;

// 셸 장면 렌더 self-test다(Docs/Design/RocksStrata 37.5절·37.10절 5 — ST9b1). Thread lane에서 장면
// 렌더러가 열린 셸이 시험 입구로 기하 없는 안개 장면을 64×64 렌더 타깃에 그린다. 프레임마다 안개
// 색(빨강·초록·파랑 우세)을 바꾸고, Step 한 번(그리기 앞 갱신이 장면 프레임을 보낸다) 뒤 타깃
// 캡처의 가운데 픽셀이 이번 색 채널 우세인지 본다(지연 0 — 명시 gate는 캡처의 lane 마커). 96×48로
// 리사이즈한 프레임의 캡처는 새 크기·이번 색이다. 시험 장면을 빼고 타깃을 놓으면 남은 타깃이 처음
// 수로 돌아오고 보낸 장면 프레임은 다섯이다. 실패한 검사마다 Error 로그를 남기고 거짓이다.
// allocator는 캡처 버퍼를 잡는다.
bool RunSceneRenderingSelfTest(Allocator& allocator, ui::UiWindowSet& windows,
                               ShellSceneRendering& scenes) noexcept;

} // namespace rocks::editor
