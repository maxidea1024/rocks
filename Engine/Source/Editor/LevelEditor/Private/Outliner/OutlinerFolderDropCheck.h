#pragma once

#include <EditorBackend/WorldEditing/ActorFolders.h>

namespace rocks::editor {

// 끌어 놓은 것을 폴더(또는 맨 위)로 옮겨도 되는지의 판정이다(OutlinerFolderActions::CheckDrop).
// 거부면 subject·isFolder가 까닭인 첫 항목이다(판정 글이 그 이름을 쓴다).
struct OutlinerFolderDropCheck {
    ActorFolderMoveIssue issue = ActorFolderMoveIssue::None;
    // 끈 폴더(isFolder)나 Actor의 차례다.
    uint32 subject = 0;
    bool isFolder = false;

    bool Allowed() const noexcept {
        return issue == ActorFolderMoveIssue::None;
    }
};

} // namespace rocks::editor
