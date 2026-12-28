#pragma once

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/AssetVersionWatch.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Graphics/Device.h>
#include <Object/AssetId.h>
#include <RenderBase/CookedTexture.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderLane.h>
#include <RenderBase/RenderNotices.h>
#include <WorldIntegration/Textures/PlatformTextureSource.h>
#include <WorldIntegration/Textures/TexturePlatformDataVisitor.h>
#include <WorldIntegration/Textures/TextureRenderInfo.h>
#include <WorldIntegration/Textures/TextureStreamer.h>

namespace rocks {

class Package;
class Texture;

// 텍스처 에셋(AssetId)마다 GPU 텍스처 하나를 만드는 캐시다(Docs/Design/RenderBase 18.5절 8항 —
// SM8, UE UTexture::UpdateResource·ReleaseResource 자리). 쓰는 쪽(컴포넌트 렌더 상태·도구 표시)이
// Acquire로 사용을 알리면 텍스처를 요청하고, 패키지가 공개되면 쿠킹 데이터를 RenderBase 업로드로
// 바꿔 렌더 lane에 올린다. 쓰는 쪽은 Find의 handle과 표시 값을 프레임 packet에 담는다. 마지막
// Release가 handle을 Retire한 뒤 lease를 놓는다(RenderBase 6.5절 — GPU 자원은 업로드 때 복사한
// byte로 만들어 패키지 byte를 빌리지 않는다).
//
// 사용 예(렌더 lane 소유자 — 게임 lane):
//   TextureRenderCache cache(allocator, assets.Manager(), lane, device);
//   cache.Acquire(textureId);                     // 첫 Acquire가 에셋을 요청한다
//   // 프레임마다(에셋 Pump 뒤 — 엔진 EndFrame hook):
//   lane.Notices().TakeAll(notices);
//   cache.HandleNotices(notices.View());          // ResourceReady·ResourceFailed
//   cache.Update();                               // 공개된 텍스처를 올린다
//   TextureRenderInfo info;
//   if (cache.Find(textureId, info) && !info.handle.IsNull()) { /* packet에 info.handle */ }
//   // 다 쓰면: cache.Release(textureId);
//   // 엔진 종료 hook BeginShutdown(lane BlockFrames 전): cache.Shutdown();
//
// 새 판(Docs/Design/RocksStrata 49.3절): 에셋이 다시 저장되면(AssetManager::AssetRevision이 바뀐다)
// Update가 새 판을 옆에 준비한다. 새 판이 Ready가 되고 PublishNext가 바꿀 때까지 Find는 옛 판을
// 준다. 바꾼 뒤 옛 handle은 ReleaseRetired까지 살아 있다. 두 함수는 packet 경계를 아는 장면
// 연결(RenderSceneConnection)만 부른다. 판이 바뀌지 않는 실행(게임)에서는 할 일이 없다.
//
// 스트리밍(Docs/Design/TextureStreaming 5.7.3절): 큰 mip을 sidecar에 둔 텍스처는 상주 꼬리만 먼저
// 올리고, 장치 텍스처가 준비되면 TextureStreamer에 등록한다. 남은 mip은 streamer가 읽어 올린다.
// handle은 그대로이고 가리키는 장치 텍스처만 바뀐다. 사용자의 종류마다 Ready가 되는 때가 다르다
// (TextureUserKind). mip이 모두 패키지 안에 있는 텍스처는 한 번에 올리고 스트리밍하지 않는다.
//
// 스레드: 게임 lane(AssetManager 소유 스레드) 전용이다. 함수는 재진입하지 않는다.
// 수명:
// - allocator·manager·lane·device는 캐시보다 오래 산다. allocator는 다른 스레드의 해제를 허용해야
//   한다(업로드 byte RenderBlob을 렌더 lane이 놓는다). lane은 Start 뒤에 쓴다.
// - 준비 callback이 이 객체를 가리키므로 캐시는 AssetManager Shutdown이 끝날 때까지 산다(엔진
//   호스트는 엔진보다 먼저 선언해 엔진 Shutdown 뒤에 파괴한다). Release·Shutdown 뒤에 늦게 온
//   callback은 무동작이다.
// - lease·티켓은 Shutdown(엔진 종료 hook)에서 놓는다 — EngineAssets 종료 계약(AssetSystem 11.8절 6:
//   EngineLoopHooks는 CompleteInFlightWork까지).
class ROCKS_WORLDINTEGRATION_API TextureRenderCache {
public:
    // scheduler는 상주 계산을 맡는다. null이면 게임 lane에서 계산한다. null이 아니면 캐시의
    // Shutdown까지 산다.
    TextureRenderCache(Allocator& allocator, AssetManager& manager, render::RenderLane& lane,
                       graphics::Device& device, WorkerScheduler* scheduler = nullptr) noexcept;
    // Shutdown을 부른다.
    ~TextureRenderCache() noexcept;

