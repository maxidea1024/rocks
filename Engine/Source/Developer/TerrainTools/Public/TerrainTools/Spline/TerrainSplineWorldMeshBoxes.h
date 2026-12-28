#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetRuntime/AssetManager.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Spline/TerrainSplineMeshBoxes.h>
#include <World/SceneComponent.h>

namespace rocks {

class World;

// World의 메시 컴포넌트가 쓰는 것과 같은 에셋에서 메시의 상자를 읽는다(Docs/Design/Terrain
// 8.13.6절). 처음 물으면 읽기를 시작하고 NotReady다. 다 읽으면 ReadySerial이 오르므로 그때 다시
// 묻는다. 상자만 적어 두고 에셋은 바로 놓는다.
//
// 사용 예(World마다 하나):
//   TerrainSplineWorldMeshBoxes boxes(world);
//   PlanTerrainSplineMeshes(network, boxes, plan);        // 읽는 중인 메시가 있으면 plan.isWaiting
//   if (boxes.ReadySerial() != seen) { /* 다시 계산한다 */ }
//
// 수명: World보다 먼저 부순다. World의 게임 스레드 전용이다.
class ROCKS_TERRAINTOOLS_API TerrainSplineWorldMeshBoxes final : public TerrainSplineMeshBoxes {
public:
    explicit TerrainSplineWorldMeshBoxes(World& world) noexcept;
    ~TerrainSplineWorldMeshBoxes();

    TerrainSplineWorldMeshBoxes(const TerrainSplineWorldMeshBoxes&) = delete;
    TerrainSplineWorldMeshBoxes& operator=(const TerrainSplineWorldMeshBoxes&) = delete;

    // 오류: 읽는 중 NotReady, World에 에셋을 읽는 곳(ComponentAssetLoader의 AssetManager)이 없으면
    // DependencyFailed, 그 밖은 에셋을 읽지 못한 까닭이다. 실패는 Retry나 PackagesChanged까지
    // 되풀이해 읽지 않는다.
    Result<ComponentBounds> Find(const SoftObjectRef<StaticMesh>& mesh) noexcept override;

    void SetBlocking(bool isBlocking) noexcept override {
        isBlocking_ = isBlocking;
    }

    uint64 ReadySerial() const noexcept override {
        return readySerial_;
    }

    // World의 컴포넌트가 옛 판을 아직 쥐고 있으면 다시 읽어도 옛 상자다. 화면의 메시도 옛것이라
    // 둘은 맞는다. 레벨을 다시 열면 둘 다 새것이 된다.
    bool PackagesChanged(Span<const AssetId> packages) noexcept override;

    void Retry() noexcept override;

private:
    // 준비 callback이 보는 창이다. 부서진 뒤에 온 것은 lease를 놓기만 한다.
    struct Inbox {
        TerrainSplineWorldMeshBoxes* owner = nullptr;
    };

    enum class State : uint8 {
        Loading,
        Ready,
        Failed,
    };

    struct Entry {
        AssetId asset;
        State state = State::Loading;
        ErrorCode error = ErrorCode::None;
        ComponentBounds bounds;
        // 지금 요청의 번호다. 옛 요청의 callback을 거른다.
        uint64 request = 0;
        // 읽는 동안만 쥔다. 놓으면 요청이 취소된다.
        LoadTicket ticket;
    };

    Entry* FindEntry(const AssetId& asset) noexcept;

    // 읽기 시작한다. 이미 상주하거나 기다릴 수 있으면 바로 읽는다.
    void Start(AssetManager& manager, Entry& entry) noexcept;
    // 다 읽으면 OnReady가 불리게 한다. 오류: 요청이나 등록의 오류, 할당 실패.
    Result<void> Request(AssetManager& manager, Entry& entry) noexcept;
    // 기다려도 되는 자리에서 기다린다. 거짓이면 기다릴 수 없어 아무것도 하지 않았다.
    bool Wait(AssetManager& manager, Entry& entry) noexcept;

    // 다 읽었다. request가 다르면 그 사이에 버린 요청이다.
    void OnReady(const AssetId& asset, uint64 request, Result<AssetLease> lease) noexcept;

    static void Read(AssetManager& manager, const AssetLease& lease, Entry& entry) noexcept;
    static void Fail(Entry& entry, ErrorCode error) noexcept;

    World& world_;
    Array<Entry> entries_{TerrainAllocator()};
    SharedPtr<Inbox> inbox_;
    uint64 readySerial_ = 0;
    uint64 nextRequest_ = 0;
    bool isBlocking_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
