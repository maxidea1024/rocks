#pragma once

#include <Core/Memory/Allocator.h>
#include <Localization/Text.h>

namespace rocks::editor {

// 화면 글에 쓸 실수다. 소수를 늘 셋째 자리까지 쓴다 — 자릿수가 바뀌면 카메라나 포인터를 움직일 때
// 글의 폭이 흔들린다. 서식 인자로는 자릿수를 정할 수 없어 수를 먼저 글로 만든다.
//
// 사용 예:
//   ScreenSizeText.Format({{"Size", ViewportDigits(allocator_, stats.screenSize)}});   // "0.500"
ROCKS_SKELETONVIEW_API Text ViewportDigits(Allocator& allocator, double value) noexcept;

} // namespace rocks::editor
