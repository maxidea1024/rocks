#pragma once

#include <Core/Text/StringView.h>

namespace sandbox {

// 렌더러 self-test의 장면을 골라 그린다(Sandbox --self-test-scenes=<이름,이름...>,
// Renderer 22.11절). 전체는 몇 시간이 걸리므로 고친 장면만 다시 볼 때 쓴다. 이름은 소스의 "장면 XX"
// 표기(대문자)다. 다른 장면 안에서 함께 그리는 장면은 바깥 장면의 이름으로 고른다(예: TH는 G).
//
// 사용 예:
//   if (!SelectMaterialScenes("RS,PA")) { return Usage(); }
//   if (MaterialSceneSelected("RS")) { ... }

// 쉼표로 나눈 이름 목록을 고른다. 비었거나 대문자와 쉼표가 아닌 글자가 있으면 거짓이고 고른 것은
// 그대로다. 목록은 프로세스가 끝날 때까지 살아야 한다(명령줄 인자).
bool SelectMaterialScenes(rocks::StringView names) noexcept;

// 장면을 고른 실행인가다. 그러면 머티리얼 장면이 아닌 검사는 하지 않는다.
bool SelectsMaterialScenes() noexcept;

// 고르지 않은 실행이거나 name을 골랐는가다.
bool MaterialSceneSelected(rocks::StringView name) noexcept;

} // namespace sandbox
