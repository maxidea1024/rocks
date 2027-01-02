#pragma once

#include "PropertyGridRow.h"

namespace rocks::ui {

class CheckBox;
class ExpanderArrow;
class Frame;
class HorizontalStack;
class MenuAnchor;
class PropertyGridRowIndent;
class PropertyGridRowWarning;
class ResetToDefaultButton;
class Splitter;

// 속성 행이다(Docs/Design/UiToolkit 35.3절 — UE SDetailSingleItemRow). 묶음·속성·배열 머리·배열
// 원소가 이 행이다: [들여쓰기 띠 → 펼침 화살표 → 편집 조건 체크 상자(있을 때) → 이름 → 이름 뒤
// 확장] | 값 칸 | 오른쪽 열(되돌리기). 세 칸은 행 전체를 차지하는 분할 막대이고(들여쓰기·체크
// 상자는 이름 칸 안 — 깊이와 상관없이 열 경계가 같다, UE NameColumnBox) 열 나눔은 격자
// 공유(PropertyGridColumns)다. 경고는 그 아래에 행 전체 폭으로 놓인다(35.21절). 한 행 전체 공장이
// 있으면 이름·값 대신 그것이다. 편집 조건이 꺼졌거나 enabled가 거짓이면 이름·값을 비활성으로 둔다.
// 배열 머리는 값 칸에 "{n} Array element(s)"·더하기·비우기, 원소는 이름 "Index [n]"(Map은 원본 이름
// — 키)과 값 뒤 원소 메뉴(Insert·Delete·Duplicate — Set·Map은 Delete만)를 둔다.
class ROCKS_TOOLELEMENTS_API PropertyGridPropertyRow final : public PropertyGridRow {
    ROCKS_UI_ELEMENT(PropertyGridPropertyRow, PropertyGridRow)

public:
    explicit PropertyGridPropertyRow(Allocator& allocator) noexcept;

