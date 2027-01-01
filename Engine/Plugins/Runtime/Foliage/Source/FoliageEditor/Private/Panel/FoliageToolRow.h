#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks {

struct FoliagePanelLink;

namespace ui {

class TextShaper;
class WrapStack;

} // namespace ui

// 패널의 도구 줄을 만든다(Docs/Design/Foliage 11.11절). 막대 셋(고르기, 놓기, 지우기)이고, 폭이
// 모자라면 막대가 다음 줄로 넘어간다. 단추의 상태는 화면이 link에서 읽으므로 맞출 것이 없다. 오류:
// 요소를 만들지 못함, 할당 실패.
//
// 사용 예:
//   auto row = MakeFoliageToolRow(allocator, shaper, link);
//   if (!row) { return Result<void>::Failure(row.Error()); }
Result<SharedPtr<ui::WrapStack>>
MakeFoliageToolRow(Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper,
                   const SharedPtr<FoliagePanelLink>& link) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
