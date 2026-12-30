#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Inspector/InspectorValueEditors.h>

namespace rocks::editor {

// 배치가 String·Name·Guid 필드 하나에 주는 후보 목록이다(Docs/Design/RocksStrata 29장 ST6d15,
// Guid는 ST6d16). 후보가
// 다른 에셋에 있어 필드의 타입이 후보 함수(Options)로 낼 수 없을 때 쓴다.
// InspectorLayoutBuilder::SetFieldOptions에 넘긴다.
//
// list(필수)는 후보를 out에 둔다(빈 채로 온다). 칸을 만들 때와 펼칠 때마다 부른다. 여러 대상이면
// 모두가 받을 수 있는 것만 내는 것은 배치 주인의 몫이다. 실패하면 칸마다 Warning 한 번이고 지금
// 값만 남는다. label(선택)은 항목마다 보이는 글이다(규칙은 InspectorOptionLabeler). 지금 값이
// 후보에 없으면 맨 앞에 더하므로, 왜 없는지를 적을 수 있다. 비면 값 그대로다. empty는 빈 값 항목을
// 둘지다.
//
// Guid 필드의 후보는 36자 소문자 표준 표기("{}"로 서식한 글)이고 빈 값은 0 Guid다. 이름은 label이
// 준다(없으면 표기 그대로 보인다). 표기가 다르면 지금 값과 맞지 않고, Guid가 아닌 후보를 고르면
// Warning이고 쓰지 않는다.
//
// delegate는 보기가 놓이거나 다시 지어질 때까지 불릴 수 있다. 잡은 상태의 수명은 배치 주인의
// 몫이다. 부르는 동안 객체를 고치거나 보기를 다시 짓지 않는다. UI 스레드 전용이다.
//
// 사용 예:
//   InspectorFieldOptions options;
//   options.list = Delegate<Result<void>(Array<String>&)>::CreateLambda(
//       [view](Array<String>& out) noexcept { return view->ListSockets(out); });
//   options.empty = InspectorEmptyOption::Offered;
//   if (auto set = layout.SetFieldOptions("start.socketName", Move(options)); !set) { return set; }
struct InspectorFieldOptions {
    Delegate<Result<void>(Array<String>& out)> list{};
    InspectorOptionLabeler label{};
    InspectorEmptyOption empty = InspectorEmptyOption::Hidden;
};

} // namespace rocks::editor
