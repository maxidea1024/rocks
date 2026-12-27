#pragma once

#include <Core/Result.h>
#include <EditorFramework/Shell/ShellPathDialogArgs.h>

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

// 묶기 메뉴가 사용자에게 묻는 창이다(Docs/Design/RocksStrata 58.3절). 시험은 답을 정해 둔 것으로
// 바꾼다.
class MeshBatchPrompts {
public:
    // from이 붙은 창 위에서 새 prefab의 경로를 묻는다. done은 사용자가 확인했을 때만 한 번 부른다.
    // 오류: 창을 열지 못한 까닭이다. 그때 done은 부르지 않는다.
    virtual Result<void> AskPath(const ui::Element& from, const ShellPathDialogArgs& args,
                                 PathDialogCallback&& done) noexcept = 0;

protected:
    ~MeshBatchPrompts() = default;
};

} // namespace rocks::editor
