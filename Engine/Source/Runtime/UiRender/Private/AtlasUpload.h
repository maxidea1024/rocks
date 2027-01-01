#pragma once

#include <TextLayout/FontAtlas.h>
#include <UiCore/Rendering/UiRenderer.h>

// atlas 텍스처의 바뀐 부분을 렌더러에 올린다(Docs/Design/UiToolkit 49.7절 UO4). 글리프 cache와 벡터
// 그림 atlas가 함께 쓴다.
namespace rocks::ui {

// 텍스처 하나의 CPU 화소다. pixels는 위에서 아래 순서의 전체 화소(width × height ×
// bytesPerPixel)이고 호출 동안만 산다.
struct AtlasPixels {
    uint32 width = 0;
    uint32 height = 0;
    uint32 bytesPerPixel = 0;
    Span<const uint8> pixels{};
};

// source에서 changed만 texture에 올린다. changed가 텍스처 전체면 전체 갱신이다. changed가 source
// 밖이거나 source의 화소 수가 맞지 않으면 InvalidArgument이고, 렌더러의 실패는 그 오류다.
//
// 사용 예:
//   text::AtlasRect changed;
//   if (page.TakeDirtyRegion(changed)) {
//       if (auto sent = UploadAtlasRegion(renderer, id, source, changed); !sent) {
//           page.RestoreDirtyRegion(changed);   // 다음에 다시 올린다
//           return sent;
//       }
//   }
Result<void> UploadAtlasRegion(UiRenderer& renderer, UiTextureId texture, const AtlasPixels& source,
                               const text::AtlasRect& changed) noexcept;

} // namespace rocks::ui
