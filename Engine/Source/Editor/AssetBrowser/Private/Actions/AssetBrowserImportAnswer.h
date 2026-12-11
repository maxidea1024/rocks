#pragma once

#include "AssetBrowserImportChoice.h"

namespace rocks::editor {

// 임포트 충돌 물음의 답이다(Docs/Design/RocksStrata 23장 STD53). applyToAll이면 남은 충돌에 같은
// 답을 쓴다(Overwrite·Replace는 같은 갈래 충돌에만 — 다른 갈래면 다시 묻는다).
struct AssetBrowserImportAnswer {
    AssetBrowserImportChoice choice = AssetBrowserImportChoice::Cancel;
    bool applyToAll = false;
};

} // namespace rocks::editor
