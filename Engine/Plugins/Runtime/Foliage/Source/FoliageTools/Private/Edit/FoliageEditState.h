#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Cells/FoliageCellTable.h"
#include "../Stroke/FoliageStrokeEdits.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Transform.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Foliage/Cells/FoliageInstance.h>
#include <Foliage/FoliageAllocator.h>
#include <FoliageTools/Edit/FoliageBaseCopy.h>
#include <FoliageTools/Edit/FoliageBaseMove.h>
#include <FoliageTools/Edit/FoliageBaseRebind.h>
#include <FoliageTools/Edit/FoliageEditDelta.h>
#include <FoliageTools/Edit/FoliageKeyChange.h>
#include <FoliageTools/Edit/FoliageSnapOutcome.h>
#include <FoliageTools/Search/FoliageInstanceKey.h>
#include <FoliageTools/Search/FoliageInstanceSearch.h>
#include <FoliageTools/Search/FoliageRowKey.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

class FoliageChangeSink;
class FoliagePaintType;
struct FoliageSurfaceBase;
class FoliageSurfaceTracer;
class FoliageTerrainAreas;
class FoliageTerrainGround;
struct FoliageTerrainSnap;
class World;

// 이미 놓은 식생을 고치는 명령 하나의 상태다. FoliageInstanceEdit(고른 것)과 FoliageBaseEdit(바닥을
// 따라가는 것)이 쓴다.
struct FoliageEditState {
    // 고치는 식생이 있는 칸이다.
    struct Cell {
        // FoliageCellComponent다.
        ObjectHandle component;
        ObjectHandle level;
        Transform place;
        // 새 칸이 물려받을 값이다(FoliageCellKey).
        IntVec2 number{};
        int32 gridSize = 0;
        Name runtimeGrid;
        Array<SoftObjectRef<Object>> worldLayers{FoliageAllocator()};
        bool canEdit = false;
        // 제자리에 있지 않은 칸의 식생은 다른 칸으로 보내지 않는다.
        bool isInPlace = false;
    };

    struct Target {
        // cells의 번호다.
        usize cell = 0;
        // 고른 식생이다. 복사해도 그대로다.
        FoliageInstanceKey original;
        // 지금 고치는 식생이다. 복사하면 사본이다.
        FoliageInstanceKey key;
        FoliageInstance before;
        FoliageInstance now;
        // 사본이 받을 Actor의 클래스다. Actor가 없으면 0이다.
        TypeId actorClass{};
        // CopyBases가 만든 식생이다. 누가 고른 적이 없어 번호가 바뀌어도 알리지 않는다.
        bool isCopy = false;
    };

    // targets에서 칸과 묶음이 같은 [first, last)다.
    struct Group {
        usize first = 0;
        usize last = 0;
    };

    // 지형에서 볼 곳이다.
    struct GroundAreas {
        const FoliageTerrainGround& ground;
        const FoliageTerrainAreas& areas;
    };

    // 다른 칸으로 보낼 식생이다.
    struct Crossing {
        usize target = 0;
        IntVec2 number{};
    };

    FoliageEditState(World& ownerWorld, FoliageChangeSink& changeSink) noexcept
        : world(ownerWorld), sink(changeSink), search(ownerWorld), edits(ownerWorld, search),
          cellTable(ownerWorld) {
    }

    // keys를 읽어 targets를 칸, 묶음, 식생 번호의 차례로 채운다.
    Result<void> Collect(Span<const FoliageInstanceKey> wanted) noexcept;
    // cells[cell]에서 table의 값(바닥이나 볼륨의 줄)이 rows에 있는 식생을 targets에 더한다. 이미
    // 있는 것은 그대로다. within이 있으면 밑동이 그 안에 있는 것만 더한다. 다 더한 뒤 SortTargets를
    // 부른다.
    Result<void> CollectRows(usize cell, const HashSet<FoliageRowKey>& rows,
                             const GroundAreas* within = nullptr,
                             uint32 FoliageInstance::* table = &FoliageInstance::base) noexcept;
    // rows 가운데 고칠 수 있고 비지 않은 것을 usable에 담고, 그 위의 식생을 CollectRows로 모두 모아
    // 차례대로 놓는다.
    Result<void> CollectOnBases(Span<const FoliageRowKey> rows, HashSet<FoliageRowKey>& usable,
                                const GroundAreas* within = nullptr) noexcept;
    // targets를 칸, 묶음, 식생 번호의 차례로 놓는다.
    void SortTargets() noexcept;
    // component의 칸을 찾고, 처음이면 읽는다. 칸이 없으면 cells의 수다.
    Result<usize> FindOrReadCell(ObjectHandle component) noexcept;
    // first가 든 묶음이다.
    Group GroupAt(usize first) const noexcept;

