#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <UiCore/ColorRef.h>

namespace rocks::ui {

class TextLabel;
class TextShaper;
struct Geometry;

// 보일 것이 없는 패널의 가운데에 놓는 안내 글이다(UE SDetailsView의 "Select an object to view
// details." — Docs/Design/RocksStrata 29장). 패널이 좁으면 글을 자르지 않고 가운데 정렬로 줄을
// 바꾼다. 글은 보통 크기(NormalFontSize)다. 뒤에 BindPlainLabel로 글을 바꿔도 줄바꿈은 그대로다.
// allocator는 레이블보다 오래 산다. 오류: null shaper·빈 text InvalidArgument, 할당·셰이핑 실패.
//
// 사용 예:
//   auto hint = MakeCenteredHint(allocator, shaper, Loc("MyPanel.Empty", "Select an item."),
//                                ColorRef{ColorSource::SubduedForeground});
ROCKS_TOOLELEMENTS_API Result<SharedPtr<TextLabel>>
MakeCenteredHint(Allocator& allocator, const SharedPtr<TextShaper>& shaper, const Text& text,
                 ColorRef color) noexcept;
// 안내 글을 geometry(패널 전체)의 가운데에 놓는다. 양옆에 여백을 두고, 그 폭을 넘으면 줄을 바꾼
// 높이로 놓는다. 패널의 Arrange에서 부른다. 오류는 Element::ArrangeIfNeeded와 같다.
//
// 사용 예:
//   Result<void> MyPanel::Arrange(const ui::Geometry& geometry) noexcept {
//       SetGeometry(geometry);
//       return ui::ArrangeCenteredHint(*hint_, geometry);
//   }
ROCKS_TOOLELEMENTS_API Result<void> ArrangeCenteredHint(TextLabel& hint,
                                                        const Geometry& geometry) noexcept;

// 고른 것이 없을 때 디테일 패널의 맨 위에 놓는 안내 글이다(UE SDetailNameArea의 HintText — 기울임
// 8, 흐린 전경색). 줄바꿈과 오류는 MakeCenteredHint와 같다. ArrangeTopHint로 놓는다.
//
// 사용 예:
//   auto hint = MakeTopHint(allocator, shaper, Loc("MyPanel.Empty", "Select an item."));
ROCKS_TOOLELEMENTS_API Result<SharedPtr<TextLabel>>
MakeTopHint(Allocator& allocator, const SharedPtr<TextShaper>& shaper, const Text& text) noexcept;
// 안내 글을 geometry의 위에서 24 아래, 가로 가운데에 놓는다(ArrangeCenteredHint와 같은 계약).
ROCKS_TOOLELEMENTS_API Result<void> ArrangeTopHint(TextLabel& hint,
                                                   const Geometry& geometry) noexcept;

} // namespace rocks::ui
