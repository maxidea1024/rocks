#pragma once

#include "ValueEditorSupport.h"

#include <UiFramework/Controls/VectorInputOptions.h>

namespace rocks::editor {

// struct 행 성분 칸들의 편집 상태다(Docs/Design/RocksStrata 29장 ST6b3a 세부 4 — UE
// FMathStructCustomization의 자식 handle 성분). 성분마다 멤버 행 handle(Child)의 숫자 편집을 두고,
// 확정은 그 멤버 Set, 끌기는 그 멤버 끌기다(Transaction 제목은 멤버 행 이름). 값 칸 콜백들이 함께
// 쥔다(SharedPtr). 범위 밖 성분 번호는 무시한다(위젯이 성분 수 안의 번호만 낸다).
struct InspectorComponentEdits {
    InspectorNumericEdit components[ui::MaxVectorComponents];
    uint32 count = 0;

    // members[i]가 성분 i다(최대 MaxVectorComponents). allocator는 콜백의 임시 값 allocator(행
    // allocator)다. 오류: 멤버가 너무 많으면 InvalidArgument, 없는 멤버 NotFound, 숫자가 아닌 멤버
    // TypeMismatch.
    Result<void> Bind(const FieldHandle& parent, Span<const StringView> members,
                      Allocator& allocator) noexcept;

    // 성분 칸 사건들이다(VectorInputBox·RotatorInputBox 콜백이 부른다).
    void BeginDrag(uint32 component) noexcept;
    void Changed(uint32 component, double number) noexcept;
    void Committed(uint32 component, double number) noexcept;
    void DragEnd(uint32 component, double number) noexcept;
};

} // namespace rocks::editor
