#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>

namespace rocks {

class Allocator;

namespace editor {

struct InspectorRowUi;

} // namespace editor

namespace ui {

class Button;
class EditableTextBox;
class HorizontalStack;
class TextShaper;

} // namespace ui

// 파일의 경로를 치거나 창에서 고르는 칸이다: 오류 표시, 글 칸, "..." 단추(Docs/Design/Terrain
// 7.9.6절, 8.9.8절, 8.10.6절). 친 글을 받는 것은 부른 쪽이 box의 Editor에 잇는다.
//
// 사용 예:
//   auto cell = MakeTerrainPathCell(allocator, rowUi, {.path = shown.View(),
//                                                      .browseTip = Text(BrowseTip),
//                                                      .onBrowse = Move(browse)});
//   if (!cell) { return ElementResult::Failure(cell.Error()); }
//   cell.Value().box->Editor().SetOnTextCommitted(...);
//   ...
//   (void)ShowTerrainPath(allocator, rowUi.shaper, path, shown, *box);   // 설정이 바뀐 뒤
struct TerrainPathCell {
    struct Args {
        StringView path;
        Text browseTip;
        Delegate<void()> onBrowse;
        // box의 오류를 보일 자리를 앞에 둔다.
        bool showsError = false;
    };

    SharedPtr<ui::HorizontalStack> line;
    SharedPtr<ui::EditableTextBox> box;
    SharedPtr<ui::Button> browse;
};

// 오류: 할당 실패, 글의 셰이핑 오류.
Result<TerrainPathCell> MakeTerrainPathCell(Allocator& allocator, const editor::InspectorRowUi& ui,
                                            TerrainPathCell::Args&& args) noexcept;

// box가 path를 보이게 한다. shown은 칸에 마지막으로 넣은 경로이고, 그와 같으면 고치는 중인 글을
// 덮지 않는다. 경로 전체는 툴팁으로도 보인다. 오류: 할당 실패, 글의 셰이핑 오류.
Result<void> ShowTerrainPath(Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper,
                             StringView path, String& shown, ui::EditableTextBox& box) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
