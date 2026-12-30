#pragma once

#include <EditorBackend/Commands/CommandTypes.h>
#include <NodeGraph/GraphCommand.h>

namespace rocks::editor {

// 그래프 화면 모델의 편집 결과다(Docs/Design/NodeGraph 11.4절 NG5a). 상태는 에디터 명령과 같다
// (CommandStatus — 독립 mutator 모델은 Conflict를 내지 않는다). 거부는 issue(예: 명령 검증 실패
// DocumentRule — failure에 명령 번호·사유, 통지 콜백 안·bracket 중 Busy, 읽기 전용 ReadOnly, 열린
// bracket이 아님 TransactionMismatch, 되돌릴 것 없음 NoHistory)와 원인 오류를 싣는다. 실패는
// error다. 빈 결과(바꾼 것 없음)도 성공이다.
//
// 사용 예:
//   const GraphEditResult done = model.Execute(list, title);
//   if (done.status == CommandStatus::Rejected && done.issue == CommandIssue::DocumentRule) {
//       ShowReason(done.failure);
//   }
struct GraphEditResult {
    CommandStatus status = CommandStatus::Success;
    CommandIssue issue = CommandIssue::None;
    ErrorCode error = ErrorCode::None;
    nodegraph::GraphCommandFailure failure{};

    bool IsSuccess() const noexcept {
        return status == CommandStatus::Success;
    }
};

} // namespace rocks::editor
