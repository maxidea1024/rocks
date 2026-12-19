#pragma once

#include "InspectorAssetMenu.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks::ui {

class HorizontalStack;
class TextShaper;

} // namespace rocks::ui

// 에셋 칸 한 줄이다(Docs/Design/RocksStrata 33.13절 5 — UE SPropertyEditorAsset의 에셋 모양: 메뉴
// 콤보, Use Selected Asset, Browse to Asset). 필드 행 값 칸과 공개 에셋 칸(29장 ST6d5)이 같이 쓴다.
namespace rocks::editor {

// 줄의 자식 순서다(콤보, Use Selected, 찾아가기 — 지어진 뒤 바뀌지 않는다).
inline constexpr usize InspectorAssetLineCombo = 0;
inline constexpr usize InspectorAssetLineUse = 1;
inline constexpr usize InspectorAssetLineBrowse = 2;

// menu의 줄을 만든다(콤보는 채움, 단추 사이 InspectorValueButtonGap). 켜짐은 SyncInspectorAssetLine
// 규칙으로 맞춰 둔다. 오류: 할당·콤보·단추 실패.
Result<SharedPtr<ui::HorizontalStack>>
MakeInspectorAssetLine(Allocator& allocator, const SharedPtr<InspectorAssetMenu>& menu,
                       const SharedPtr<ui::TextShaper>& shaper, float fontSize) noexcept;

// 줄을 지금 값으로 다시 맞춘다: 콤보 글, 읽기 전용이면 콤보·Use Selected 끔(찾아가기는 둔다 — UE와
// 같다), 찾아가기는 값이 있을 때만 켬. 오류: 줄 모양이 다름 TypeMismatch, 글 셰이핑 오류.
Result<void> SyncInspectorAssetLine(ui::HorizontalStack& line) noexcept;

} // namespace rocks::editor
