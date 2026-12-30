#pragma once

#include <Base/Guid.h>

namespace rocks::ui {

// UI가 그리는 에셋(텍스처·머티리얼)의 키다(Docs/Design/UiToolkit 41.16절 1항 — UE
// FSlateBrush::ResourceObject 자리). 값은 에셋 id(AssetId)와 같은 Guid이고, UiCore는 에셋 모듈을
// 모르므로 변환은 에셋을 아는 층(UiWidget·UiWorld)이 한다. 0 Guid는 키 없음이다.
//
// 사용 예:
//   image->SetAssetBrush(ui::UiAssetKey{assetId.value});
struct UiAssetKey {
    Guid id;

    constexpr bool IsNull() const noexcept {
        return id.high == 0 && id.low == 0;
    }

    friend constexpr bool operator==(const UiAssetKey&, const UiAssetKey&) noexcept = default;
};

} // namespace rocks::ui