    TextureRenderCache(const TextureRenderCache&) = delete;
    TextureRenderCache& operator=(const TextureRenderCache&) = delete;

    // texture 사용자를 하나 더한다. 첫 사용자면 텍스처를 요청하고(기대 타입 Texture) 준비
    // callback을 건다 — 항목은 Loading이다. 이미 있는 항목이면 사용자 수만 올린다. 첫 Full 사용자가
    // 오면 남은 mip을 모두 올리기 시작한다(handle은 그대로다).
    // 오류: null id InvalidArgument, Shutdown 뒤 ShuttingDown, AssetManager RequestAsset·OnReady의
    // 오류(매니페스트에 없는 id NotFound 등 — 항목을 만들지 않는다), 할당 실패.
    Result<void> Acquire(AssetId texture, TextureUserKind kind = TextureUserKind::Full) noexcept;

    // texture 사용자를 하나 뺀다. kind는 Acquire에 준 것과 같아야 한다. 0이 되면 handle을
    // Retire하고(있으면) lease·티켓을 놓은 뒤 항목을 지운다. Retire 게시 실패는 Warning을 남기고
    // 계속한다(lane 종료 뒤 등). 오류: 모르는 id NotFound, 그 종류의 사용자가 없음 InvalidArgument.
    Result<void> Release(AssetId texture, TextureUserKind kind = TextureUserKind::Full) noexcept;

    // lease가 온 Loading 항목을 올린다(프레임마다 — 에셋 Pump 뒤). 텍스처·패키지를 열어 CPU
    // Availability면 CpuPlaceholder, 아니면 변환(MakePlatformTextureSource) → handle 예약 →
    // PrepareCookedTexture → PostResource(CreateCookedTextureOnLane)으로 Uploading이다. 실패하면
    // Failed(예약한 handle은 그 자리에서 Retire)이고 Warning을 남긴다. 판 번호가 바뀐 항목은 새
    // 판을 요청하고 같은 단계로 올린다. 새 판의 실패는 Error를 남기고 옛 판을 그대로 둔다(다시
    // 저장하면 다시 시도한다). 그다음 스트리밍을 한 프레임 진행한다(TextureStreamer::Tick).
    // streaming의 nonStreamingBytes에는 캐시 밖의 텍스처만 넣는다(캐시의 것은 캐시가 더한다). 이번
    // 호출에서 올린 수를 돌려준다. Shutdown 뒤 무동작이다.
    uint32 Update(const TextureStreamerInput& streaming = {}) noexcept;

    // lane 소유자가 거둔 렌더 통지를 넘긴다. 캐시 handle의 ResourceReady는 장치 텍스처의 준비로
    // 적고(스트리밍하는 텍스처는 여기서 streamer에 등록한다), ResourceFailed는 Failed(오류)로
    // 바꾼다. 다른 통지는 무시한다. 바뀐 항목 수를 돌려준다.
    uint32 HandleNotices(Span<const render::RenderNotice> notices) noexcept;

    // 준비가 끝난 새 판을 모두 항목으로 옮기고 그 id를 changed 뒤에 붙인다. 옛 판의 handle과
    // lease는 놓기 대기 줄에 넣는다. 넣은 수를 돌려준다. mip을 올리다 실패했던 텍스처가 다시 해서
    // 모두 올라왔으면, 새 판이 없어도 id를 붙인다(handle은 그대로이고 돌려주는 수에 들지 않는다).
    // 할당에 실패하면 Error를 남기고 남은 것은 다음 호출에 옮긴다.
    uint32 PublishNext(Array<AssetId>& changed) noexcept;
    // 놓기 대기 줄의 앞 count개를 놓는다(handle Retire → lease). 옛 handle을 실은 마지막 packet이
    // 렌더 lane에서 끝난 뒤에 부른다.
    void ReleaseRetired(uint32 count) noexcept;
    // 준비 중인 새 판 수와, 지금 PublishNext를 부르면 바뀌는 텍스처가 있는지다.
    uint32 NextCount() const noexcept;
    bool HasReadyNext() const noexcept;

    // 놓기 대기 줄의 길이다(시험·진단).
    uint32 RetiredCount() const noexcept {
        return static_cast<uint32>(retired_.Size());
    }

    // 스트리밍하지 않는 장치 텍스처가 쓰는 바이트다(진단). streamer에 등록한 텍스처는 뺀다.
    uint64 NonStreamingBytes() const noexcept {
        return nonStreamingBytes_;
    }

