#pragma once

#include <AssetRuntime/AssetManager.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderLane.h>
#include <RenderBase/RenderNotices.h>
#include <WorldIntegration/Meshes/StaticMeshRenderDesc.h>
#include <WorldIntegration/Meshes/StaticMeshRenderInfo.h>

namespace rocks {

struct CpuSkinMesh;
struct SkinningMatrix;

// 정적 메시 에셋(AssetId)마다 LOD 0 덩어리 버퍼 하나와 렌더 메시 기술을 만드는 캐시다
// (Docs/Design/Renderer 23.7절 RS0b4a — TextureRenderCache와 같은 수명·통지 규칙). LOD
// 선택·스트리밍은 RS 후속이다.
//
// 사용 예(게임 lane — 렌더 lane 소유자):
//   StaticMeshRenderCache meshes(allocator, assets.Manager(), lane);
//   meshes.Acquire(meshId);
//   // 프레임마다(에셋 Pump 뒤): meshes.HandleNotices(notices); meshes.Update();
//   StaticMeshRenderInfo info;
//   if (meshes.Find(meshId, info) && info.desc != nullptr) { meshAdd.desc = *info.desc; }
//   // 다 쓰면(메시 제거 packet 뒤): meshes.Release(meshId);
//   // 엔진 종료 hook BeginShutdown: meshes.Shutdown();
//
// 스레드: 게임 lane(AssetManager 소유 스레드) 전용이다.
// 수명: TextureRenderCache와 같다 — allocator는 다른 스레드의 해제를 허용해야 하고(RenderBlob),
// 준비 callback이 이 객체를 가리키므로 AssetManager Shutdown이 끝날 때까지 산다. lease·티켓은
// Shutdown에서 놓는다.
class ROCKS_WORLDINTEGRATION_API StaticMeshRenderCache {
public:
    StaticMeshRenderCache(Allocator& allocator, AssetManager& manager,
                          render::RenderLane& lane) noexcept;
    // Shutdown을 부른다.
    ~StaticMeshRenderCache() noexcept;

    StaticMeshRenderCache(const StaticMeshRenderCache&) = delete;
    StaticMeshRenderCache& operator=(const StaticMeshRenderCache&) = delete;

    // mesh 사용자를 하나 더한다. 첫 사용자면 에셋을 요청하고(기대 타입 StaticMesh) 준비 callback을
    // 건다(항목 Loading). 오류: null id InvalidArgument, Shutdown 뒤 ShuttingDown, AssetManager
    // 요청·등록 오류(항목을 만들지 않는다), 할당 실패.
    Result<void> Acquire(AssetId mesh, AssetId skinnedSource = {}) noexcept;
    Result<void> UpdateSkin(AssetId instance, Span<const SkinningMatrix> pose,
                            Span<const float> morphWeights) noexcept;
    // mesh 사용자를 하나 뺀다. 0이면 버퍼 handle을 Retire하고 lease·티켓을 놓은 뒤 항목을 지운다
    // (Retire 게시 실패는 Warning). 오류: 모르는 id NotFound.
    Result<void> Release(AssetId mesh) noexcept;
    // lease가 온 Loading 항목을 올린다: LOD 0 덩어리를 읽어 버퍼 handle을 예약하고
    // MakeStaticMeshRenderDesc로 기술을 만든 뒤 byte를 복사해
    // PostResource(CreateRenderBufferOnLane) — Uploading이다. 실패하면 Failed(예약한 handle은
    // Retire)이고 Warning이다(LOD 없음·덩어리 크기 불일치 CorruptData, 기술 계약 위반
    // InvalidArgument). 처리한 항목 수를 돌려준다.
    uint32 Update() noexcept;
    // 캐시 handle의 ResourceReady는 Ready, ResourceFailed는 Failed로 바꾼다. 바뀐 항목 수다.
    uint32 HandleNotices(Span<const render::RenderNotice> notices) noexcept;
    // mesh 항목의 표시 값이다. 항목이 없으면 false다.
    bool Find(AssetId mesh, StaticMeshRenderInfo& out) const noexcept;
    // 모든 handle을 Retire한 뒤 lease·티켓을 놓는다. 이후 Acquire는 ShuttingDown이다.
    void Shutdown() noexcept;

    bool IsShutDown() const noexcept {
        return shutDown_;
    }

    uint32 Count() const noexcept {
        return static_cast<uint32>(entries_.Count());
    }

    uint32 CountIn(StaticMeshRenderState state) const noexcept;
    uint32 UsersOf(AssetId mesh) const noexcept;

private:
    struct AssetIdHash {
        uint64 operator()(const AssetId& id) const noexcept {
            return Hash<Guid>{}(id.value);
        }
    };

    struct Entry {
        uint64 serial = 0;
        uint32 users = 0;
        LoadTicket ticket;
        AssetLease lease;
        StaticMeshRenderInfo info;
        // 기술 저장소다(항목이 옮겨져도 desc 주소가 그대로다).
        UniquePtr<StaticMeshRenderStreams> streams;
        UniquePtr<CpuSkinMesh> skin;
        bool skinned = false;
    };

    void OnReady(AssetId mesh, uint64 serial, Result<AssetLease> lease) noexcept;
    void Upload(AssetId mesh, Entry& entry) noexcept;
    void Fail(AssetId mesh, Entry& entry, ErrorCode error) noexcept;
    void RetireHandle(AssetId mesh, Entry& entry) noexcept;

    static uint64 HandleKey(render::RenderHandle handle) noexcept {
        return (static_cast<uint64>(handle.slot.index) << 32) | handle.slot.generation;
    }

    Allocator& allocator_;
    AssetManager& manager_;
    render::RenderLane& lane_;
    HashMap<AssetId, Entry, AssetIdHash> entries_;
    HashMap<uint64, AssetId> handles_;
    uint64 nextSerial_ = 1;
    bool shutDown_ = false;
};

} // namespace rocks
