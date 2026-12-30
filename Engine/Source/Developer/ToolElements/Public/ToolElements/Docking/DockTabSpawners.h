#pragma once

#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <ToolElements/Docking/DockManager.h>

namespace rocks::ui {

class TextLabel;
class TextShaper;

// 탭 이름 레이블을 만든다. 탭이 이름보다 좁아지면 끝을 "…"로 줄이고 전체 이름을 툴팁으로 보인다(UE
// SDockTab LabelOverflowPolicy 기본값 Ellipsis). 생성기를 직접 쓰는 탭이 DockTabViews::header로
// 넘긴다.
//
// allocator는 레이블보다 오래 산다. 오류: 할당 실패, 셰이핑 오류.
//
// 사용 예:
//   auto header = ui::MakeDockTabLabel(allocator, shaper, Text(ClothingTabText));
ROCKS_TOOLELEMENTS_API Result<SharedPtr<TextLabel>>
MakeDockTabLabel(Allocator& allocator, const SharedPtr<TextShaper>& shaper,
                 const Text& title) noexcept;

// 헤더가 title 레이블이고 내용이 미리 만든 content인 탭 생성기를 만든다. 탭을 닫았다 다시 열어도
// 같은 요소를 보인다. 에셋 편집기 창처럼 내용의 수명을 창이 정하는 탭에 쓴다.
//
// allocator는 생성기보다 오래 산다. lease는 content의 코드가 다른 모듈에 있을 때 그 모듈을
// 보존한다(예: 세부 패널). 오류: 할당 실패. 생성기는 레이블 만들기의 오류를 돌려준다.
//
// 사용 예:
//   auto spawner = ui::MakeDockTabSpawner(allocator, shaper, GraphTabText, canvas);
//   (void)docks.RegisterSpawner(GraphTab, Text(GraphTabText), {}, ui::DockRole::Panel, true, true,
//                               Move(spawner.Value()));
ROCKS_TOOLELEMENTS_API Result<DockTabSpawner>
MakeDockTabSpawner(Allocator& allocator, SharedPtr<TextShaper> shaper, TextLiteral title,
                   SharedPtr<Element> content, ModuleLease lease = {}) noexcept;

} // namespace rocks::ui
