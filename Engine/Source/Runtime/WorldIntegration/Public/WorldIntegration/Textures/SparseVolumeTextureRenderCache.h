#pragma once

#include <AssetRuntime/AssetManager.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <RenderData/RenderSparseVolumeTextureDesc.h>
#include <Texture/SparseVolumeTextureData.h>
#include <WorldIntegration/Textures/SparseVolumeTextureRenderInfo.h>
#include <WorldIntegration/Textures/StreamedBulkSparseVolumeTextureStreamSource.h>

namespace rocks {

class Package;
class SparseVolumeTexture;

// SVT 에셋(AssetId)마다 렌더러 추가 desc 하나를 만드는 캐시다(Docs/Design/Renderer 48.9절 10 —
// SVT3b, TextureRenderCache와 같은 모양). 쓰는 쪽(RenderSceneConnection)이 Acquire로 사용을 알리면
// 에셋을 요청하고, 패키지가 공개되면 프레임마다 상주 bulk를 캐시 저장소에 풀어
// (DecodeSparseVolumeTextureFrame — 검증을 포함한다) RootOnly desc와 StreamedBulk 소스를 만든다.
// 쓰는 쪽은 Find의 desc를 추가 packet에 값으로 싣는다. 렌더러는 추가 때 배열을 복사하고 root 밖
// tile은 소스로 읽는다.
//
// 사용 예(게임 lane):
//   SparseVolumeTextureRenderCache cache(allocator, assets.Manager());
//   cache.Acquire(svtId);
//   // 프레임마다(에셋 Pump 뒤): cache.Update();
//   SparseVolumeTextureRenderInfo info;
//   if (cache.Find(svtId, info) && info.desc != nullptr) { /* 추가 packet + NoteAddSent */ }
//   // 다 쓰면(렌더러 제거가 받아들여지고 lane 표지가 도달한 뒤): cache.Release(svtId);
//   // 엔진 종료 hook BeginShutdown: cache.Shutdown();
//
// 스레드: 게임 lane(AssetManager 소유 스레드) 전용이다. 함수는 재진입하지 않는다.
// 수명:
// - 준비 callback이 이 객체를 가리키므로 캐시는 AssetManager Shutdown이 끝날 때까지 산다. Release·
//   Shutdown 뒤 늦게 온 callback은 무동작이다.
// - 소스는 공유 계수다(StreamedBulkSparseVolumeTextureStreamSource): 렌더러에 간 추가마다
//   NoteAddSent가 참조를 더하고(거부된 packet은 NoteAddUnsent), 렌더러가 OnRendererReleased로
//   놓는다. 마지막 Release·Shutdown은 소스의 StreamedBulk를 놓고(Detach) 캐시 참조를 놓는다 —
//   렌더러가 아직 쥔 소스는 렌더러가 놓을 때 사라진다.
class ROCKS_WORLDINTEGRATION_API SparseVolumeTextureRenderCache {
public:
    SparseVolumeTextureRenderCache(Allocator& allocator, AssetManager& manager) noexcept;
    // Shutdown을 부른다.
    ~SparseVolumeTextureRenderCache() noexcept;

    SparseVolumeTextureRenderCache(const SparseVolumeTextureRenderCache&) = delete;
    SparseVolumeTextureRenderCache& operator=(const SparseVolumeTextureRenderCache&) = delete;

    // svt 사용자를 하나 더한다. 첫 사용자면 에셋을 요청하고(기대 타입 SparseVolumeTexture) 준비
    // callback을 건다 — 항목은 Loading이다. 오류: null id InvalidArgument, Shutdown 뒤
    // ShuttingDown, AssetManager RequestAsset·OnReady의 오류(항목을 만들지 않는다), 할당 실패.
    Result<void> Acquire(AssetId svt) noexcept;

    // svt 사용자를 하나 뺀다. 0이면 소스를 놓고(Detach·Drop) lease·티켓·사본을 놓은 뒤 항목을
    // 지운다. 렌더러가 아직 desc를 쓰지 않을 때(제거 packet 뒤 lane 표지) 부른다. 오류: 모르는 id
    // NotFound.
    Result<void> Release(AssetId svt) noexcept;

