#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Object/AssetId.h>

namespace rocks {

// 찾은 입력 아이콘 값이다(InputIconSubsystem::FindIcon — Docs/Design/UiToolkit 51.7절 UG3a 4항).
// 자료 수명에 묶이지 않는 값이고, image는 그림 에셋의 AssetId다(아이콘 자료가 강한 참조로
// 상주시킨다).
//
// 사용 예:
//   auto icon = icons->FindIcon(keys, device, gamepadName);
//   if (icon) { image->SetAssetBrush(ui::UiAssetKey{icon.Value().image.value}); }
struct InputIcon {
    AssetId image;
    Vec2 imageSize{32.0f, 32.0f};
    LinearColor tint{1.0f, 1.0f, 1.0f, 1.0f};
};

} // namespace rocks
