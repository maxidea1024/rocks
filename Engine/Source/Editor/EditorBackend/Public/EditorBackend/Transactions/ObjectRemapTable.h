#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <EditorBackend/Transactions/ObjectRemap.h>

namespace rocks::editor {

// reload remap의 조회 표다(Docs/Design/RocksStrata/15-Transactions.ko.md 15.13절 3·4 —
// TransactionHistory::RemapObjects가 만들어 구조 단계 StructuralStep::RemapObjects에 넘긴다).
// pairs는 from으로, ended는 handle로 정렬해 쥐고 조회는 이진 탐색이다. 만든 뒤에는 기록부가 끝난
// 것을 더할 때(AddEnded)만 바뀐다.
//
// 사용 예(구조 단계):
//   if (table.IsEnded(root)) { return Result<void>::Failure(ErrorCode::Destroyed); }
//   root = table.Map(root);
class ROCKS_EDITORBACKEND_API ObjectRemapTable {
public:
    explicit ObjectRemapTable(Allocator& allocator) noexcept;

    ObjectRemapTable(const ObjectRemapTable&) = delete;
    ObjectRemapTable& operator=(const ObjectRemapTable&) = delete;

    // input을 검사해 표를 만든다(앞 내용은 버린다). 오류: pairs의 from·to가 null, from 중복, to
    // 중복, to가 from 집합에 있음, from이 ended에도 있음, to가 ended에도 있음, ended에 null이면
    // InvalidArgument, 할당 실패 OutOfMemory(둘 다 표는 앞 그대로다).
    Result<void> Build(const ObjectRemapInput& input) noexcept;

    // 기록에서 뺄 항목의 노드를 끝난 것으로 더한다. null, pairs의 from이나 to, 이미 끝난 것은
    // 건너뛴다. 돌려주는 값은 더한 수다. 오류: 할당 실패(표는 앞 그대로다).
    Result<usize> AddEnded(Span<const ObjectHandle> handles) noexcept;

    // old가 pairs의 from이면 그 to, 아니면 null이다.
    ObjectHandle Fresh(ObjectHandle old) const noexcept;

    // handle이 ended인지다(pairs의 from은 ended가 아니다).
    bool IsEnded(ObjectHandle handle) const noexcept;

    // pairs의 from이면 to, ended면 null, 아니면 handle 그대로다.
    ObjectHandle Map(ObjectHandle handle) const noexcept;

    // type이 새 revision을 등록한 형인지다.
    bool IsRevised(TypeId type) const noexcept;

    bool HasRevisedTypes() const noexcept {
        return !revised_.IsEmpty();
    }

    bool IsEmpty() const noexcept {
        return pairs_.IsEmpty() && ended_.IsEmpty() && revised_.IsEmpty();
    }

private:
    Array<ObjectReplacement> pairs_;
    Array<ObjectHandle> ended_;
    Array<TypeId> revised_;
};

} // namespace rocks::editor
