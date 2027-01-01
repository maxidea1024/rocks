#pragma once

#include <AssetRuntime/AssetManager.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderLane.h>
#include <RenderBase/RenderNotices.h>
#include <WorldIntegration/Meshes/MeshCardsRenderDesc.h>
#include <WorldIntegration/Meshes/MeshDistanceFieldRenderDesc.h>
#include <WorldIntegration/Meshes/MeshPolyteRenderDesc.h>
#include <WorldIntegration/Meshes/MeshRenderInfo.h>
#include <WorldIntegration/Meshes/SkinnedMeshRenderDesc.h>
#include <WorldIntegration/Meshes/StaticMeshRenderDesc.h>
#include <WorldIntegration/Streaming/StreamedBulkRenderStreamSource.h>

namespace rocks {

class Package;

// 렌더 메시 키(에셋, LOD, 종류, 판)마다 LOD 덩어리 버퍼 하나와 렌더 메시 기술을 만드는 캐시다
// (Docs/Design/Renderer 23.7절 RS0b4a, 38.5d절 RS12d2 — TextureRenderCache와 같은 수명·통지 규칙).
// 정적 메시는 StaticMesh LOD 0(MakeStaticMeshRenderDesc), skinned는 SkeletalMesh의 그 LOD(morph
// CSR을 덩어리 뒤에 붙인다 — MakeSkinnedMeshRenderDesc)다. 거리장을 쿠킹한 정적 메시는 기술에
// 거리장이 붙고(37.5b절), 고운 mip은 렌더러가 스트리밍 소스로 읽는다. 두 종류 모두 LOD 0에는
// 쿠킹한 Polyte도 같은 방식으로 붙는다(Docs/Design/Polyte 4.1절). 소스는 공유 계수라서, 렌더러에 간
// 추가마다 NoteAddSent를, 거부된 packet이면 NoteAddUnsent를 부른다. 같은 판의 LOD들은 거리장 소스
// 하나를 함께 쓰고 기술에 같은 모양 열쇠를 싣는다(렌더러가 거리장과 카드를 한 벌만 갖는다 —
// 53.14.6절).
//
// 사용 예(게임 lane — 렌더 lane 소유자):
//   MeshRenderCache meshes(allocator, assets.Manager(), lane);
//   const RenderMeshKey key{meshId, 0, RenderMeshKind::Static};
//   meshes.Acquire(key);
//   // 프레임마다(에셋 Pump 뒤): meshes.HandleNotices(notices); meshes.Update();
//   MeshRenderInfo info;
//   if (meshes.Find(key, info) && info.desc != nullptr) { meshAdd.desc = *info.desc; }
//   // 다 쓰면(메시 제거 packet 뒤): meshes.Release(key);
//   // 엔진 종료 hook BeginShutdown: meshes.Shutdown();
//
// 스레드: 게임 lane(AssetManager 소유 스레드) 전용이다.
// 수명: TextureRenderCache와 같다 — allocator는 다른 스레드의 해제를 허용해야 하고(RenderBlob),
// 준비 callback이 이 객체를 가리키므로 AssetManager Shutdown이 끝날 때까지 산다. lease·티켓은
// Shutdown에서 놓는다.
class ROCKS_WORLDINTEGRATION_API MeshRenderCache {
public:
    MeshRenderCache(Allocator& allocator, AssetManager& manager, render::RenderLane& lane) noexcept;
    // Shutdown을 부른다.
    ~MeshRenderCache() noexcept;

    MeshRenderCache(const MeshRenderCache&) = delete;
    MeshRenderCache& operator=(const MeshRenderCache&) = delete;

    // key 사용자를 하나 더한다. 첫 사용자면 에셋을 요청하고(기대 타입 — 정적 StaticMesh, skinned
    // SkeletalMesh) 준비 callback을 건다(항목 Loading). 같은 에셋의 다른 LOD·종류는 다른 항목이다.
    // held가 있으면 요청하지 않고 그 lease를 복제해 그 객체를 올린다(key.version이
    // held->Object()여야 한다). 판이 다른 항목은 서로 바꾸지 않는다 — 옛 판은 마지막 사용자가 놓을
    // 때까지 산다. 오류: null 에셋·held와 다른 version InvalidArgument, Shutdown 뒤 ShuttingDown,
    // AssetManager 요청·등록·복제 오류(항목을 만들지 않는다), 할당 실패.
    Result<void> Acquire(const RenderMeshKey& key, const AssetLease* held = nullptr) noexcept;
    // key 사용자를 하나 뺀다. 0이면 버퍼 handle을 Retire하고 lease·티켓을 놓은 뒤 항목을 지운다
    // (Retire 게시 실패는 Warning). 오류: 모르는 키 NotFound.
    Result<void> Release(const RenderMeshKey& key) noexcept;
    // lease가 온 Loading 항목을 올린다: LOD 덩어리를 읽어 버퍼 handle을 예약하고 기술을 만든 뒤
    // byte를 복사해 PostResource(CreateRenderBufferOnLane) — Uploading이다. 실패하면 Failed(예약한
    // handle은 Retire)이고 Warning이다(범위 밖 LOD·덩어리 크기 불일치·빈 LOD CorruptData, 기술 계약
    // 위반 InvalidArgument). LOD가 하나도 없는 메시는 로그 없이 Empty다. 처리한 항목 수를 돌려준다.
    uint32 Update() noexcept;
    // 캐시 handle의 ResourceReady는 Ready, ResourceFailed는 Failed로 바꾼다. 바뀐 항목 수다.
    uint32 HandleNotices(Span<const render::RenderNotice> notices) noexcept;
    // key 항목의 표시 값이다. 항목이 없으면 false다.
    bool Find(const RenderMeshKey& key, MeshRenderInfo& out) const noexcept;
    // 이 키의 기술을 실은 추가를 packet에 넣었다(제출 전 한 번)·그 packet이 거부됐다. 거리장과
    // Polyte 소스의 렌더러 참조를 더하고 뺀다(소스가 없으면 무동작).
    void NoteAddSent(const RenderMeshKey& key) noexcept;
    void NoteAddUnsent(const RenderMeshKey& key) noexcept;
    // 거리장 스트리밍 소스다(시험·진단 — 없으면 null).
    const StreamedBulkRenderStreamSource*
    DistanceFieldSourceOf(const RenderMeshKey& key) const noexcept;
    // Polyte page의 스트리밍 소스다(시험·진단 — 없으면 null).
    const StreamedBulkRenderStreamSource* PolyteSourceOf(const RenderMeshKey& key) const noexcept;
    // 모든 handle을 Retire한 뒤 lease·티켓을 놓는다. 이후 Acquire는 ShuttingDown이다.
    void Shutdown() noexcept;

