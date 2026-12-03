#pragma once

#include <UiFramework/Lists/ListView.h>

namespace rocks::ui {

class ROCKS_UIFRAMEWORK_API TileView final : public ListView {
    ROCKS_UI_ELEMENT(TileView, ListView)

public:
    using ListView::ListView;
    // 기본은 한 줄의 남는 폭을 타일에 나눈다. 고정 폭이면 오른쪽 끝에 여백을 남긴다.
    Result<void> SetTileWidth(float width, bool stretchToFill = true) noexcept;

protected:
    uint32 Columns(float width) const noexcept override;
    float ColumnWidth(float availableWidth, uint32 columns) const noexcept override;

private:
    float tileWidth_ = 96;
    bool stretchToFill_ = true;
};

} // namespace rocks::ui
