#pragma once

#include "ReferenceViewerNodeKind.h"
#include "ReferenceViewerSide.h"

#include <Object/AssetId.h>

namespace rocks {

struct AssetIndexEntry;

} // namespace rocks

namespace rocks::editor {

// Reference Viewer 행 하나의 정보다(Docs/Design/RocksStrata 33.14절 3 — ReferenceViewerModel::Row).
// entry는 지금 색인의 항목이고(없거나 id가 겹치면 null) 색인이 바뀌기 전까지 유효하다.
struct ReferenceViewerRow {
    ReferenceViewerSide side = ReferenceViewerSide::Dependencies;
    ReferenceViewerNodeKind kind = ReferenceViewerNodeKind::Asset;
    AssetId asset{};
    const AssetIndexEntry* entry = nullptr;
    // 부모와 잇는 의존 종류 bit다(DependencyKindBit 묶음 — 뿌리·More는 0).
    uint32 edgeKinds = 0;
    // More 행이 가린 이음 수다(다른 종류는 0).
    usize moreCount = 0;
};

} // namespace rocks::editor