    bool IsShutDown() const noexcept {
        return shutDown_;
    }

    // 메시를 이 manager에서 읽는가다. Acquire의 held는 이 manager의 lease여야 한다.
    bool UsesAssetManager(const AssetManager& manager) const noexcept {
        return &manager == &manager_;
    }

    uint32 Count() const noexcept {
        return static_cast<uint32>(entries_.Count());
    }

    uint32 CountIn(MeshRenderState state) const noexcept;
    uint32 UsersOf(const RenderMeshKey& key) const noexcept;

private:
    struct Entry {
        uint64 serial = 0;
        uint32 users = 0;
        LoadTicket ticket;
        AssetLease lease;
        MeshRenderInfo info;
        // 기술 저장소다(항목이 옮겨져도 desc 주소가 그대로다 — 종류에 맞는 하나만 있다).
        UniquePtr<StaticMeshRenderStreams> staticStreams;
        UniquePtr<SkinnedMeshRenderStreams> skinnedStreams;
        // 거리장 기술과 고운 mip의 소스다. 소스는 distanceFieldSources_의 것을 빌리고,
        // distanceFieldObject가 그 열쇠다(null이면 세지 않았다).
        UniquePtr<MeshDistanceFieldRenderStorage> distanceField;
        UniquePtr<MeshCardsRenderStorage> cards;
        ObjectHandle distanceFieldObject{};
        StreamedBulkRenderStreamSource* distanceFieldSource = nullptr;
        // Polyte 기술과 루트가 아닌 page의 소스다(이 항목이 참조 하나를 쥔다).
        UniquePtr<MeshPolyteRenderStorage> polyte;
        StreamedBulkRenderStreamSource* polyteSource = nullptr;
    };

    // 에셋 객체(판)마다 하나인 거리장 소스다. LOD마다 두면 먼저 올린 LOD가 빠질 때 소스가 닫혀,
    // 렌더러가 나눠 쓰는 거리장이 고운 mip을 다시 읽지 못한다.
    struct DistanceFieldSource {
        // 참조 하나를 쥔다. 열지 못했으면 null이다(그 판의 모든 LOD가 가장 거친 mip만 쓴다).
        StreamedBulkRenderStreamSource* source = nullptr;
        // 이 소스를 쓰는 항목 수다.
        uint32 users = 0;
    };

    // reported: 실패의 원인을 이미 Error로 남겼다(AssetDiagnostic::reported).
    void OnReady(const RenderMeshKey& key, uint64 serial, Result<AssetLease> lease,
                 bool reported) noexcept;
    void Upload(const RenderMeshKey& key, Entry& entry) noexcept;
    // 쿠킹한 Polyte의 표와 루트 page를 entry.polyte로 옮기고 desc가 그것을 가리키게 한다. parts는
    // 스트리밍할 page다(AssetManager::With를 나온 뒤 OpenPolyteSource가 소스를 연다). 오류: 기록이
    // 틀린 Polyte CorruptData, bulk 읽기 오류, 할당 실패.
    Result<void> AttachPolyte(const Package& package, const MeshPolyte& polyte, Entry& entry,
                              render::RenderMeshDesc& desc,
                              Array<StreamedBulkRenderStreamSource::Part>& parts) noexcept;
    void Fail(const RenderMeshKey& key, Entry& entry, ErrorCode error) noexcept;
    void RetireHandle(const RenderMeshKey& key, Entry& entry) noexcept;
    // 고운 mip의 소스를 열거나, 같은 판의 다른 LOD가 연 것을 함께 쓴다. 열지 못하면 가장 거친 mip만
    // 쓰고 Warning이다(판마다 한 번).
    void OpenDistanceFieldSource(const RenderMeshKey& key, Entry& entry,
                                 Span<const StreamedBulkRenderStreamSource::Part> parts) noexcept;
    // 루트가 아닌 page의 소스를 연다. 열지 못하면 Polyte를 빼고(보통 메시로 그린다) Warning이다.
    void OpenPolyteSource(const RenderMeshKey& key, Entry& entry,
                          Span<const StreamedBulkRenderStreamSource::Part> parts) noexcept;
    void ReleaseSources(Entry& entry) noexcept;

    static uint64 HandleKey(render::RenderHandle handle) noexcept {
        return (static_cast<uint64>(handle.slot.index) << 32) | handle.slot.generation;
    }

    Allocator& allocator_;
    AssetManager& manager_;
    render::RenderLane& lane_;
    HashMap<RenderMeshKey, Entry, RenderMeshKeyHash> entries_;
    HashMap<uint64, RenderMeshKey> handles_;
    HashMap<ObjectHandle, DistanceFieldSource> distanceFieldSources_;
    uint64 nextSerial_ = 1;
    bool shutDown_ = false;
};

} // namespace rocks