    // lease가 온 Loading 항목의 desc를 만든다(Ready, 실패면 Failed와 Warning). 이번 호출에서
    // 처리한 항목 수를 돌려준다. Shutdown 뒤 무동작이다.
    uint32 Update() noexcept;

    // svt 항목의 값을 out에 쓴다. 항목이 없으면 false다(out은 그대로).
    bool Find(AssetId svt, SparseVolumeTextureRenderInfo& out) const noexcept;

    // 추가 packet 하나에 svt의 desc를 실었다(제출 전)·그 packet이 거부됐다. 소스 참조를 더하고
    // 뺀다(소스가 없거나 항목이 없으면 무동작).
    void NoteAddSent(AssetId svt) noexcept;
    void NoteAddUnsent(AssetId svt) noexcept;

    // 모든 소스를 놓고 lease·티켓을 놓는다. 이후 Acquire는 ShuttingDown, Update는 무동작이다. 두
    // 번째 호출은 무동작이다.
    void Shutdown() noexcept;

    bool IsShutDown() const noexcept {
        return shutDown_;
    }

    uint32 Count() const noexcept {
        return static_cast<uint32>(entries_.Count());
    }

    // svt의 사용자 수다(항목이 없으면 0).
    uint32 UsersOf(AssetId svt) const noexcept;

    // svt 항목의 소스다(없으면 null — 시험·진단).
    const StreamedBulkSparseVolumeTextureStreamSource* SourceOf(AssetId svt) const noexcept;

private:
    struct AssetIdHash {
        uint64 operator()(const AssetId& id) const noexcept {
            return Hash<Guid>{}(id.value);
        }
    };

    // desc와 그 배열이다(프레임 span이 data와 mips를 가리킨다).
    struct Storage {
        explicit Storage(Allocator& allocator) noexcept
            : data(allocator), frames(allocator), placements(allocator), mips(allocator) {
        }

        render::RenderSparseVolumeTextureDesc desc;
        Array<SparseVolumeTextureFrameData> data;
        Array<render::RenderSparseVolumeTextureFrameDesc> frames;
        Array<SparseVolumeTextureFramePlacement> placements;
        Array<render::RenderSparseVolumeMipPages> mips;
        int32 mipCount = 0;
    };

    struct Entry {
        // 준비 callback이 항목을 알아보는 순번이다.
        uint64 serial = 0;
        uint32 users = 0;
        LoadTicket ticket;
        AssetLease lease;
        SparseVolumeTextureRenderInfo info;
        UniquePtr<Storage> storage;
        StreamedBulkSparseVolumeTextureStreamSource* source = nullptr;
    };

    void OnReady(AssetId svt, uint64 serial, Result<AssetLease> lease) noexcept;
    void Build(AssetId svt, Entry& entry) noexcept;
    // 에셋 프레임의 상주 bulk를 package에서 읽어 storage에 풀고 desc를 만들며 프레임 bulk를 bulks에
    // 모은다(소스는 아직 없다). 오류: 프레임 없음·형식·mip 수 불일치·상주 bulk 손상 CorruptData,
    // 상주 bulk 읽기 오류(서버 쿠킹처럼 비어 있으면 InvalidArgument), 할당 실패.
    static Result<void>
    Fill(const SparseVolumeTexture& asset, const Package& package, Storage& storage,
         Array<StreamedBulkSparseVolumeTextureStreamSource::Frame>& bulks) noexcept;
    // 소스를 놓는다(Detach·캐시 참조 Drop).
    static void ReleaseSource(Entry& entry) noexcept;

    Allocator& allocator_;
    AssetManager& manager_;
    HashMap<AssetId, Entry, AssetIdHash> entries_;
    uint64 nextSerial_ = 1;
    bool shutDown_ = false;
};

} // namespace rocks
