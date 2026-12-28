#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <TerrainTools/Edit/TerrainActorSpawn.h>
#include <TerrainTools/Edit/TerrainComponentAdd.h>

namespace rocks {

class World;

namespace editor {
class TransactionHistory;
} // namespace editor

// 지형 도구의 만들기 목록을 Strata의 구조 진입으로 바꿔 부른다. 에디터의 두 sink가 함께 쓴다.
// 기록하는지는 history의 상태가 정한다: 열린 Transaction이면 기록하고, 기록 없는 편집 구간이면
// 패키지만 dirty로 둔다.
struct TerrainEditorStructuralEdits {
    // editor::SpawnActorsRecorded다. 오류는 그 함수의 것과 할당 실패다.
    static Result<void> SpawnActors(editor::TransactionHistory& history, World& world,
                                    Span<const TerrainActorSpawn> spawns,
                                    Span<ObjectHandle> spawned) noexcept;

    // editor::AddComponentsRecorded다. 오류는 그 함수의 것과 할당 실패다.
    static Result<void> AddComponents(editor::TransactionHistory& history, World& world,
                                      Span<const TerrainComponentAdd> adds,
                                      Span<ObjectHandle> added) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
