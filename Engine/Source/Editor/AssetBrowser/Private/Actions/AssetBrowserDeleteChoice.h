#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 삭제 확인 대화상자의 답이다(Docs/Design/RocksStrata 22.5절 ST8a5b 4 — 참조자가 없으면 Delete,
// 있으면 ForceDelete 단추만 있다).
enum class AssetBrowserDeleteChoice : uint8 {
    Cancel,
    Delete,
    ForceDelete
};

} // namespace rocks::editor
