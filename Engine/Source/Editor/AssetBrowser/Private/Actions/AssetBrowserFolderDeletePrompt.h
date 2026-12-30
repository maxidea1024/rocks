#pragma once

#include <Core/Text/StringView.h>

namespace rocks::editor {

// 폴더 삭제 확인 내용이다(Docs/Design/RocksStrata 36장 36.3절 12 — UE AssetViewUtils::DeleteFolders
// 의 YesNo). count는 지울 대상 폴더 수(다른 대상의 자손은 뺀 수)이고, path는 count가 1일 때 그
// 폴더의 전체 논리 경로다("/Game/Props" — "Delete folder '/Game/Props'?"). 여럿이면 path는 첫
// 대상이고 문구는 수만 쓴다("Delete 2 folders?"). 값은 ConfirmDeleteFolders 호출 동안만 유효하다
// (답을 기다리며 쓰려면 복사한다 — 대화상자는 글자를 복사한다).
struct AssetBrowserFolderDeletePrompt {
    usize count = 0;
    StringView path{};
};

} // namespace rocks::editor
