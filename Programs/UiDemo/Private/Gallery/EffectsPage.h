#pragma once

#include "AssetBrushRows.h"
#include "GalleryGrid.h"
#include "UiMaterialRows.h"

#include <Core/Memory/UniquePtr.h>

// 표면·캐시·흐림 탭이다(Docs/Design/UiToolkit 16.2절 Effects). 오프스크린 표면을 쓰는 부품을
// 보인다: 배경 흐림(강도 슬라이더, 저품질 대체 brush), 리테이너(그린 결과 보관·effect tint), 캐시
// 영역, 장면 텍스처 위에 UI를 올린 Viewport, UI 머티리얼(41.15절 b7b1), 에셋 brush(41.16절 10항).
// 색 버퍼 복사 (PostBufferUpdate)는 복사한 버퍼를 쓰는 쪽이 있어야 보여서 16.10절에 둔다.
namespace rocks::ui::gallery {

struct EffectsPage {
    SharedPtr<Element> root;
    UniquePtr<GalleryGrid> grid;
    UniquePtr<UiMaterialSample> materials;
    UniquePtr<AssetBrushSample> assets;
};

// host는 UI Material 트랙 견본의 Widget 층이다(탭보다 오래 산다).
Result<EffectsPage> BuildEffectsPage(GalleryContext& context, GalleryWidgetHost& host) noexcept;

// 효과 견본 무대다(둥근 바탕·테두리 안에 content를 자르고 size(기본 EffectStageSize)로 둔다).
inline constexpr Vec2 EffectStageSize{240, 90};
Result<SharedPtr<Element>> MakeEffectStage(GalleryContext& context,
                                           const SharedPtr<Element>& content,
                                           Vec2 size = EffectStageSize) noexcept;

} // namespace rocks::ui::gallery
