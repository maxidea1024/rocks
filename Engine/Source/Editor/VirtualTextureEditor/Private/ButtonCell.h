#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Delegate.h>
#include <Core/Result.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Text.h>

namespace rocks {

class Allocator;

namespace ui {

class StackPanel;

} // namespace ui

} // namespace rocks

namespace rocks::editor {

// 버튼 행의 값 칸을 만드는 재료다(Docs/Design/VirtualTexture 9.1.1절). name, press,
// canPress는 필수다.
struct ButtonCell {
    // 버튼의 글이다. 칸을 만들 때마다 묻는다.
    Delegate<Text()> name;
    Delegate<void()> press;
    // 버튼이 보이는 동안 프레임마다 묻는다.
    Delegate<bool()> canPress;
    // 버튼 옆에 놓을 것을 더한다. 없어도 된다.
    Delegate<Result<void>(Allocator&, ui::StackPanel&)> addExtras;
};

// 값 칸 공장이다. 격자가 칸을 여러 번 만들어도 되고, 누르는 동안 행이 사라져도 된다. 오류: 할당
// 실패.
//
// 사용 예:
//   ButtonCell cell;
//   cell.name = Delegate<Text()>::CreateLambda([]() noexcept { return Text(ButtonText); });
//   cell.press = ...;
//   cell.canPress = ...;
//   auto makeValue = MakeButtonCell(allocator, layout.RowUi(), Move(cell));
//   row.makeValue = Move(makeValue.Value());
Result<InspectorRowFactory> MakeButtonCell(Allocator& allocator, const InspectorRowUi& rowUi,
                                           ButtonCell&& cell) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
