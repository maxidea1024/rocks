#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Shapes.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor {

// Frame Selected가 맞출 상자다(37.12절 8 — UE MoveViewportCamerasToActor). selection의 Actor마다
// PrimitiveComponent Bounds() 상자를 합치고, 프리미티브가 없으면 루트 컴포넌트 위치 점을 더한다.
// 루트도 없거나 파괴 대기거나 이 World의 Actor가 아닌 handle은 빠진다(UE도 null Actor를 건너뛴다).
// 컴포넌트를 골랐으면 Actor 대신 그 컴포넌트들만 본다(47장 47.4절 — 프리미티브는 상자,
// SceneComponent는 위치 점, 자리가 없는 컴포넌트는 빠진다).
// 합친 것이 없으면 빈 Optional이다(아무 일도 하지 않는다). UE GetIgnoreBoundsForEditorFocus 대응
// 표시가 Rocks에 없어 모든 프리미티브를 합친다.
//
// 오류: 선택·컴포넌트 목록 할당 실패는 OutOfMemory다.
//
// 사용 예:
//   auto box = LevelSelectionFocusBox(world, document.Selection().Elements(), allocator);
//   if (box && box.Value()) {
//       (void)view.FrameBox(box.Value()->Center(), box.Value()->HalfExtents());
//   }
ROCKS_EDITORBACKEND_API Result<Optional<Box<double>>>
LevelSelectionFocusBox(World& world, Span<const ObjectHandle> selection,
                       Allocator& allocator) noexcept;

} // namespace rocks::editor
