#pragma once

#include <UiWidget/Text/EditableTextWidget.h>

namespace rocks::ui {

// 배경과 안쪽 여백을 가진 한 줄 입력란이다. 검색어나 이름을 받을 때 쓴다. 기반이 숨긴 errorText를
// Inspector에 다시 보인다(EditorMetadata 2.12절).
ROCKS_CLASS(ShowFields = "errorText")
class ROCKS_UIWIDGET_API EditableTextBoxWidget final : public EditableTextWidget {
    ROCKS_GENERATED_BODY()
public:
    explicit EditableTextBoxWidget(Allocator& allocator) noexcept;

protected:
    bool HasBox() const noexcept override;
};

} // namespace rocks::ui
