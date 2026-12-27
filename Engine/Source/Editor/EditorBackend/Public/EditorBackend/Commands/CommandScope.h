#pragma once

#include <EditorBackend/Commands/CommandTypes.h>

namespace rocks::editor {

class EditCommands;

// 여러 명령을 묶은 범위를 닫는다: last가 성공이면 End, 아니면 Cancel이다. 닫기가 실패하면 그 결과,
// 아니면 last에 닫은 revision을 싣는다. 바깥 범위가 열려 있으면 Cancel 대신 End로 닫고 last를
// 돌려준다(바깥 범위를 연 쪽이 그 실패를 보고 전체를 취소한다). Cancel이 안 되면(진행 중 끌기·적용
// 중 — Busy) 앞 대상의 바뀜은 남으므로 Error를 남기고 End로 닫는다(범위가 열린 채 남으면 뒤 명령이
// 모두 그 안에 들어간다). action은 로그에 쓸 영어 동사구다.
//
// 사용 예:
//   const CommandResult begun = commands.BeginTransaction(header, "Attach Components");
//   ...
//   return FinishCommandScope(commands, header.document, begun.transactionId, last, "attach");
//
// 소유 스레드 전용이다.
ROCKS_EDITORBACKEND_API CommandResult FinishCommandScope(EditCommands& commands,
                                                         DocumentId document, uint64 transactionId,
                                                         CommandResult last,
                                                         StringView action) noexcept;

} // namespace rocks::editor
