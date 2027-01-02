#pragma once

#include "Bases/FoliageBaseFollower.h"
#include "Selection/FoliageSelectionState.h"
#include "Types/FoliageTypeUpdates.h"
#include "Volumes/FoliageVolumeSession.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>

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
    // 사용자가 고친 타입에 놓인 액터를 맞춘다.
    FoliageTypeUpdates updates{};
    // 움직이거나 지워진 바닥을 식생이 따라가게 한다. 비어 있지 않다.
    UniquePtr<FoliageBaseFollower> bases{};
    // 식생 볼륨을 다시 뿌리고 지운다. 비어 있지 않다.
    UniquePtr<FoliageVolumeSession> volumes{};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
