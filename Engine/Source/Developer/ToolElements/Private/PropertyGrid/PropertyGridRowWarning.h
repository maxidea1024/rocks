#pragma once

#include <Localization/Text.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class Frame;
class PropertyGrid;
class PropertyGridRowIndent;
class TextLabel;
struct PropertyGridItem;

// 속성 행의 열 아래에 행 전체 폭으로 놓이는 경고 줄이다(Docs/Design/UiToolkit 35.21절): 아이콘과
// 색 글자, 행에서 이어지는 들여쓰기 띠. 글이 폭을 넘으면 줄을 바꾼다. 누름은 처리하지 않아 행으로
// 올라간다.
class PropertyGridRowWarning final : public Element {
    ROCKS_UI_ELEMENT(PropertyGridRowWarning, Element)

public:
    explicit PropertyGridRowWarning(Allocator& allocator) noexcept;

    // item의 nameWarning으로 부품을 만든다(한 번만 부른다). depth는 행의 깊이다.
    Result<void> Initialize(PropertyGrid& grid, const PropertyGridItem& item,
                            uint32 depth) noexcept;
    // 아이콘이 시작하는 x다(행 왼쪽부터 — 이름이 시작하는 자리).
    void SetContentStart(float start) noexcept;
    // 아이콘과 글의 흐림이다. 들여쓰기 띠는 행의 바탕이라 흐려지지 않는다.
    Result<void> SetContentOpacity(float opacity) noexcept;
    // 원하는 폭은 아이콘이 시작하는 자리부터의 내용 폭이다(SetContentStart의 자리는 들지 않는다).
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Vec2 MeasureForWidth(float width) noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;

private:
    // 아이콘 왼쪽부터 글 왼쪽까지의 거리다.
    float TextOffset() const noexcept;
    // 행 폭이 width일 때 글이 쓰는 폭이다.
    float TextWidth(float width) const noexcept;
    float HeightForText(float textHeight) const noexcept;

    SharedPtr<PropertyGridRowIndent> indent_;
    SharedPtr<Frame> icon_;
    SharedPtr<TextLabel> label_;
    float contentStart_ = 0;
    float iconGap_ = 0;
    Vec4 padding_{};
};

} // namespace rocks::ui
