#pragma once

#include <AnimationGraph/AnimationValueSlot.h>
#include <AnimationGraph/AnimationValueType.h>
#include <Core/Memory/Allocator.h>
#include <Localization/Text.h>

namespace rocks {

class NamePool;

} // namespace rocks

namespace rocks::editor {

// 도는 그래프의 값 하나를 핀의 툴팁에 보일 글로 바꾼다(Docs/Design/AnimationGraph 26.4절): 실수는
// 소수 셋째 자리까지, 벡터는 성분을 쉼표로 잇고, 이름은 그 글이다. names는 그 그래프의 이름이 든
// pool이다(AnimationGraphProgram::Names). 이름을 찾지 못하면 "None"이다.
//
// 사용 예:
//   MakeAnimationGraphLiveValueText(AnimationValueType::Vec2, AnimationValueSlot::FromFloat(1,
//   0.5f),
//                                   names, allocator);   // "1, 0.5"
Text MakeAnimationGraphLiveValueText(AnimationValueType type, AnimationValueSlot value,
                                     NamePool& names, Allocator& allocator) noexcept;

} // namespace rocks::editor
