#pragma once

// TerrainPolyteSystem의 상태다(Docs/Design/Terrain 16.7절).
#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Polyte/TerrainPolyteGroupState.h>
#include <Terrain/Polyte/TerrainPolyteSettings.h>
#include <Terrain/Polyte/TerrainPolyteSystem.h>
#include <Terrain/TerrainAllocator.h>

#include "TerrainPolyteDrawSettings.h"

namespace rocks {

class AssetManager;
class TerrainInfo;

// TerrainProxy::polyteGroups의 한 원소에서 견주는 값이다.
struct TerrainPolyteSavedGroup {
    AssetId level{};
    IntVec2 firstCell{};
    TerrainPolyteSettings settings;
    ContentHash contentHash;
    bool isEmpty = false;

    friend bool operator==(const TerrainPolyteSavedGroup&,
                           const TerrainPolyteSavedGroup&) noexcept = default;
};

// 이번에 훑는 지형 Actor 하나다.
struct TerrainPolyteProxyInput {
    ObjectHandle proxy{};
    Guid terrain{};
    // 지형의 정점 공간 → world다.
    Transform frame;
    Vec3d actorLocation{};
    bool isMovable = false;
    uint64 materialRevision = 0;
    // 지금 속성과 scale이 정하는 설정이다. 에디터 데이터가 없는 빌드에서는 비어 있고 저장된 묶음을
    // 믿는다. 정할 수 없는 값이면 묶음이 모두 낡은 것이다.
    Optional<TerrainPolyteSettings> settings;
    bool hasInvalidSettings = false;
    Array<TerrainPolyteSavedGroup> saved{TerrainAllocator()};
};

// 지형 색인의 component 하나다.
struct TerrainPolyteRow {
    ObjectHandle proxy{};
    ObjectHandle component{};
    IntVec2 cell{};
};

// 지형 Actor의 메시들을 담는 Actor다.
struct TerrainPolyteHolder {
    ObjectHandle actor{};
    Transform placed;
    bool isMovable = false;
    uint64 visited = 0;
};

// 묶음 하나다.
struct TerrainPolyteEntry {
    // 지형 Actor와 묶음 칸(TerrainPolyteGroups::Cell)이다.
    ObjectHandle proxy{};
    IntVec2 cell{};
    Guid terrain{};
    // 지형 Actor의 자리다. 메시의 머티리얼이 읽는다.
    Vec3d actorLocation{};
    // 묶음의 component다(칸의 행 우선). 섹션의 차례다.
    Array<ObjectHandle> members{TerrainAllocator()};
    IntVec2 firstCell{};
    // 마지막으로 본 입력이다. 모두 그대로면 다시 정하지 않는다.
    uint64 renderRevision = 0;
    uint64 materialRevision = 0;
    uint64 connectionSerial = 0;
    Optional<TerrainPolyteSavedGroup> saved;
    Optional<TerrainPolyteSettings> settings;
    bool hasInvalidSettings = false;
#if ROCKS_WITH_EDITOR_DATA
    // component의 MergedRevision 가운데 가장 큰 값이다. 이것과 members가 그대로면 hash도 맞다.
    uint64 mergedRevision = 0;
    // hashedSettings로 구한 지금 데이터의 해시다. 구할 수 없는 데이터면 isHashed이고 비어 있다.
    Optional<ContentHash> hash;
    TerrainPolyteSettings hashedSettings;
    bool isHashed = false;
    // 데이터가 앞 Tick 뒤로 바뀌지 않았다.
    bool isSettled = false;
    // 해시를 구해야 상태를 정할 수 있다.
    bool needsHash = false;
#endif
    TerrainPolyteGroupState state = TerrainPolyteGroupState::Checking;
    // 메시 component와 그 에셋이다(없으면 null). isLinked면 members가 모두 이것을 가리킨다.
    ObjectHandle mesh{};
    AssetId meshAsset{};
    bool isLinked = false;
    // members의 custom primitive data가 바뀌어 다음 Tick이 메시에 옮긴다.
    bool hasNewCustomPrimitiveData = false;
    uint64 visited = 0;
};

struct TerrainPolyteSystem::State {
    // World API 밖에서 파괴된 지형과 component를 색인에서 뺀다. 이 기능을 쓰는 지형만 본다.
    void PruneTerrains(World& world, TerrainWorldSubsystem& terrains) noexcept;
    // 지형 색인을 훑어 묶음마다 상태를 정한다.
    void Visit(World& world, TerrainWorldSubsystem& terrains) noexcept;
    Result<void> VisitTerrain(World& world, TerrainWorldSubsystem& terrains,
                              const TerrainInfo& info) noexcept;
    // 이번에 훑다 처음 만난 실패를 적는다.
    void NoteFailure(ErrorCode error) noexcept;
    // rows는 지형의 component다((지형 Actor, 칸) 순).
    Result<void> VisitProxy(World& world, const TerrainInfo& info,
                            const TerrainPolyteProxyInput& input,
                            Span<const TerrainPolyteRow> rows) noexcept;
    // 훑다 실패한 지형(proxy가 null이면 모든 지형 Actor)에서 이번에 보지 못한 묶음을 끊고 둔다.
    // 다시 볼 때까지 heightmap으로 그린다.
    void KeepUnvisited(World& world, const Guid& terrain, ObjectHandle proxy) noexcept;
    Result<TerrainPolyteEntry*> FindOrAddEntry(ObjectHandle proxy, IntVec2 cell) noexcept;
    usize LowerBound(ObjectHandle proxy, IntVec2 cell) const noexcept;
    // 입력이 바뀌었으면 묶음을 고치고 상태를 다시 정한다.
    Result<void> RefreshEntry(World& world, const TerrainInfo& info,
                              const TerrainPolyteProxyInput& input,
                              Span<const ObjectHandle> members, IntVec2 firstCell,
                              TerrainPolyteEntry& entry) noexcept;
    // 상태를 정하고 메시를 만들거나, 바꾸거나, 지운다. 다시 해도 같은 실패는 Missing으로 정하고
    // 성공이다. 오류: 다시 해 볼 만한 실패(그 묶음은 끊겨 있다).
    Result<void> ResolveEntry(World& world, TerrainPolyteEntry& entry) noexcept;
    Result<void> TryResolveEntry(World& world, TerrainPolyteEntry& entry) noexcept;
    // 메시가 필요 없는 상태를 정한다. 메시로 그릴 수 있으면 비어 있고 asset이 그 메시다.
    Result<Optional<TerrainPolyteGroupState>> Judge(World& world, TerrainPolyteEntry& entry,
                                                    TerrainPolyteDrawSettings& drawing,
                                                    AssetId& asset) noexcept;
    Result<void> ShowMesh(World& world, TerrainPolyteEntry& entry,
                          const TerrainPolyteDrawSettings& drawing, AssetId asset) noexcept;
    Result<void> AddMesh(World& world, TerrainPolyteEntry& entry, AssetId asset) noexcept;
    // 지형 Actor의 메시 Actor를 지금 자리에 맞춘다. 이동성이 바뀌었으면 지운다.
    void RefreshHolder(World& world, const TerrainPolyteProxyInput& input) noexcept;
    Result<ObjectHandle> EnsureHolderRoot(World& world, ObjectHandle proxy) noexcept;
    // 메시 Actor를 지우고 그 묶음들이 새로 만들게 한다.
    void DropHolderActor(World& world, ObjectHandle proxy, TerrainPolyteHolder& holder) noexcept;
    Result<void> Link(World& world, TerrainPolyteEntry& entry) noexcept;
    // 이 묶음의 메시를 가리키는 component만 끊는다.
    void Unlink(World& world, TerrainPolyteEntry& entry) noexcept;
    void DropMesh(World& world, TerrainPolyteEntry& entry) noexcept;
    // 메시 component가 이 시스템 밖에서 사라졌으면 잊는다. 잊었으면 참이다.
    bool ForgetGoneMesh(World& world, TerrainPolyteEntry& entry) noexcept;
    // 게임이 쿠킹되지 않은 메시를 heightmap으로 그리는 것을 지형마다 한 번 알린다(16.8절).
    void ReportMissingMesh(const World& world, const Guid& terrain) noexcept;
    // 이어진 component의 값이 바뀐 묶음마다 메시에 옮긴다. 옮기지 못하면 다음 Tick에 다시 한다.
    void SyncChangedCustomPrimitiveData(World& world) noexcept;
    // members의 custom primitive data를 메시에 옮긴다. 메시 하나는 값도 하나라, 서로 다르면 0으로
    // 그리고 지형마다 한 번 알린다(Docs/Design/Renderer 58.7절). 오류: component나 메시를 빌리지
    // 못함, 할당 실패.
    Result<void> SyncCustomPrimitiveData(World& world, TerrainPolyteEntry& entry) noexcept;
    // 이번에 훑지 않은 묶음과 Actor를 지운다.
    void DropUnvisited(World& world) noexcept;
#if ROCKS_WITH_EDITOR_DATA
    // 가만히 있는 묶음의 해시를 구하고 상태를 정한다.
    void CheckHashes(World& world, const TerrainWorldSubsystem& terrains) noexcept;
#endif
    void ReportFailure(ErrorCode error) noexcept;

