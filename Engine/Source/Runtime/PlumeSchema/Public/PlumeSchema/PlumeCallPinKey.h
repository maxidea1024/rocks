#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <PlumeSchema/PlumeGraphPin.h>

namespace rocks {

class NamePool;

// `Plume.Call` 출력 핀 키를 정한다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.11.3절 핀
// 세부, PUD100). UE 함수는 입력과 출력이 같은 이름일 수 있는데(TransformPosition 2.0 `Position`)
// NodeGraph 핀 키는 노드 안에서 유일하므로, 입력 목록에 같은 이름이 있는 출력의 키는
// "<이름>#Out"이고 아니면 이름 그대로다. 표시 이름은 늘 목록 이름이다. 동적 핀 함수·시험·도구가
// 이 한 규칙을 쓴다(간선을 만들 때 출력 이름으로 키를 짐작하지 않는다). `Plume.Convert`도 같은
// 규칙이다(UE Convert `Vector3f` → `Vector3f` — PUD115).
//
// 사용 예:
//   auto key = PlumeCallOutputPinKey(names, call.inputs.View(), output.name);
//   // call.inputs에 "Position"이 있으면 key == "Position#Out"
//
// 인자: names — 키를 intern할 이름 pool(목록 이름과 같은 pool), inputs — 호출 입력 목록, output —
// 출력 목록 이름. 오류: output이 None이면 InvalidArgument, 이름 글을 읽거나 intern하지 못하면 그
// 오류(OutOfMemory 등). 돌려준 Name은 pool이 살아 있는 동안 쓴다.
ROCKS_PLUMESCHEMA_API Result<Name>
PlumeCallOutputPinKey(NamePool& names, Span<const PlumeGraphPin> inputs, Name output) noexcept;

// 위 규칙의 바탕이다: sharesInputName이면 "<output>#Out", 아니면 output이다. 입력 목록 대신 이미
// 모은 입력 핀으로 겹침을 본 쪽(동적 핀 함수)이 쓴다.
ROCKS_PLUMESCHEMA_API Result<Name> PlumeCallOutputPinKeyFor(NamePool& names, Name output,
                                                            bool sharesInputName) noexcept;

} // namespace rocks
