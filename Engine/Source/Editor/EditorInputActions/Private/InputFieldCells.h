#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Inspector/InspectorValueEditors.h>

namespace rocks::editor {

// 아래 칸의 등록 주인 이름이다. 모듈을 내릴 때 InspectorValueEditors::UnregisterOwner에 준다.
inline constexpr StringView InputFieldCellsOwner = "EditorInputActions";

// 입력 데이터의 필드 가운데 값만으로는 고르기 어려운 것의 칸을 등록한다(Docs/Design/InputActions
// 9.6·9.7절): Chord Action은 액션 에셋 칸, 응답 커브와 진동 채널의 커브는 커브 에셋 칸, 매핑
// 이름은 겹침을 검사하는 글 칸이다. 오류: 등록의 오류. 실패하면 하나도 남기지 않는다.
//
// 사용 예:
//   auto cells = RegisterInputFieldCells(inspector->ValueEditors());
Result<void> RegisterInputFieldCells(InspectorValueEditors& editors) noexcept;

// 칸 공장이다. 등록부 밖에서 직접 부를 일은 없다.
Result<InspectorValueCell> MakeChordActionCell(const InspectorValueArgs& args) noexcept;
Result<InspectorValueCell> MakeInputCurveCell(const InspectorValueArgs& args) noexcept;
Result<InspectorValueCell> MakeMappingNameCell(const InspectorValueArgs& args) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
