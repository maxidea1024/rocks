#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Text/StringView.h>

namespace rocks::editor {

class TransactionHistory;
class TransactionScope;

// 도중에 실패한 편집을 되돌리고 scope를 닫는다. 모두 되돌렸으면 참이다. 하나라도 되돌리지 못했으면
// 까닭을 로그로 남기고 거짓이다. 그때 고친 값과 기록이 남아 사용자가 실행 취소할 수 있다.
//
// 사용 예:
//   TransactionScope scope(history, title);
//   if (auto done = Edit(); !done) {
//       outcome.isPartlyChanged = !RevertScope(history, scope, title);
//   }
bool RevertScope(TransactionHistory& history, TransactionScope& scope, StringView title) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
