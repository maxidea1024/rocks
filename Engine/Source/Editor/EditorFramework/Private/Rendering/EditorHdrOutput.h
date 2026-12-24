#pragma once

namespace rocks::ui {

class UiRenderer;

} // namespace rocks::ui

namespace rocks::editor {

// 에디터 창의 HDR 출력을 설정 render.hdr.*에 맞춘다(Docs/Design/Renderer 51.8.17절). 게임 lane에서
// 프레임마다 부른다. 바뀐 것이 없으면 아무 일도 없다. 실패는 처음 한 번 Warning을 남긴다.
//
// 사용 예:
//   windows.SetFrameUpdate(Delegate<void()>::CreateLambda([&windows]() noexcept {
//       UpdateEditorHdrOutput(windows.Renderer());
//   }));
void UpdateEditorHdrOutput(ui::UiRenderer& renderer) noexcept;

} // namespace rocks::editor
