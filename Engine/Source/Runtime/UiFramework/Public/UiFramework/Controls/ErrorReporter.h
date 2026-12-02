#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Localization/Text.h>

namespace rocks::ui {

class Element;

// 오류 글자를 보이는 부품의 공통 인터페이스다(Docs/Design/UiToolkit 31.2절 — UE
// IErrorReportingWidget). InlineErrorText·ErrorHint가 구현하고, EditableTextBox·SuggestionTextBox가
// 내장 오류 팝업 대신 이것에 알린다. 빈 Text(또는 빈 원문)는 지우기다.
class ErrorReporter {
public:
    virtual ~ErrorReporter() noexcept = default;

    // 오류를 보인다(빈 Text면 지운다). 셰이핑·할당 실패는 그 오류이고 이전 오류를 그대로 둔다.
    virtual Result<void> SetError(const Text& message) noexcept = 0;
    virtual bool HasError() const noexcept = 0;
    // 화면에 둘 요소다(호출자가 배치 트리에 넣는다).
    virtual SharedPtr<Element> AsElement() noexcept = 0;
};

} // namespace rocks::ui
