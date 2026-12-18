#pragma once

#include <UiWidget/Lists/ListViewWidget.h>

namespace rocks::ui {

// 목록 데이터를 같은 너비의 타일로 배치한다. 화면 너비가 바뀌면 열 수를 다시 계산한다.
ROCKS_CLASS()
class ROCKS_UIWIDGET_API TileViewWidget final : public ListViewWidget {
    ROCKS_GENERATED_BODY()
public:
    explicit TileViewWidget(Allocator& allocator) noexcept;
    // 타일 폭과 남는 폭 나누기다(TileView::SetTileWidth — stretchToFill 거짓이면 폭 고정, 오른쪽에
    // 여백). 폭이 양의 유한수가 아니면 InvalidArgument이고 그대로다.
    Result<void> SetTileWidth(float width, bool stretchToFill = true) noexcept;

protected:
    Result<SharedPtr<Element>>
    CreateView(Allocator& allocator, const SharedRef<TableRowSource>& source) noexcept override;
    void ApplyProperties(Element& element, PropertyApplyReport& report) noexcept override;
    // 여러 열 배치라 잰 줄 높이를 받지 않는다(TileView는 Measured 배치를 InvalidArgument로 거절).
    bool SupportsMeasuredRows() const noexcept override;

private:
    ROCKS_PROPERTY(ReadOnly, Name = "tileWidth", Edit, Category = "List Entries",
                   DisplayName = "Entry Width", Min = 0, ExclusiveMin)
    float tileWidth_ = 96;
    ROCKS_PROPERTY(ReadOnly, Name = "stretchToFill", Edit, Category = "List Entries",
                   Help = "Shares the width left over in a row among its tiles.")
    bool stretchToFill_ = true;
};

} // namespace rocks::ui
