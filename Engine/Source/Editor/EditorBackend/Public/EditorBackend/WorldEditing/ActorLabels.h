#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor {

// world에서 겹치지 않는 label을 out에 쓴다(Docs/Design/RocksStrata 36.3절 15 — UE
// FActorLabelUtilities::SetActorLabelUnique·SplitActorLabel). base가 다른 Actor의 보이는
// 이름(label, 비었으면 타입 도구 이름 — Outliner 행과 같다. ignore·파괴 대기 제외, ASCII 대소문자
// 무시)과 겹치지 않으면 그대로다. 겹치면 끝 숫자를 떼어(없으면 1) 그 다음부터 처음 비는
// `<앞부분><숫자>`다. Actor를 한 번 훑는다(O(n)).
//
// 사용 예: "PointLight"가 있으면 "PointLight2", "Light5"가 있으면 "Light6"이다.
//   String label(allocator);
//   if (MakeUniqueActorLabel(world, "PointLight", {}, label)) { ... }
//
// 인자: base는 out을 가리키면 안 된다(먼저 out을 비운다). ignore는 비교에서 뺄 Actor다(이름
// 바꾸기의 자기 자신 — 없으면 빈 handle).
//
// 오류: base가 비었거나 결과가 Actor::MaxLabelBytes를 넘으면 InvalidArgument, Actor·타입을 읽지
// 못하면 그 오류, 할당 실패는 OutOfMemory다(모두 out은 비어 있다). 게임 스레드 전용이다.
ROCKS_EDITORBACKEND_API Result<void>
MakeUniqueActorLabel(World& world, StringView base, ObjectHandle ignore, String& out) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
