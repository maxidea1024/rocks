#pragma once

#include <Base/Types.h>

namespace rocks::ui {

class DrawBatch;
class UiRenderer;

// batch가 UI 밖에서 내용이 바뀐 텍스처를 그리는지다(Docs/Design/UiToolkit 41.18절). 그리기 목록이
// 같아도 참이면 다시 제출하거나 다시 캡처한다. 명령의 텍스처와, 머티리얼이 읽는 텍스처를 함께 본다.
//   seen: 마지막으로 그린 때의 UiRenderer::TextureContentRevision()이다.
//   materialsChanged: 참이면 머티리얼로 그린 상자가 하나라도 있을 때 참이다(이번에 값이 바뀐
//   머티리얼이 있다 — UiRenderer::HasPendingMaterialUpdates).
//
// 사용 예:
//   const uint64 now = renderer.TextureContentRevision();
//   if (DrawsChangedContent(renderer, batch, seen, renderer.HasPendingMaterialUpdates())) {
//       ... 다시 그린다
//   }
//   seen = now;
ROCKS_UICORE_API bool DrawsChangedContent(const UiRenderer& renderer, const DrawBatch& batch,
                                          uint64 seen, bool materialsChanged) noexcept;

} // namespace rocks::ui
