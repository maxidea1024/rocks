#pragma once

#include <Core/Containers/Array.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/Transactions/StructuralStep.h>

namespace rocks::editor::detail {

// 선택 변경 기록이다(Docs/Design/RocksStrata/18-SelectionAndCommands/ 18.4절): 앞·뒤 목록
// 전체(순서 복원)를 갖고 적용 방향의 목록으로 선택을 바꾼다. 내용이 아니고(ChangesContent 거짓 —
// revision을 올리지 않는다) 객체를 붙잡지 않는다(TouchesObjects·Covers 거짓). 선택이 바뀌었으면
// 바꾼 수 1을 내 기록부의 쓴 것 판정에 든다. 문서를 닫으면 집합을 뗀다(DetachFrom — 19장
// 19.5절): 그 뒤 적용은 아무것도 하지 않고 HasEffect가 거짓이다.
class SelectionStep final : public StructuralStep {
public:
    SelectionStep(Allocator& allocator, SelectionSet& selection) noexcept;
    ~SelectionStep() override;

    // 앞·뒤 목록을 둔다. 오류: 할당 실패 OutOfMemory.
    Result<void> Init(Span<const ObjectHandle> before, Span<const ObjectHandle> after) noexcept;

    // 같은 Transaction의 다음 변경을 합친다(뒤 목록을 바꾼다 — 18.4절 기록 4항). 오류: 할당 실패
    // OutOfMemory(그대로다).
    Result<void> SetAfter(Span<const ObjectHandle> after) noexcept;

    Result<void> CheckApply() const noexcept override;
    Result<void> Apply(bool toRedoSide) noexcept override;
    usize AppendChanged(Array<ObjectHandle>& revived,
                        Array<ObjectHandle>& removed) const noexcept override;
    bool Covers(ObjectHandle handle) const noexcept override;

    bool ChangesContent() const noexcept override {
        return false;
    }

    bool TouchesObjects() const noexcept override {
        return false;
    }

    // 주인은 선택 집합(const SelectionSet*)이다.
    bool DetachFrom(const void* owner) noexcept override;

    // 앞·뒤 목록의 handle을 바꾸고 ended를 뺀다(15장 15.13절 4 — 선택은 내용이 아니라 Destroyed를
    // 내지 않는다). 할당하지 않는다.
    Result<bool> RemapObjects(const ObjectRemapTable& table) noexcept override;

    bool HasEffect() const noexcept override {
        return selection_ != nullptr;
    }

    usize BoxCount() const noexcept override {
        return 1;
    }

    usize SnapshotBytes() const noexcept override;

private:
    // 바꿀 선택 집합이다(뗐으면 null).
    SelectionSet* selection_;
    Array<ObjectHandle> before_;
    Array<ObjectHandle> after_;
    // 지금 앞 목록 쪽인지다(undo 방향 적용 뒤 참 — 기록 직후는 뒤 목록 쪽).
    bool redoSide_ = false;
    // 마지막 Apply가 선택을 바꿨는지다.
    bool changed_ = false;
};

} // namespace rocks::editor::detail
