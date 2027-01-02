#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <UiFramework/Numeric/NumericKind.h>

namespace rocks::ui {

class MenuBuilder;
class SpinBox;
class TextShaper;
class ToolBarBuilder;

} // namespace rocks::ui

namespace rocks::editor {

struct EditorViewportToolbarTarget;

// viewport 툴바 파일들이 함께 쓰는 부품이다(Docs/Design/RocksStrata 44.4.7절).
namespace detail {

// 메뉴의 숫자 칸을 만든다(폭 100). 끄는 중에도 값이 바뀔 때마다 onChanged를 부른다.
Result<SharedPtr<ui::SpinBox>> MakeViewportSpin(Allocator& allocator,
                                                const SharedPtr<ui::TextShaper>& shaper,
                                                ui::NumericKind kind, double value, double minimum,
                                                double maximum,
                                                Delegate<void(double)>&& onChanged) noexcept;

// 메뉴에서 꺼내 펼친 단추 뒤의 빈칸이다. style은 접힌 콤보의 스타일이다(빈칸의 폭을 정한다).
void AddRaisedGap(ui::ToolBarBuilder& bar, StringView style,
                  Delegate<bool()> isVisible = {}) noexcept;

// Transform 메뉴의 "Gizmo" 묶음을 채운다(Gizmo Scale과 Preserve Non-Uniform Scale).
// target.snapping이 null이면 부르지 않는다.
Result<void> FillGizmoOptions(ui::MenuBuilder& menu, Allocator& allocator,
                              const EditorViewportToolbarTarget& target) noexcept;

} // namespace detail

} // namespace rocks::editor
