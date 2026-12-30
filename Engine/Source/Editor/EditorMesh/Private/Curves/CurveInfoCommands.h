#pragma once

#include <Core/Result.h>
#include <Localization/Loc.h>

namespace rocks::ui {

class CommandSet;

} // namespace rocks::ui

namespace rocks::editor {

// Anim Curves 탭의 명령을 스킨 메시 편집기의 명령 셋에 더한다(Docs/Design/MeshEditor 17.12절 MX9h3
// 6). 이미 있는 것은 건너뛴다. 오류: 명령 셋의 오류.
//
// 사용 예:
//   auto defined = DefineCurveInfoCommands(set, category);
Result<void> DefineCurveInfoCommands(ui::CommandSet& set, TextLiteral category) noexcept;

} // namespace rocks::editor
