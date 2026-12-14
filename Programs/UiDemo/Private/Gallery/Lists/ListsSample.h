#pragma once

#include "ColumnSource.h"
#include "ColumnTable.h"
#include "NumberItems.h"
#include "NumberSource.h"

#include "../GalleryParts.h"

#include <UiFramework/Controls/ComboBox.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Lists/TileView.h>
#include <UiFramework/Lists/TreeView.h>

namespace rocks::ui::gallery {

// 숫자 보기 수다(목록·타일·트리).
inline constexpr usize ListsViewCount = 3;

// Lists 탭의 견본 상태다(Docs/Design/UiToolkit 39.2절 — UE "List Widgets" SListGalleryWidget).
// 원본· 보기·설정 부품을 쥐고, 설정은 세 보기(목록·타일·트리)에 함께 간다. self-test가 이 상태로
// 동작을 본다.
struct ListsSample {
    explicit ListsSample(Allocator& allocator) noexcept : numbers(allocator), table(allocator) {
    }

    NumberItems numbers;
    ColumnTable table;
    SharedPtr<NumberSource> listSource;
    SharedPtr<NumberSource> tileSource;
    SharedPtr<NumberSource> treeSource;
    SharedPtr<ListView> list;
    SharedPtr<TileView> tiles;
    SharedPtr<TreeView> tree;
    SharedPtr<HeaderRow> header;
    SharedPtr<ColumnSource> columnSource;
    SharedPtr<ListView> columns;
    SharedPtr<Button> add;
    SharedPtr<Button> remove;
    SharedPtr<Button> scrollToLast;
    SharedPtr<Button> scrollToStart;
    SharedPtr<Button> scrollToEnd;
    SharedPtr<ComboBox> selection;
    SharedPtr<ComboBox> alignment;
    SharedPtr<ComboBox> wheel;
    SharedPtr<CheckBox> selectOnNavigation;
    SharedPtr<CheckBox> selectOnSpace;
    SharedPtr<CheckBox> alwaysShowBar;
    SharedPtr<CheckBox> overlayBar;
    SharedPtr<CheckBox> showBar;
    SharedPtr<TextLabel> status;

    SharedPtr<Button> expandAll;
    SharedPtr<Button> collapseAll;

    // 세 숫자 보기다(설정을 함께 적용한다).
    usize ViewCount() const noexcept;
    ListView* ViewAt(usize index) const noexcept;
    // 원본이 바뀐 뒤 세 보기를 다시 채운다.
    void RefreshViews() noexcept;
};

} // namespace rocks::ui::gallery
