#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// Asset Browser 동작 종류다(Docs/Design/RocksStrata 22.5절 ST8a5b — 오류 문구의 {Action}, Import·
// Reimport는 23장 ST8c3, CreateFolder는 33장 ST8d4b — 새 에셋은 종류의 만드는 함수 몫).
enum class AssetBrowserActionKind : uint8 {
    Rename,
    Duplicate,
    Delete,
    Undo,
    Redo,
    Move,
    Import,
    Reimport,
    // 기록 없는 에셋에 원본을 처음 넣기(23.5절 7 — "Import..."). 화면에는 임포트라고 적는다.
    ImportInto,
    // 빈 폴더 만들기(33.12절 4 — "New Folder").
    CreateFolder,
    // 폴더와 그 안 에셋·하위 폴더 지우기(36장 36.3절 12 — 폴더 메뉴 Delete).
    DeleteFolder,
    // 다른 폴더로 복사(36장 36.3절 21 — 끌어 놓기 Copy Here).
    Copy,
    // 의존까지 복사하고 사본끼리 참조를 고침(36장 36.3절 23 — 끌어 놓기 Advanced Copy Here).
    AdvancedCopy
};

} // namespace rocks::editor
