#pragma once

#include <Core/Error.h>
#include <Object/EditObjects.h>

namespace rocks::editor {

// undo·redo·Cancel 적용 결과다(15.5절 — 대상별 실패·건너뜀·기록 불완전을 결과로 알린다).
struct TransactionOutcome {
    // 객체별 적용 결과(ApplyUndo — written·failed·firstError)다.
    EditOutcome objects;
    // 앞 방향에서 되쓰이지 않아 이번 방향에서 건너뛴 대상 수다(교환 상태).
    usize skipped = 0;
    // 되살린 객체의 지금 형에 맞지 않아 버린 필드 기록 수다(객체가 없는 동안 Sparks reload가 필드를
    // 지우거나 형을 바꿨다 — 15.13절 3).
    usize droppedFields = 0;
    // 기록하지 못한 변경이 있어 그 부분은 되쓰지 않았다.
    bool incomplete = false;
    // 구조 단계 결과다(17.11절 ST4c3b — 적용한 수, 첫 단계를 쓴 뒤 실패한 수와 첫 오류).
    usize structuralApplied = 0;
    usize structuralFailed = 0;
    ErrorCode structuralError = ErrorCode::None;
    // 구조 단계가 되살렸지만 native 편집 데이터를 읽지 못한 항목 수와 첫 오류다(Docs/Design/
    // RocksStrata/40-PeerRequests.ko.md 40.6절 3 — 구조 실패가 아니다: 객체는 있고 native 상태만
    // 형이 정한 빈 상태, 원인은 Error 로그).
    usize nativeDataFailed = 0;
    ErrorCode nativeDataError = ErrorCode::None;
};

} // namespace rocks::editor
