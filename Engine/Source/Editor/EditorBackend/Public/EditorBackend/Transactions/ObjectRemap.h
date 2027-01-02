#pragma once

#include <Core/Containers/Span.h>
#include <Meta/TypeSchema.h>
#include <Object/EditObjects.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

// reload remap의 입력이다(Docs/Design/RocksStrata/15-Transactions.ko.md 15.13절 1 — Sparks 저장
// compile 뒤 레벨 편집 World 적용). pairs는 R3 재생성이 끝낸 옛 객체(from)와 같은 정체의 새
// 객체(to)이고(코어 ObjectReplacement — ReplaceReferences와 같은 형), ended는 짝 없이 끝난
// 객체(의도한 버림 포함), revisedTypes는 새 TypeSchema revision을 등록한 형이다(R2 제자리 교체는
// handle이 같고 형만 바뀐다). 셸이 Sparks의 변경 모으기(ScriptRuntime 32.113절
// DrainEditChanges)에서 복사 없이 만든다(EditorBackend는 ScriptRuntime에 의존하지 않는다). view는
// 부르는 동안만 유효하면 된다.
//
// 사용 예:
//   const ObjectRemapInput input{changes.pairs, changes.ended, changes.revisedTypes};
//   auto remapped = history.RemapObjects(input);
struct ObjectRemapInput {
    Span<const ObjectReplacement> pairs;
    Span<const ObjectHandle> ended;
    Span<const TypeId> revisedTypes;

    bool IsEmpty() const noexcept {
        return pairs.IsEmpty() && ended.IsEmpty() && revisedTypes.IsEmpty();
    }
};

// reload remap의 결과다(15.13절 1): replaced는 값 기록에서 바꾼 handle 자리 수(대상 객체와 참조
// 기록·상자 안 weak — 구조·선택 단계의 자리는 세지 않는다), rebound는 다시 묶은 필드 기록 수(지금
// 형의 같은 필드에 그대로 묶인 것도 센다), clearedReferences는 끝난 객체라 null로 바꾼 참조 수,
// droppedFields는 버린 필드 기록 수, droppedTargets는 끝난 객체라 뺀 값 대상 수, droppedEntries는
// 이을 수 없어 뺀 구조 항목(만들기·지우기·부착·루트) 수,
// droppedTransactions는 비어 뺀 Transaction 수, reset은 기록부를 비웠는지다(구간 끝에 비운다).
struct ObjectRemapOutcome {
    usize replaced = 0;
    usize rebound = 0;
    usize clearedReferences = 0;
    usize droppedFields = 0;
    usize droppedTargets = 0;
    usize droppedEntries = 0;
    usize droppedTransactions = 0;
    bool reset = false;
};

} // namespace rocks::editor
