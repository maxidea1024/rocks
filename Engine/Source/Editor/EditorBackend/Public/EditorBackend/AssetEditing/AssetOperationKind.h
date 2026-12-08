#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 에셋 조작 기록 항목의 종류다(Docs/Design/RocksStrata/22-AssetBrowser.ko.md 22.5절 ST8a5a —
// 이름 바꾸기는 같은 폴더 안 Move다). 되돌리기는 이동 ↔ 되돌아오는 이동, 복제 ↔ 사본 휴지통 삭제,
// 삭제 ↔ 휴지통에서 되살리기다(STD49).
enum class AssetOperationKind : uint8 {
    Move,
    Duplicate,
    Delete
};

} // namespace rocks::editor
