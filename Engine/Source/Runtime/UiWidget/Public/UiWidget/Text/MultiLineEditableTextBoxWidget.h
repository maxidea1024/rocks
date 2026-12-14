#pragma once

#include <UiWidget/Text/MultiLineEditableTextWidget.h>

namespace rocks::ui {

// 여러 줄을 편집할 수 있는 입력 상자다. 포커스를 잃으면 원문 전체를 확정한다. 기반이 숨긴
// errorText를 Inspector에 다시 보인다(EditorMetadata 2.12절).
ROCKS_CLASS(ShowFields = "errorText")
class ROCKS_UIWIDGET_API MultiLineEditableTextBoxWidget final : public MultiLineEditableTextWidget {
    ROCKS_GENERATED_BODY()
public:
    explicit MultiLineEditableTextBoxWidget(Allocator& allocator) noexcept;

protected:
    bool HasBox() const noexcept override;
};

} // namespace rocks::ui
