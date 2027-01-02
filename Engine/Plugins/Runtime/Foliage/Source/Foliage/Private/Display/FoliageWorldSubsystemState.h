#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/UniquePtr.h>
#include <Foliage/Cells/FoliagePlacedInstance.h>
#include <Foliage/Display/FoliageWorldSubsystem.h>
#include <Foliage/FoliageAllocator.h>
#include <Foliage/FoliageConsoleValues.h>

#include "FoliageActorLinks.h"
#include "FoliageDisplayCell.h"
#include "FoliageLiveTypes.h"

namespace rocks {

class FoliageCellComponent;
class InstancedStaticMeshInstances;
struct ComponentAssetReady;

// FoliageWorldSubsystem의 내부다(Docs/Design/Foliage 8.5절).
struct FoliageWorldSubsystem::State {
    // 컴포넌트가 어느 칸의 어느 부분인지다.
    struct PartPlace {
        ObjectHandle cell;
        uint32 block = 0;
        uint32 part = 0;
    };

    // 묶음 하나를 놓는 동안의 값이다.
    struct Placement {
        FoliageDisplayCell& cell;
        FoliageDisplayBlock& block;
        uint32 blockIndex = 0;
    };

    explicit State(World& owner) noexcept : world(owner) {
    }

    // --- 칸과 타입(FoliageDisplayCells.cpp) ---

    FoliageDisplayCell* Find(ObjectHandle component) const noexcept;
    void Register(const FoliageCellComponent& component) noexcept;
    void Unregister(ObjectHandle component) noexcept;
    void Clear() noexcept;

    // 칸의 지금 값을 읽어 표시 Actor와 묶음 표에 옮긴다. 칸이 사라졌으면 거짓이다.
    bool SyncCell(FoliageDisplayCell& cell) noexcept;
    // component의 타입 표와 묶음의 판을 읽는다. 할당 실패는 거짓이다.
    bool ReadBlocks(const FoliageCellComponent& component) noexcept;
#if ROCKS_WITH_EDITOR_DATA
    // 마지막 Tick 뒤에 바뀐 칸이 있는지다. 지운 식생의 충돌이 아직 남아 있을 수 있다.
    bool HasUnshownEdits() const noexcept;
#endif
    // 읽은 표에 cell의 묶음을 맞춘다. 새 타입은 요청한다.
    void SyncBlocks(FoliageDisplayCell& cell) noexcept;
    void ResetBlock(FoliageDisplayCell& cell, uint32 block) noexcept;
    void RequestType(FoliageDisplayCell& cell, uint32 block) noexcept;
    // ComponentAssetLoader의 통지다.
    static void OnTypeReady(const ComponentAssetReady& ready) noexcept;
    void ReceiveType(const ComponentAssetReady& ready) noexcept;
    // block의 저장된 타입을 읽은 결과를 받는다. 편집하는 값이 있으면 적어 두기만 한다.
    void SetCooked(FoliageDisplayBlock& block, FoliageDisplayState state,
                   SharedPtr<const FoliageTypeValues> values,
                   const FoliageTypeReadFailure& failure) noexcept;
    // block이 values를 보이게 한다. 컴포넌트는 다음 Tick이 고친다. 지금과 같으면 다시 만들지
    // 않는다.
    void ShowType(FoliageDisplayBlock& block, FoliageDisplayState state,
                  SharedPtr<const FoliageTypeValues> values) noexcept;
#if ROCKS_WITH_EDITOR_DATA
    // 편집하는 타입이 바뀐 묶음을 고친다. 메모리가 없어 다음 Tick에 다시 해야 하면 거짓이다.
    bool SyncLiveTypes() noexcept;
#endif
    void WarnType(const AssetId& type, const FoliageTypeReadFailure& failure) noexcept;

    // --- 인스턴스(FoliageDisplayBlocks.cpp) ---

