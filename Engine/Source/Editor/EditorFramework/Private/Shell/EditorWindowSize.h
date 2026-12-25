#pragma once

#include <Core/Math/Vector2.h>
#include <PlatformWindow/Window.h>

namespace rocks::editor {

// 작업 영역(픽셀)의 65%를 배율로 나눈 논리 크기다(UE MainFrameModule.cpp CenterScale). 소수는
// 버린다.
Vec2 EditorWindowSizeFor(const IntRect& workArea, float dpiScale) noexcept;

// 에셋 편집기 창과 설정 창의 첫 크기(논리 픽셀)다. window가 놓인 모니터의 작업 영역으로 정한다.
// 작업 영역을 모르는 창(시험용 창)은 PanelDefaultWindowSize다. OS가 답하지 못해도 같고 Warning을
// 남긴다.
Vec2 EditorWindowSize(const platform::Window& window) noexcept;

} // namespace rocks::editor
