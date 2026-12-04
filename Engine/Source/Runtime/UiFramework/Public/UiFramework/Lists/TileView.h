#pragma once

#include <UiFramework/Lists/ListView.h>

namespace rocks::ui {

class ROCKS_UIFRAMEWORK_API TileView final : public ListView {
    ROCKS_UI_ELEMENT(TileView, ListView)

public:
    using ListView::ListView;
    // 타일 폭이다. stretchToFill이 참(기본 — UE STileView)이면 한 줄에 들어가는 타일 수로 남는 폭을
    // 나눠 타일을 늘리고, 거짓이면 이 폭 그대로 두고 오른쪽 끝에 여백을 남긴다(Content Browser 타일
    // 크기 고정). 폭이 양의 유한수가 아니면 InvalidArgument다.
    //
    // 사용 예:
    //   (void)tiles.SetTileWidth(96.0f, /*stretchToFill*/ false);
    Result<void> SetTileWidth(float width, bool stretchToFill = true) noexcept;

protected:
    uint32 Columns(float width) const noexcept override;
    float ColumnWidth(float availableWidth, uint32 columns) const noexcept override;

private:
    float tileWidth_ = 96;
    bool stretchToFill_ = true;
};

} // namespace rocks::ui
