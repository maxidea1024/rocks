#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 묶음 moved를 target의 바로 위(isAbove)나 바로 아래로 옮긴 차례를 order에
// 쓴다(Docs/Design/MaterialEditor MED115). shown은 지금 보이는 묶음의 차례이고 이름 없는 묶음은 뺀
// 것이다. order에 없던 보이는 묶음은 지금 자리대로 적는다. 그래서 옮긴 뒤에도 나머지는 제자리다.
// 보이지 않는 이름(함수의 묶음, 지운 묶음)은 남는다. moved 안의 묶음("moved|이름")도 함께
// 옮긴다. 대소문자를 가리지 않는다.
//
// 바꿨으면 참이다. 이미 그 자리이거나, 같은 묶음이나 그 안의 묶음이거나, 보이지 않는 묶음이면
// 거짓이고 order는 그대로다. 오류: 할당 실패(order는 그대로다).
//
// 사용 예:
//   auto moved = MoveMaterialParameterGroup(shown.View(), "Wear", "Color", true,
//                                           material.parameterGroups);
Result<bool> MoveMaterialParameterGroup(Span<const StringView> shown, StringView moved,
                                        StringView target, bool isAbove,
                                        Array<String>& order) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