    // texture 항목의 표시 값을 out에 쓴다. 항목이 없으면 false다(out은 그대로). 상태는 kind의
    // 사용자가 볼 값이다.
    bool Find(AssetId texture, TextureRenderInfo& out,
              TextureUserKind kind = TextureUserKind::Full) const noexcept;

    // 상주 mip을 정하는 streamer다. 스트리밍을 켜고 끄거나, 설정과 사용 기록을 넣는 데 쓴다. 등록과
    // Tick과 Shutdown은 캐시가 하므로 부르지 않는다.
    TextureStreamer& Streamer() noexcept {
        return streamer_;
    }
    const TextureStreamer& Streamer() const noexcept {
        return streamer_;
    }

    // texture 항목의 lease로 쿠킹 데이터를 열어 visit을 부른다(도구·self-test의 CPU 기준). 읽는
    // 규칙은 VisitTexturePlatformData와 같다. 오류: 모르는 id NotFound, lease 없음(Loading·로드
    // 실패) NotReady, VisitTexturePlatformData의 오류.
    Result<void> WithPlatformData(AssetId texture, TexturePlatformDataVisitor visit,
                                  void* context) noexcept;

    // 스트리밍을 멈추고(진행 중인 전송이 끝나기를 기다린다), 모든 handle을 Retire한 뒤 모든
    // lease·티켓을 놓는다. 이후 Acquire는 ShuttingDown, Update는
    // 무동작이다. 엔진 종료 hook BeginShutdown(lane BlockFrames 전)에서 부른다. 두 번째 호출은
    // 무동작이다.
    void Shutdown() noexcept;

    bool IsShutDown() const noexcept {
        return shutDown_;
    }

    // 항목 수와 state 항목 수다. Full 사용자가 있는 항목은 Full, 아니면 Streamed가 볼 상태로 센다.
    uint32 Count() const noexcept {
        return static_cast<uint32>(entries_.Count());
    }

    uint32 CountIn(TextureRenderState state) const noexcept;

    // texture의 사용자 수다(항목이 없으면 0).
    uint32 UsersOf(AssetId texture) const noexcept;

private:
    struct AssetIdHash {
        uint64 operator()(const AssetId& id) const noexcept {
            return Hash<Guid>{}(id.value);
        }
    };

    // 전송이 읽을 mip을 sidecar에서 연다.
    class MipProvider final : public TextureMipProvider {
    public:
        explicit MipProvider(TextureRenderCache& cache) noexcept : cache_(cache) {
        }

        Result<render::RenderStreamSource*> OpenMips(AssetId asset, render::RenderHandle texture,
                                                     uint32 firstMip,
                                                     uint32 mipCount) noexcept override;

    private:
        TextureRenderCache& cache_;
    };

    // 텍스처 한 판의 자원이다.
    struct Version {
        // 준비 callback이 판을 알아보는 순번이다(같은 id를 놓았다 다시 요청하면 바뀐다).
        uint64 serial = 0;
        LoadTicket ticket;
        AssetLease lease;
        // 장치 텍스처의 상태다. 스트리밍하는 판에서 사용자가 볼 상태는 InfoOf가 정한다.
        TextureRenderInfo info;
        // 장치 텍스처가 준비되면 등록할 값이다. 스트리밍하지 않거나 등록했으면 null이다.
        UniquePtr<StreamedTextureDesc> pending;
        // streamer의 등록이다. 스트리밍하지 않으면 null이다.
        StreamedTextureId streamed;
        // Streamed 사용자가 스트리밍을 끈 채로 기다릴 mip 수다. 선택 mip은 세지 않는다.
        // 스트리밍하는 판만 채운다.
        uint32 requiredMips = 0;
        // streamer에 준 고정 목표다.
        uint32 fixedMips = 0;
        // 마지막으로 실패한 전송의 오류다.
        ErrorCode streamError = ErrorCode::None;
        // 등록할 때의 TextureStreamer::EnabledChanges다.
        uint32 enabledChanges = 0;
        // 읽을 수 있는 mip이 모두 올라온 마지막 때의 mip 수다. 0이면 없다. Full 사용자가 이것을
        // 적어 두었을 수 있으므로, 뒤에 달라지면 알린다(Entry::grown).
        uint32 readyMips = 0;
        // Full 사용자가 Failed를 볼 수 있었다. 뒤에 모두 올라오면 알린다(Entry::grown).
        bool fullFailed = false;
        // Streamed 사용자에게 Ready를 준 적이 있다. 그 뒤로 Uploading으로 돌아가지 않는다.
        bool shownStreamed = false;
        // nonStreamingBytes_에 더해 둔 바이트다.
        uint64 countedBytes = 0;
    };

