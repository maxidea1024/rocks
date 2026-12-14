#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// Element 흐름 방향 계산값 cache의 세대다(Docs/Design/UiToolkit 47.3.2절). 흐름 방향을 바꿀 수 있는
// 일(선호 변경·부모 바뀜·culture 방향·문화 따르기 설정)마다 올린다. 0은 cache 없음이라 1부터
// 시작한다. UI 스레드 전용이다.
uint32 CurrentFlowDirectionRevision() noexcept;
void AdvanceFlowDirectionRevision() noexcept;

} // namespace rocks::ui