    Result<void> Move(const FoliageEditDelta& delta) noexcept;
    // group의 식생을 values의 값으로 바꾼다. values는 targets의 차례다.
    Result<void> SetGroup(const Group& group, Span<const FoliageInstance> values) noexcept;
    // 모든 식생을 values의 값으로 바꾼다.
    Result<void> SetAll(Span<const FoliageInstance> values) noexcept;
    Result<void> Duplicate() noexcept;
    // 묶음의 식생이 놓은 Actor의 클래스다. 하나도 없으면 0이다.
    TypeId ActorClassOf(const Group& group) noexcept;
    // 식생 하나가 놓은 Actor의 클래스다. 없으면 0이다.
    TypeId ActorClassOf(const FoliageInstanceKey& key) noexcept;
    Result<void> Remove() noexcept;
    Result<FoliageSnapOutcome> Snap(Span<const FoliagePaintType* const> types) noexcept;
    // --- FoliageBaseEdit의 일이다. 규칙은 그쪽에 있다.
    Result<void> CopyBases(Span<const FoliageBaseCopy> copies) noexcept;
    // cells[cell]의 바닥 row에 있는 식생을, 그 바닥이 before에서 base의 자리로 간 만큼 옮겨
    // 복사한다. 사본의 바닥은 base다. targets는 차례대로가 아니게 된다.
    Result<void> CopyBase(usize cell, uint32 row, const Transform& before,
                          const FoliageSurfaceBase& base) noexcept;
    // 칸에 저장된 바닥의 변환이다. 표 밖이거나 비운 줄이면 비어 있다.
    Optional<Transform> StoredBasePlace(const FoliageRowKey& row) noexcept;
    Result<void> MoveBases(Span<const FoliageBaseMove> moves) noexcept;
    Result<void> RemoveBases(Span<const FoliageRowKey> rows) noexcept;
    Result<void> RemoveVolumes(Span<const FoliageRowKey> rows) noexcept;
    Result<void> RebindBases(Span<const FoliageBaseRebind> rebinds) noexcept;
    Result<void> SnapToTerrain(const FoliageTerrainSnap& snap) noexcept;
    // target의 밑동을 surface(월드)로 옮긴 값이다. normal이 있으면 회전도 그것에 다시 맞춘다. 바닥
    // 번호는 그대로다. 오류: 저장할 수 없는 값.
    Result<FoliageInstance> OnSurface(const Target& target, const Vec3d& surface,
                                      const FoliagePaintType* type, const Vec3d* normal) noexcept;
    // target의 밑동(월드)이다. 띄운 높이를 뺀 자리다.
    Vec3d FootOf(const Cell& cell, const FoliageInstance& instance) const noexcept;
    // 칸의 묶음 block의 종류다. 오류: 칸이 없음, 할당 실패.
    Result<SoftObjectRef<FoliageType>> TypeOf(ObjectHandle cell, uint32 block) noexcept;
    // marks가 참인 식생을 지우고 targets에서 뺀다. marks는 targets의 차례다.
    Result<void> RemoveMarked(Span<const bool> marks) noexcept;
    // table의 값이 rows에 있는 식생을 모두 지운다. 그 식생은 이미 targets에 있다.
    Result<void> RemoveRows(const HashSet<FoliageRowKey>& rows,
                            uint32 FoliageInstance::* table) noexcept;
    // 바닥의 줄을 비운다. 위의 식생은 이미 없다.
    Result<void> ClearBase(const FoliageRowKey& row) noexcept;

    // 식생 하나를 붙인다. 면이 없으면 거짓이다.
    Result<bool> SnapOne(const FoliagePaintType& type, FoliageSurfaceTracer& tracer,
                         Target& target) noexcept;

    // 자리가 다른 칸인 식생을 모두 그 칸으로 보낸다.
    Result<void> CrossCells() noexcept;
    // 같은 묶음에서 같은 칸으로 가는 것을 한꺼번에 보낸다.
    Result<void> CrossTo(Span<const Crossing> crossings) noexcept;
    // from과 스트리밍 값이 같고 번호가 number인 칸이다. 없으면 만든다.
    Result<ObjectHandle> CellBeside(const Cell& from, const IntVec2& number) noexcept;

    // 자리에 맞는 칸으로 옮기고 기록한다. 번호가 바뀐 식생을 keys에 담는다. 바뀐 것이 없으면
    // 거짓이다. 거짓이거나 실패하면 부르는 쪽이 Revert한다.
    Result<bool> Commit(Array<FoliageKeyChange>& changedKeys) noexcept;
    void Revert() noexcept;

    World& world;
    FoliageChangeSink& sink;
    // 기록기가 바꾼 것을 알릴 곳이다. 여기서 찾지는 않는다.
    FoliageInstanceSearch search;
    FoliageStrokeEdits edits;
    // 칸을 넘을 때 새 칸을 찾는다.
    FoliageCellTable cellTable;
    Array<Cell> cells{FoliageAllocator()};
    // 칸 컴포넌트로 cells의 번호를 찾는다. 이미 없는 칸은 들지 않는다.
    HashMap<ObjectHandle, usize> cellNumbers{FoliageAllocator()};
    Array<Target> targets{FoliageAllocator()};
    // targets의 original과 key다. 붙일 면을 찾을 때 뺀다.
    HashSet<FoliageInstanceKey> keys{FoliageAllocator()};
    // 새로 만든 칸 Actor다.
    Array<ObjectHandle> spawnedCells{FoliageAllocator()};
    usize refusedByLevel = 0;
    bool isDuplicated = false;
    // Remove가 지운 것이 있는지다. 되돌릴 처음 값이 없으므로 그 뒤의 Move와 상관없이 바뀐 것이다.
    bool hasRemoved = false;
    // 거짓이면 식생이 칸 밖으로 나가도 그 칸에 둔다.
    bool canCrossCells = true;
    // 처음 값과 다르게 만들었는지다.
    bool isChanged = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
