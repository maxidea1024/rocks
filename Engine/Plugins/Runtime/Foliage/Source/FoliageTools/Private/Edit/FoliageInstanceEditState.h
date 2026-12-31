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
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Foliage/Cells/FoliageInstance.h>
#include <Foliage/FoliageAllocator.h>
#include <FoliageTools/Edit/FoliageInstanceEdit.h>
#include <FoliageTools/Search/FoliageInstanceSearch.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

class FoliageSurfaceTracer;

struct FoliageInstanceEdit::State {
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
    };

    // targets에서 칸과 묶음이 같은 [first, last)다.
    struct Group {
        usize first = 0;
        usize last = 0;
    };

    // 다른 칸으로 보낼 식생이다.
    struct Crossing {
        usize target = 0;
        IntVec2 number{};
    };

    State(World& ownerWorld, FoliageChangeSink& changeSink) noexcept
        : world(ownerWorld), sink(changeSink), search(ownerWorld), edits(ownerWorld, search),
          cellTable(ownerWorld) {
    }

    // keys를 읽어 targets를 칸, 묶음, 식생 번호의 차례로 채운다.
    Result<void> Collect(Span<const FoliageInstanceKey> wanted) noexcept;
    // component의 칸을 찾고, 처음이면 읽는다. 칸이 없으면 cells의 수다.
    Result<usize> FindOrReadCell(ObjectHandle component) noexcept;
    // first가 든 묶음이다.
    Group GroupAt(usize first) const noexcept;

    Result<void> Move(const FoliageEditDelta& delta) noexcept;
    // group의 식생을 values의 값으로 바꾼다. values는 targets의 차례다.
    Result<void> SetGroup(const Group& group, Span<const FoliageInstance> values) noexcept;
    Result<void> Duplicate() noexcept;
    // 묶음의 식생이 놓은 Actor의 클래스다. 하나도 없으면 0이다.
    TypeId ActorClassOf(const Group& group) noexcept;
    Result<void> Remove() noexcept;
    Result<FoliageSnapOutcome> Snap(Span<const FoliagePaintType* const> types) noexcept;
    // 식생 하나를 붙인다. 면이 없으면 거짓이다.
    Result<bool> SnapOne(const FoliagePaintType& type, FoliageSurfaceTracer& tracer,
                         Target& target) noexcept;

    // 자리가 다른 칸인 식생을 모두 그 칸으로 보낸다.
    Result<void> CrossCells() noexcept;
    // 같은 묶음에서 같은 칸으로 가는 것을 한꺼번에 보낸다.
    Result<void> CrossTo(Span<const Crossing> crossings) noexcept;
    // from과 스트리밍 값이 같고 번호가 number인 칸이다. 없으면 만든다.
    Result<ObjectHandle> CellBeside(const Cell& from, const IntVec2& number) noexcept;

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
    // 처음 값과 다르게 만들었는지다.
    bool isChanged = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
