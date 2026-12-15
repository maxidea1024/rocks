#pragma once

namespace rocks::ui {

// clipping이 ClipToBoundsWithoutIntersecting인 요소가 하나라도 살아 있는가(Docs/Design/UiToolkit
// 48.2.4절). 없으면 hit 판정 두 경로가 자르는 요소의 clip 밖 하위 트리를 버린다(culling) — 그
// 아래에 clip 밖에서 그려지거나 맞을 요소가 없다. Element의 SetClipping·소멸이 수를 갱신한다.
bool AnyElementClipsWithoutIntersecting() noexcept;

} // namespace rocks::ui