    struct Entry {
        // 모든 사용자와, 그 가운데 Full 사용자의 수다.
        uint32 users = 0;
        uint32 fullUsers = 0;
        // 마지막으로 요청한 판이다.
        AssetVersionWatch watch;
        // 마지막으로 요청한 새 판이 실패해 버려졌다(다음 바꾸기가 끝나면 다시 요청한다).
        bool nextFailed = false;
        // 지금 판이 같은 handle로 전보다 많은 mip까지 다 올라왔다. PublishNext가 알리고 지운다.
        bool grown = false;
        Version current;
        // 준비하는 새 판이다(없으면 null).
        UniquePtr<Version> next;
    };

    // 놓기를 기다리는 옛 판이다.
    struct Retired {
        AssetId texture{};
        Version version;
    };

    // 에셋을 요청하고 준비 callback을 건다(version은 옮겨도 된다 — callback은 순번으로 찾는다).
    Result<void> Request(AssetId texture, Version& version) noexcept;
    void OnReady(AssetId texture, uint64 serial, Result<AssetLease> lease) noexcept;
    // 판 번호가 바뀌었으면 새 판을 만든다(준비하던 새 판은 버린다).
    void StartNext(AssetId texture, Entry& entry) noexcept;
    void DropNext(AssetId texture, Entry& entry) noexcept;
    void Upload(AssetId texture, const Entry& entry, Version& version) noexcept;
    // Failed로 바꾸고 알린다(첫 판은 Warning, 새 판은 Error).
    void Fail(AssetId texture, const Entry& entry, Version& version, ErrorCode error,
              render::CookedTextureIssue issue, const char* reason) noexcept;
    void RetireHandle(AssetId texture, Version& version) noexcept;
    bool IsPublishable(const Entry& entry) const noexcept;

    // ---- 스트리밍(TextureRenderCacheStreaming.cpp) ----
    // 큰 mip을 sidecar에서 읽어야 하는 판이면 먼저 건너뛸 mip 수, 아니면 0이다.
    static uint32 StreamedMipsOf(const Texture& asset, const Package& package) noexcept;
    // 꼬리의 업로드 값 desc에서 등록할 값을 만들어 version.pending에 둔다.
    Result<void> DescribeStreaming(AssetId texture, const Texture& asset, const Package& package,
                                   Version& version, const graphics::TextureDesc& tail,
                                   render::CookedTextureIssue& issue) noexcept;
    // 장치 텍스처가 준비된 판을 streamer에 등록한다.
    Result<void> RegisterStreaming(const Entry& entry, Version& version) noexcept;
    void RemoveStreaming(Version& version) noexcept;
    // 고정 목표를 사용자의 종류와 판에 맞춘다.
    void UpdateFixedMips(Entry& entry) noexcept;
    uint32 FixedMipsOf(const Entry& entry, const Version& version) const noexcept;
    // 지금 장치 텍스처에 있는 mip 수다. handle이 없거나 장치 텍스처를 만들지 못했으면 0이다.
    uint32 ResidentMipsOf(const Version& version) const noexcept;
    // 끝난 전송의 결과를 판에 적는다.
    void CollectChanges() noexcept;
    // Streamed 사용자가 지금 쓸 수 있는지다.
    bool IsStreamedReady(const Version& version) const noexcept;
    // 지금 판을 kind의 사용자가 볼 값이다.
    TextureRenderInfo InfoOf(const Version& version, TextureUserKind kind) const noexcept;
    void CountBytes(Version& version, uint64 bytes) noexcept;

    static uint64 HandleKey(render::RenderHandle handle) noexcept {
        return (static_cast<uint64>(handle.slot.index) << 32) | handle.slot.generation;
    }

    Allocator& allocator_;
    AssetManager& manager_;
    render::RenderLane& lane_;
    graphics::Device& device_;
    MipProvider mips_;
    TextureStreamer streamer_;
    HashMap<AssetId, Entry, AssetIdHash> entries_;
    // 캐시 handle → 항목 id다(통지 대조).
    HashMap<uint64, AssetId> handles_;
    // 놓기를 기다리는 옛 판이다(바뀐 순서).
    Array<Retired> retired_;
    // 스트리밍하지 않는 장치 텍스처의 바이트다. 더하고 뺄 때만 바꾼다.
    uint64 nonStreamingBytes_ = 0;
    uint64 nextSerial_ = 1;
    bool shutDown_ = false;
};

} // namespace rocks
