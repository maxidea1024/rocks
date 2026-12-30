#pragma once

#include "ClothPaintDraw.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <Core/Result.h>

namespace rocks::editor {

class ClothPainter;
struct ClothPaintPointer;

// 칠하는 천의 그림 전체를 더한다(Docs/Design/MeshEditor 14.7절 4–6): 값 색 메시, 포인터 아래의
// 브러시와 정점 점, 도구의 점. 칠할 마스크가 없으면(painter.IsReady 거짓) 아무것도 더하지 않는다.
// pointer가 비었거나 천을 맞히지 못하면 메시와 고른 Gradient 점만 있다.
//
// painter는 먼저 Sync해 둔다. found는 정점 번호를 모으는 임시 배열이다(앞 내용은 지운다). 오류는
// 할당 실패다.
//
// 사용 예:
//   painter.Sync(mode.Tool());
//   return DrawClothPaintScene(painter, settings, pointer, {}, view, found, out);
Result<void> DrawClothPaintScene(const ClothPainter& painter, const ClothPaintSettings& settings,
                                 const Optional<ClothPaintPointer>& pointer,
                                 const ClothPaintStrokeView& stroke, const render::ViewDesc& view,
                                 Array<uint32>& found, SceneViewElements& out) noexcept;

} // namespace rocks::editor
