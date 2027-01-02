#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ActorDuplicator.h"
#include "DuplicateEntityIds.h"
#include "DuplicateEntries.h"
#include "DuplicateInstances.h"
#include "PlacedPrefabLookup.h"
#include "PlacedPrefabRecord.h"
#include "ReservedRecord.h"
#include "SubtreeRecord.h"

#include <EditorBackend/WorldEditing/ActorDuplicate.h>

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor::detail {

// 복제 한 번이 하는 일이다(Docs/Design/Prefab/41-Pf10dDuplicate.ko.md 16.45.20절). 보통 Actor와
// prefab 인스턴스를 함께 복제하고, 만든 것을 모두 기록하거나 모두 없앤다. 인스턴스를 먼저 놓는다.
// 그래야 보통 사본의 참조와 부착이 가리킬 짝이 있다. 인스턴스가 없으면 기록은 하나다. 게임 스레드
// 전용이고 한 번만 쓴다.
class RecordedDuplicate {
public:
    // record가 거짓이면(열린 Transaction 없음) 기록 없이 만든다.
    RecordedDuplicate(TransactionHistory& history, World& world, bool record) noexcept;

    RecordedDuplicate(const RecordedDuplicate&) = delete;
    RecordedDuplicate& operator=(const RecordedDuplicate&) = delete;

    // DuplicateActorsRecorded의 일이다. 성공하면 copies에 sources와 같은 차례의 사본을 쓴다.
    Result<void> Run(Span<const ObjectHandle> sources, const Vec3d& offset,
                     Span<ObjectHandle> copies) noexcept;

private:
    // sources를 나누고 거부할 것을 본다. World를 바꾸지 않는다.
    Result<void> Gather(Span<const ObjectHandle> sources) noexcept;
    Result<void> CheckInstances(Span<const PlacedPrefabTarget> targets) const noexcept;
    Result<void> Reserve() noexcept;
    // 사본의 값을 모두 정한다. World를 바꾸지 않는다.
    Result<void> Plan(Span<const ObjectHandle> sources, const Vec3d& offset) noexcept;
    Result<void> CheckRenewedIds() const noexcept;
    Result<void> MakeLabels(Span<const ObjectHandle> sources) noexcept;

    Result<void> PlaceInstances(const Vec3d& offset) noexcept;
    Result<void> MakeActors() noexcept;
    Result<void> NoteCopies() const noexcept;
    Result<void> Record() noexcept;
    // 인스턴스가 든 복제의 기록이다. 둘 다 만들고 검사한 뒤 넣는다.
    Result<void> RecordWithInstances() noexcept;
    // 만든 것을 모두 없앤다.
    void Discard() noexcept;
    void DeleteActors() noexcept;

    TransactionHistory& history_;
    World& world_;
    Allocator& allocator_;
    bool record_ = false;
    PlacedPrefabServices services_;
    // 보통 Actor와 그 일부다. 앞의 것은 받은 목록의 보통 Actor와 차례가 같다.
    Array<DuplicateEntry> entries_;
    Array<PlacedPrefabTarget> targets_;
    DuplicateEntityIds ids_;
    DuplicateInstances instances_;
    ActorDuplicator duplicator_;
    Array<ObjectHandle> attached_;
    ReservedRecord actorSlot_;
    ReservedRecord instanceSlot_;
    // 넣기 전까지 쥔다. 기록부가 받지 않으면 instanceStep_에 남는다.
    UniquePtr<StructuralStep> instanceStep_;
    // instanceStep_이나 기록부의 단계를 가리킨다.
    PlacedPrefabRecord* placed_ = nullptr;
};

} // namespace rocks::editor::detail

#endif // ROCKS_WITH_EDITOR_DATA
