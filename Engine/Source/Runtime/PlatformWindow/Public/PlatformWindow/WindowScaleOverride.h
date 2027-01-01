#pragma once

namespace rocks::platform {

// 모든 창이 이 배율의 모니터에 있는 것처럼 연다. 배율이 100%인 컴퓨터에서 150%나 200%의 화면을
// 확인하는 시험용이다. 새 창의 크기, Window::DpiScale, 커서와 아이콘의 크기가 따른다. 글자는 늘린
// 그림이 아니라 그 배율로 새로 그려진다. OS가 그리는 테두리는 모니터의 배율 그대로다. 0이면 다시
// 모니터의 배율이다. Windows의 창만 따른다.
//
// 창을 만드는 스레드에서 첫 창을 만들기 전에 부른다.
//
// 사용 예:
//   platform::SetWindowScaleOverride(1.5f); // 배율 150%
ROCKS_PLATFORMWINDOW_API void SetWindowScaleOverride(float scale) noexcept;
ROCKS_PLATFORMWINDOW_API float WindowScaleOverride() noexcept;

} // namespace rocks::platform