    Result<void> Bind(PropertyGrid& grid, const PropertyGrid::Node& node,
                      const TableItem& item) noexcept override;
    void Unbind() noexcept override;
    // 초점이 행을 떠나면 원본에 알린다(PropertyGridSource::OnRowFocusLeft).
    void OnFocusWithinChanged(uint32 user, bool within) noexcept override;
    // 항목 상태(되돌리기 다름·편집 조건·활성·읽기 전용)만 다시 적용한다 — 값 칸은 그대로 둔다
    // (PropertyGrid::UpdateItemStates).
    Result<void> ApplyState(const PropertyGridItem& data) noexcept;
    // 열 나눔이 바뀌었다(분할 막대를 다시 배치한다).
    void ColumnsChanged() noexcept;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Vec2 MeasureForWidth(float width) noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    AccessibleRole GetAccessibleRole() const noexcept override;
    AccessibleState GetAccessibleState() const noexcept override;
    Text DefaultAccessibleText() const noexcept override;

protected:
    // 언어가 바뀌면(또는 처음 측정되면) 묶인 이름 레이블(배열 원소의 "Index")을 먼저 다시 풀고
    // 검색 강조를 다시 건다 — 강조 구간은 보이는 글자의 byte 위치라 다시 셰이핑되면 사라진다.
    void ApplyTextContext(const UiHostServices& host) noexcept override;

public:
    // 시험 접근자다.
    Splitter* Columns() const noexcept;
    ResetToDefaultButton* ResetButton() const noexcept;
    CheckBox* EditCondition() const noexcept;
    TextLabel* NameLabel() const noexcept;
    Element* ValueElement() const noexcept;
    // 값 칸(Enter·F2가 첫 초점을 찾는 곳)이다.
    const SharedPtr<Element>& ValueReference() const noexcept;
    Button* ArrayAddButton() const noexcept;
    Button* ArrayClearButton() const noexcept;
    MenuAnchor* ElementMenu() const noexcept;

private:
    // 들여쓰기 띠·펼침 화살표·편집 조건 체크 상자를 target에 붙인다(묶을 때마다 새로 만든다).
    Result<void> AddLead(PropertyGrid& grid, const PropertyGridItem& data, const TableItem& item,
                         HorizontalStack& target) noexcept;
    // 이름(한 행 전체면 그 요소) 앞 여백이다. AddLead 뒤에 부른다.
    float NameLead(const PropertyGrid& grid) const noexcept;
    Result<SharedPtr<Element>> MakeName(PropertyGrid& grid, const PropertyGridItem& item) noexcept;
    // 경고가 있으면 행 전체 폭의 경고 줄을 단다(PropertyGridItem::nameWarning — 35.21절).
    Result<void> AddWarning(PropertyGrid& grid, const PropertyGridItem& data,
                            uint32 depth) noexcept;
    // 경고 줄의 아이콘이 시작하는 x다.
    float WarningStart() const noexcept;
    // 행 폭이 width일 때 경고 줄의 높이다. 경고가 없으면 0이다.
    float MeasureWarning(float width) noexcept;
    Result<SharedPtr<Element>> MakeValue(PropertyGrid& grid, const PropertyGridItem& item) noexcept;
    Result<SharedPtr<Element>> MakeArrayHeaderValue(PropertyGrid& grid,
                                                    const PropertyGridItem& item) noexcept;
    // 배열 머리의 더하기·비우기 단추를 stack 끝에 둔다(고정 길이가 아닐 때 — 35.14).
    Result<void> AddArrayButtons(PropertyGrid& grid, const PropertyGridItem& item,
                                 HorizontalStack& stack) noexcept;
    Result<SharedPtr<Button>> MakeIconButton(PropertyGrid& grid, VectorImageKey icon,
                                             const Text& toolTip) noexcept;
    Result<SharedPtr<Element>> MakeElementMenu(PropertyGrid& grid,
                                               PropertyGridContainerKind container) noexcept;
    // 검색 강조를 이름 레이블에 건다(강조할 행일 때만). 묶인 이름이면 host의 문맥으로 먼저 푼다
    // (host가 없으면 붙은 뒤 ApplyTextContext가 다시 건다).
    Result<void> ApplyNameHighlight(const UiHostServices* host) noexcept;
    // 이름 칸과 경고 줄에 툴팁을 단다(35.20절). 이름이 줄어들어 있으면 여는 순간 전체 이름을 맨
    // 위에 넣는다. 이름과 도움말이 앞서 단 것과 같으면 그대로 둔다(다시 달면 떠 있는 툴팁이
    // 닫힌다).
    Result<void> SetNameToolTip(const PropertyGridItem& data) noexcept;
    // target의 앞 툴팁을 help와 data의 이름으로 바꾼다(SetNameToolTip이 부른다).
    Result<void> ReplaceNameToolTip(Element& target, const PropertyGridItem& data,
                                    const Text& help) noexcept;
    Result<SharedPtr<Splitter>> MakeColumns(PropertyGrid& grid, const SharedPtr<Element>& name,
                                            const SharedPtr<Element>& value,
                                            const SharedPtr<Element>& right) noexcept;

    SharedPtr<HorizontalStack> stack_;
    SharedPtr<PropertyGridRowIndent> indent_;
    SharedPtr<ExpanderArrow> arrow_;
    SharedPtr<CheckBox> editCondition_;
    // 마지막으로 맞춘 편집 조건이 섞였는지다.
    bool editConditionMixed_ = false;
    SharedPtr<Splitter> columns_;
    SharedPtr<ResetToDefaultButton> reset_;
    SharedPtr<TextLabel> name_;
    // 이름 칸 전체(기본 이름 레이블·원본 이름 공장·배열 원소 "Index [n]")다.
    SharedPtr<Element> nameElement_;
    SharedPtr<PropertyGridRowWarning> warning_;
    // nameElement_와 warning_에 단 툴팁의 이름과 도움말이다. hasNameToolTip_이 거짓이면 아직 달지
    // 않았다.
    Text toolTipName_;
    Text toolTipHelp_;
    bool hasNameToolTip_ = false;
    SharedPtr<Element> value_;
    SharedPtr<Button> arrayAdd_;
    SharedPtr<Button> arrayClear_;
    SharedPtr<MenuAnchor> elementMenu_;
    // 접근성 이름이다(항목 표시 이름 Text — 읽는 쪽이 지금 언어로 푼다).
    Text accessibleName_;
    bool expanded_ = false;
    bool hasChildren_ = false;
    // 이름 레이블에 검색 강조를 거는 행이다(검색이 맞은 행 — 묶을 때 정한다).
    bool highlightName_ = false;
};

} // namespace rocks::ui
