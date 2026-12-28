#pragma once

#include <Core/Containers/Array.h>
#include <Core/Guid.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>

namespace rocks::editor {

class InspectorSource;

// 버튼 하나다. title은 실행 취소 기록의 제목이 되는 버튼 글 원문이다.
struct InspectorButton {
    Guid function{};
    Text label{};
    Text toolTip{};
    String title;
};

// 세부 패널의 버튼 줄 하나다(Docs/Design/ScriptRuntime/55-EI13.ko.md "EI13b3 상세" — UE
// CallInEditor 함수의 WrapBox). 범주 하나의 버튼들이다. 원본의 행 기록이 쥐고, 버튼 요소는 약하게
// 가리킨다. 그래서 원본이 다시 짓거나 사라진 뒤에 남은 버튼은 눌러도 아무 일도 하지 않는다.
struct InspectorButtonRow {
    explicit InspectorButtonRow(Allocator& allocator) noexcept : items(allocator) {
    }

    InspectorSource* source = nullptr;
    // 누를 대상 묶음이다(0은 보기 대상 — InspectorNode::group과 같다).
    uint32 group = 0;
    InspectorRowUi ui{};
    Array<InspectorButton> items;
};

// 줄의 요소를 만든다: 버튼들을 놓고 폭이 모자라면 다음 줄로 넘긴다. 오류: 셰이퍼가 없으면
// InvalidArgument, 할당 실패.
Result<SharedPtr<ui::Element>>
MakeInspectorButtonRow(Allocator& allocator, const SharedPtr<InspectorButtonRow>& row) noexcept;

} // namespace rocks::editor