    void Tick() noexcept;
    // 콘솔 변수가 바뀌었으면 영향받는 묶음을 다시 놓게 하거나 거리를 다시 준다.
    void ReadConsole() noexcept;
    // 묶음을 놓고 놓은 수를 돌려준다. 실패하면 Error를 남기고 그 묶음을 비운다.
    usize PlaceBlock(const Placement& at) noexcept;
    Result<usize> TryPlaceBlock(const Placement& at) noexcept;
    // 놓을 식생의 번호를 kept에 담는다.
    Result<void> SelectInstances(const Placement& at) noexcept;
    // parts의 index 번에 plants의 식생을 조각 piece로 놓는다. 없으면 컴포넌트를 만든다.
    Result<void> PlacePart(const Placement& at, usize index, uint32 piece,
                           Span<const uint32> plants) noexcept;
    // 묶음의 모든 부분에 구운 자료에서 찾을 자리를 쓴다. 인스턴스를 놓을 때마다 부른다.
    void WriteOrigins(const Placement& at) noexcept;
    Result<ObjectHandle> AddPart(const Placement& at, InstancedStaticMeshInstances&& instances,
                                 uint32 part, uint32 piece) noexcept;
    Result<ObjectHandle> EnsureActor(FoliageDisplayCell& cell) noexcept;
    // 부분들을 first부터 끝까지 지운다.
    void DestroyParts(FoliageDisplayBlock& block, usize first) noexcept;

    Optional<FoliageInstancePlace> FindInstance(ObjectHandle component, int32 index) noexcept;
#if ROCKS_WITH_EDITOR_DATA
    // sources의 식생 번호를 out에 담는다. 쿠킹한 칸이면 비운다.
    Result<void> CopyIds(const Placement& at, Span<const uint32> sources,
                         Array<uint32>& out) noexcept;
    Optional<FoliageDisplayedInstance> FindDisplayed(ObjectHandle cell, uint32 block,
                                                     uint32 id) const noexcept;
#endif
    Result<void> RemoveInstance(ObjectHandle component, int32 index) noexcept;
    // 부분의 인스턴스 하나를 없앤다. 끝의 것이 그 자리로 온다.
    Result<void> RemovePartInstance(FoliageDisplayPart& part, usize index) noexcept;
#if ROCKS_WITH_EDITOR_DATA
    void SetPickable(bool pickable) noexcept;
    // Actor로 놓은 식생의 지금 자리다. 표를 만든 뒤에 지운 것이면 비움이다.
    Optional<FoliageInstancePlace> FindActorInstance(ObjectHandle actor) const noexcept;
    ObjectHandle FindActor(ObjectHandle cell, uint32 block, uint32 id) const noexcept;
    // 식생 번호로 묶음 안의 자리를 다시 찾는다. 없으면 거짓이다.
    bool RefreshPlace(FoliageInstancePlace& place) const noexcept;
#endif
    FoliageDisplayPart* FindPart(const PartPlace& place) const noexcept;

    bool IsGameWorld() const noexcept {
        return world.Kind() == WorldKind::Game || world.Kind() == WorldKind::Tryout;
    }

    World& world;
    // 등록한 차례다. 만드는 차례이기도 하다.
    Array<UniquePtr<FoliageDisplayCell>> cells{FoliageAllocator()};
    HashMap<ObjectHandle, FoliageDisplayCell*> cellsByComponent{FoliageAllocator()};
    HashMap<ObjectHandle, PartPlace> partsByComponent{FoliageAllocator()};
    // 칸이 등록을 풀어 다음 Tick에 지울 표시 Actor다. hook 안에서는 World를 바꾸지 않는다.
    Array<ObjectHandle> retiredActors{FoliageAllocator()};
#if ROCKS_WITH_EDITOR_DATA
    FoliageActorLinks actorLinks;
    FoliageLiveTypes liveTypes;
    // 등록된 FoliagePaletteActor, FoliageVolume, FoliageBlockingVolume이다.
    Array<ObjectHandle> palettes{FoliageAllocator()};
    Array<ObjectHandle> volumes{FoliageAllocator()};
    Array<ObjectHandle> blockingVolumes{FoliageAllocator()};
    bool isPickable = false;
    // SyncLiveTypes가 한 번 쓰고 버리는 자리다.
    Array<AssetId> scratchChanged{FoliageAllocator()};
#endif
    // Warning을 남긴 타입이다. 읽히면 뺀다.
    Array<AssetId> warnedTypes{FoliageAllocator()};
    FoliageConsoleValues console;
    // console을 읽은 적이 있는지다.
    bool isConsoleRead = false;
    bool isDensityPaused = false;
    bool hasPending = false;
    bool isLoaderWarned = false;
    // 한 번 쓰고 버리는 자리다. 묶음마다 새로 할당하지 않게 둔다.
    Array<AssetId> scratchTypes{FoliageAllocator()};
    Array<uint64> scratchRevisions{FoliageAllocator()};
    Array<bool> scratchFilled{FoliageAllocator()};
    Array<FoliagePlacedInstance> scratchPlaced{FoliageAllocator()};
    Array<uint32> scratchKept{FoliageAllocator()};
};

} // namespace rocks
