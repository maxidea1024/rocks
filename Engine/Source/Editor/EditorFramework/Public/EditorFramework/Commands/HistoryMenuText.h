#pragma once

#include <Localization/Text.h>

namespace rocks::editor {

class EditDocument;

// 메뉴의 되돌리기·다시 하기 문구다(UE "Undo {Title}"): document 기록의 다음 제목이 있으면
// "Undo Add Component", 없거나 document가 null이면 "Undo"다. 셸 Edit 메뉴와 패널 문맥 메뉴가 같이
// 쓴다. 메뉴를 열 때마다 부른다(제목은 그때의 값이다).
//
// 사용 예:
//   menu.AddEntry(UndoMenuText(session.Document()), action, CommandShortcut(list, undoId));
ROCKS_EDITORFRAMEWORK_API Text UndoMenuText(const EditDocument* document) noexcept;
ROCKS_EDITORFRAMEWORK_API Text RedoMenuText(const EditDocument* document) noexcept;

} // namespace rocks::editor
