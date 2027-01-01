#pragma once

#include <Base/Types.h>
#include <Core/Result.h>

namespace rocks::ui {

class TextComboBox;

} // namespace rocks::ui

namespace rocks::editor {

struct EditedFontFile;

// 콤보에 글꼴 파일의 하위 face를 `N: <family> <style>`로 넣고 selected를 고른 것으로 한다(-1이면
// 고른 것이 없다). 이름이 같은 face가 있을 수 있어 번호를 앞에 둔다. 목록이 그대로면 다시 만들지
// 않는다. 고른 것을 바꾸어도 콤보의 콜백에는 SelectionCause::Direct로 알린다. 오류: 할당 실패.
//
// 사용 예:
//   if (auto shown = ShowFontFaceNames(*combo, *file, subFaceIndex); !shown) { return shown; }
Result<void> ShowFontFaceNames(ui::TextComboBox& combo, const EditedFontFile& file,
                               int32 selected) noexcept;

} // namespace rocks::editor
