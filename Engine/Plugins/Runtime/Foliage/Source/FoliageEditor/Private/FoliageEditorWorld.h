#pragma once

#include "Selection/FoliageSelectionState.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Memory/SharedPtr.h>

namespace rocks {

class World;

namespace editor {

class TransactionHistory;

} // namespace editor

// 열린 편집 World 하나와 그 식생 편집 상태다.
struct FoliageEditorWorld {
    World* world = nullptr;
    editor::TransactionHistory* history = nullptr;
    // 비어 있지 않다. 되돌리기 단계가 나눠 쥔다.
    SharedPtr<FoliageSelectionState> selection;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