    // (지형 Actor, 묶음 칸) 순이다.
    Array<UniquePtr<TerrainPolyteEntry>> entries{TerrainAllocator()};
    HashMap<ObjectHandle, TerrainPolyteHolder> holders{TerrainAllocator()};
    uint64 visit = 0;
    // 마지막으로 훑은 입력 번호와 렌더 연결이다.
    uint64 inputSerial = 0;
    uint64 connectionSerial = 0;
    // 마지막으로 훑을 때의 AssetManager::CompletedRefreshes다. 없는 메시는 이 값이 바뀌면 다시
    // 찾는다.
    uint64 assetSerial = 0;
    bool hasMissing = false;
    ErrorCode visitError = ErrorCode::None;
    // 쿠킹되지 않은 메시를 알린 지형이다.
    Array<Guid> reportedTerrains{TerrainAllocator()};
    // custom primitive data가 서로 다르다고 알린 지형이다.
    Array<Guid> reportedCustomPrimitiveData{TerrainAllocator()};
    bool hasNewCustomPrimitiveData = false;
    // 번호가 그대로여도 다음 Tick에 훑는다.
    bool needsVisit = true;
    bool isRunning = false;
    // 다음 Tick에 구할 수 있는 해시가 남았다.
    bool hasPendingHashes = false;
    // 병합을 기다리는 해시가 남았다. 프레임을 이어 달라고 하지는 않는다.
    bool hasWaitingHashes = false;
    bool isFailureReported = false;
};

} // namespace rocks
