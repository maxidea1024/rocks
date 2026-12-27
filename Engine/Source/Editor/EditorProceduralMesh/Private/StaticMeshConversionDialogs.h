#pragma once

#include <Core/Result.h>
#include <EditorFramework/Shell/ShellPathDialogArgs.h>
#include <Localization/Text.h>

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

// 절차 메시를 정적 메시로 저장하는 동안 사용자에게 묻고 알리는 창이다(Docs/Design/DynamicMesh
// 4.7절). 시험은 답을 정해 둔 것으로 바꾼다.
class StaticMeshConversionDialogs {
public:
    virtual ~StaticMeshConversionDialogs() noexcept = default;

    // from이 붙은 창 위에서 새 에셋의 경로를 묻는다. done은 사용자가 확인했을 때만 한 번 부른다.
    // 오류: 창을 열지 못한 까닭이다. 그때 done은 부르지 않는다.
    virtual Result<void> AskPath(const ui::Element& from, const ShellPathDialogArgs& args,
                                 PathDialogCallback&& done) noexcept = 0;
    // from이 붙은 창 위에 오류 문구를 보인다. 오류: 창을 열지 못한 까닭이다.
    virtual Result<void> ShowError(const ui::Element& from, Text&& message) noexcept = 0;
};

} // namespace rocks::editor
