#pragma once

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/AssetVersionWatch.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Graphics/Device.h>
#include <Object/AssetId.h>
#include <RenderBase/CookedTexture.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderLane.h>
#include <RenderBase/RenderNotices.h>
#include <Texture/RenderTargetTexture.h>
#include <World/Textures/RenderTargetRef.h>
#include <WorldIntegration/Textures/PlatformTextureSource.h>
#include <WorldIntegration/Textures/RenderTargetReads.h>
#include <WorldIntegration/Textures/RenderTargetSource.h>
#include <WorldIntegration/Textures/RuntimeRenderTargetStore.h>
#include <WorldIntegration/Textures/TextureAllocationSizes.h>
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
// 연결(RenderSceneConnection)이 부른다. 장면 연결이 없는 호스트는 스스로 부른다(Docs/Design/
// RenderTargetTexture 6.1절). 쿠킹한 텍스처만 있는 실행(게임)에서는 할 일이 없지만,
// render target의 모양은 게임에서도 바뀐다.
//
// render target(Docs/Design/RenderTargetTexture 5장): 에셋이 RenderTargetTexture면 올리는
// 대신 GPU 텍스처를 만들고 clear 색으로 지운다. 쓰는 쪽은 프레임마다 WriteTarget으로 대상을 묻고,
// 실행 중에는 ReshapeRenderTarget으로 크기와 형식을 바꾼다. 내용은 GPU에만 있으므로 다시 저장해도
// 같은 모양이면 텍스처와 내용을 지킨다.
//   cache.Acquire(targetId);
//   // 프레임마다(Update 뒤, packet을 만들 때):
//   auto target = cache.WriteTarget(targetId);
//   if (target) { /* packet에 target.Value().handle — 다음 Update 전까지만 쓴다 */ }
//
// 실행 중 render target(같은 문서 6장): AttachStore로 저장소를 붙이면 그 번호를 에셋처럼 쓴다. GPU
// 텍스처는 처음 쓰거나 읽을 때 만든다. 쓰는 쪽은 저장소의 사용자이면 되고, Acquire는 읽는 쪽(머티
// 리얼의 칸)만 한다. 저장소에서 지워진 것은 Acquire한 쪽이 모두 놓은 뒤의 Update가 놓는다.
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

    // 실행 중 render target의 저장소를 붙이고 뗀다. 떼면 그 번호로 더 쓰지 못하고, 읽던 쪽은 놓을
    // 때까지 마지막 내용을 본다. 다시 붙이면 그때까지 남은 텍스처도 clear 색에서 다시 시작한다.
    // 이미 붙은 저장소를 붙이는 것은 무동작이다. 오류(붙이지 않는다): Shutdown 뒤 ShuttingDown,
    // 할당·게시 실패.
    Result<void> AttachStore(RuntimeRenderTargetStore& store) noexcept;
    void DetachStore(const RuntimeRenderTargetStore& store) noexcept;

    // texture 사용자를 하나 더한다. 첫 사용자면 텍스처를 요청하고(기대 타입 Texture) 준비
    // callback을 건다 — 항목은 Loading이다. 이미 있는 항목이면 사용자 수만 올린다. 첫 Full 사용자가
    // 오면 남은 mip을 모두 올리기 시작한다(handle은 그대로다).
    // 오류: null id InvalidArgument, Shutdown 뒤 ShuttingDown, AssetManager RequestAsset·OnReady의
    // 오류(매니페스트에 없는 id NotFound 등 — 항목을 만들지 않는다), 붙은 저장소에 없는 실행 중
    // render target NotFound, 할당 실패.
    Result<void> Acquire(const RenderTargetRef& texture,
                         TextureUserKind kind = TextureUserKind::Full) noexcept;

    // texture 사용자를 하나 뺀다. kind는 Acquire에 준 것과 같아야 한다. 0이 되면 handle을
    // Retire하고(있으면) lease·티켓을 놓은 뒤 항목을 지운다. Retire 게시 실패는 Warning을 남기고
    // 계속한다(lane 종료 뒤 등). 오류: 모르는 id NotFound, 그 종류의 사용자가 없음 InvalidArgument.
    Result<void> Release(const RenderTargetRef& texture,
                         TextureUserKind kind = TextureUserKind::Full) noexcept;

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
    // 바꾸고, ReadRenderTarget의 ReadbackReady는 결과를 받아 둔다. 다른 통지는 무시한다. 바뀐 항목
    // 수를 돌려준다(읽기는 세지 않는다).
    uint32 HandleNotices(Span<const render::RenderNotice> notices) noexcept;

    // 준비가 끝난 새 판을 모두 항목으로 옮기고 그 id를 changed(에셋)와 changedTargets(실행 중
    // render target) 뒤에 붙인다. 옛 판의 handle과 lease는 놓기 대기 줄에 넣는다. mip을 올리다
    // 실패했던 텍스처가 다시 해서 모두 올라왔으면, 새 판이 없어도 id를 붙인다(handle은 그대로다).
    // 지난 호출 뒤로 줄에 들어간 수를 돌려준다(WriteTarget으로 나간 판을 버린 것도 들어가고
    // handle이 그대로인 것은 들지 않으므로 changed의 수와 다를 수 있다). 할당에 실패하면 Error를
    // 남기고 남은 것은 다음 호출에 옮긴다.
    uint32 PublishNext(Array<AssetId>& changed,
                       Array<RuntimeRenderTargetId>& changedTargets) noexcept;
    // 놓기 대기 줄의 앞 count개를 놓는다(handle Retire → lease). 옛 handle을 실은 마지막 packet이
    // 렌더 lane에서 끝난 뒤에 부른다.
    void ReleaseRetired(uint32 count) noexcept;
    // 준비 중인 새 판 수와, 지금 PublishNext를 부르면 바뀌는 텍스처가 있는지다.
    uint32 NextCount() const noexcept;
    bool HasReadyNext() const noexcept;
    // 다시 저장한 에셋의 새 판을 준비하는 항목 수다(Find의 refreshing). 실행 중에 모양만 바꾸는
    // render target은 세지 않는다.
    uint32 RefreshingCount() const noexcept;

    // 놓기 대기 줄에 들어갔지만 PublishNext가 아직 알리지 않은 수다.
    uint32 UnreportedRetired() const noexcept {
        return RetiredCount() - reportedRetired_;
    }

    // 놓기 대기 줄의 길이다(시험·진단).
    uint32 RetiredCount() const noexcept {
        return static_cast<uint32>(retired_.Size());
    }

    // 스트리밍하지 않는 장치 텍스처가 쓰는 바이트다(진단). 장치가 할당 크기를 답하면 그 값이고,
    // 아니면 쿠킹 바이트다. streamer에 등록한 텍스처와 render
    // target은 뺀다.
    uint64 NonStreamingBytes() const noexcept {
        return nonStreamingBytes_;
    }

    // texture 항목의 표시 값을 out에 쓴다. 항목이 없으면 false다(out은 그대로). 상태는 kind의
    // 사용자가 볼 값이다.
    bool Find(const RenderTargetRef& texture, TextureRenderInfo& out,
              TextureUserKind kind = TextureUserKind::Full) const noexcept;

    // render target 에셋의 크기, 형식, mip 자동 생성을 실행 중에 바꾼다(UE ResizeTarget — 층과
    // 깊이도 바꾼다). 지금 모양과 같으면 내용을 지키고, 다르면 새 텍스처를 옆에 만들어 clear 색으로
    // 지운다. 읽는 쪽은 PublishNext가 바꿀 때까지 옛 텍스처를 본다. 새 판을 만드는 중에 다시 부르면
    // 마지막 모양만 이어서 만든다. 에셋 객체의 필드는 바꾸지 않는다. 바꾼 모양은 에셋의 크기·형식·
    // mip 설정이 바뀌거나 마지막 Release가 올 때까지 남는다.
    // 실행 중 render target이면 저장소의 값을 바꾼다(RuntimeRenderTargetStore::Reshape를 부른 것과
    // 같고, 장치가 못 하는 것을 바로 안다). 아직 쓰거나 읽은 적이 없으면 GPU 텍스처는 만들지
    // 않는다. 오류: 모르는 id NotFound, 아직 읽는 중 NotReady, 읽지 못한 에셋은 그 오류, render
    // target이 아님 TypeMismatch, 쓸 수 없는 값(CheckRenderTargetDesc) InvalidArgument — 여기까지는
    // 아무것도 바뀌지 않는다. 장치가 못 하면 UnsupportedCapability이고 지금 텍스처가 남는다(원하는
    // 모양은 남아 FindRenderTargetShape가 주고, 모양이 다시 바뀔 때까지 만들지 않는다). 사용 예:
    //   RenderTargetShape shape;
    //   shape.sizeX = 512;
    //   shape.sizeY = 512;
    //   shape.format = RenderTargetTextureFormat::RGBA16Float;
    //   cache.ReshapeRenderTarget(targetId, shape);
    Result<void> ReshapeRenderTarget(const RenderTargetRef& texture,
                                     const RenderTargetShape& shape) noexcept;
    // 원하는 모양이다(방금 바꿨으면 새 값이다 — GPU 텍스처가 만들어졌는지는 상관없다). 오류는
    // ReshapeRenderTarget의 앞 넷과 같다. 실행 중 render target은 둘 다 Shutdown 뒤
    // ShuttingDown이다.
    Result<RenderTargetShape> FindRenderTargetShape(const RenderTargetRef& texture) const noexcept;
    // 이번 프레임에 쓸 GPU 텍스처다. 새 판을 만드는 중이면 새 판이다 — 만들기 작업이 lane에서
    // 앞서므로 모양을 바꾼 틱에 쓴 것도 새 텍스처에 남는다. 다음 Update 전까지만 쓰고 프레임마다
    // 다시 묻는다. 쓰는 쪽도 Acquire해 두고, Release는 이 값을 실은 packet을 낸 뒤에 부른다.
    // 오류: FindRenderTargetShape의 오류, 만들지 못한 render target은 그 오류.
    Result<RenderTargetWriteTarget> WriteTarget(const RenderTargetRef& texture) noexcept;

    // 렌더 그래프 밖에서 CPU 값을 올린다(5.3절). WriteTarget의 텍스처 mip 하나에서 region(층은
    // region.layer)을 바꾼다. pixels는 대상과 같은 형식이고 sourceRowPitch byte 간격의 행이며 호출
    // 뒤 버려도 된다. 앞서 부른 올리기·지우기 뒤, 다음 packet의 그래프보다 먼저 실행된다. 다 쓰면
    // FinishRenderTargetWrite를 부른다.
    // 오류: WriteTarget의 오류, 영역이나 크기가 틀림(CheckTextureRegion) InvalidArgument, 할당·게시
    // 실패.
    // 사용 예:
    //   cache.UploadRenderTarget(targetId, 0, graphics::TextureRegion2D{0, 0, 16, 16},
    //                            16 * sizeof(float), bytes);
    //   cache.FinishRenderTargetWrite(targetId);
    Result<void> UploadRenderTarget(const RenderTargetRef& texture, uint32 mipLevel,
                                    const graphics::TextureRegion2D& region, uint64 sourceRowPitch,
                                    Span<const uint8> pixels) noexcept;
    // 위와 같지만 픽셀을 복사하지 않고 넘겨받는다. 실패해도 pixels는 없어진다.
    Result<void> UploadRenderTarget(const RenderTargetRef& texture, uint32 mipLevel,
                                    const graphics::TextureRegion2D& region, uint64 sourceRowPitch,
                                    render::RenderBlob&& pixels) noexcept;
    // WriteTarget의 텍스처를 모든 mip과 층까지 color로 지운다(UE ClearRenderTarget2D). 순서는
    // UploadRenderTarget과 같다. 오류: WriteTarget의 오류, 게시 실패.
    Result<void> ClearRenderTarget(const RenderTargetRef& texture,
                                   const LinearColor& color) noexcept;
    // 이번에 쓰기를 끝냈다고 알린다. 렌더 그래프로 쓰든 위 두 함수로 쓰든 쓴 쪽이 부른다. 내용
    // 번호를 올려, 이 텍스처를 읽는 머티리얼이 다음 packet에서 새 내용으로 다시 그려지게
    // 한다(그림자처럼 결과를 쥐고 있는 pass가 있다).
    // 에셋이 mip 자동 생성을 켰으면 mips가 Rebuild일 때 lane에서 mip 0으로 나머지 mip을 만든다
    // (5.4절). 이 작업은 다음 packet의 그래프보다 먼저 돌므로, 그래프로 쓴 쪽은 그래프 안에서
    // AddGenerateMipsPass로 만들고 UpToDate를 준다.
    // 오류: FindRenderTargetShape의 오류, mip 작업의 게시 실패(내용 번호는 올랐다).
    Result<void>
    FinishRenderTargetWrite(const RenderTargetRef& texture,
                            RenderTargetMips mips = RenderTargetMips::Rebuild) noexcept;
    // 지금까지 나간 가장 큰 내용 번호다. 앞서 본 값과 같으면 바뀐 내용이 없다.
    uint64 ContentEpoch() const noexcept {
        return contentEpoch_;
    }

    // WriteTarget의 텍스처에서 이미지 한 장(mip의 배열 층, cube 면, volume 깊이 한 장)을 읽어 오는
    // 요청이다. 번호를 주고 결과는 몇 프레임 뒤 TakeRenderTargetRead로 받는다. 같은 틱에 쓴
    // 내용까지 보인다: 요청은 그 틱의 packet을 낸 뒤 lane에 오른다. 요청한 뒤 모양을 바꿔도 요청할
    // 때의 텍스처를 읽는다. 오류: WriteTarget의 오류, 없는 mip이나 층 InvalidArgument, Shutdown 뒤
    // ShuttingDown, 할당 실패. 사용 예:
    //   auto number = cache.ReadRenderTarget(targetId);
    //   // 프레임마다:
    //   auto image = cache.TakeRenderTargetRead(number.Value());
    //   if (image) { /* image.Value().pixels */ }
    //   else if (image.Error() != ErrorCode::NotReady) { /* 읽지 못했다 */ }
    Result<uint64> ReadRenderTarget(const RenderTargetRef& texture, uint32 layer = 0,
                                    uint32 mipLevel = 0) noexcept;
    // ReadRenderTarget과 같지만 PostHeldRenderTargetRead를 부를 때까지 읽지 않는다. 그 전에 모양이
    // 바뀌면 그 요청은 StaleHandle로 끝난다. 나머지는 RenderTargetReadQueue의 RequestHeld,
    // PostHeld, Check와 같다.
    Result<uint64> HoldRenderTargetRead(const RenderTargetRef& texture, uint32 layer,
                                        uint32 mipLevel) noexcept;
    Result<void> PostHeldRenderTargetRead(uint64 number) noexcept;
    Result<void> CheckRenderTargetRead(uint64 number) const noexcept;
    // 결과를 가져간다(RenderTargetReadQueue::Take의 규칙 — 아직이면 NotReady).
    Result<RenderTargetRead> TakeRenderTargetRead(uint64 number) noexcept;
    // 가져가지 않을 읽기를 놓는다. 모르는 번호는 무시한다.
    void CancelRenderTargetRead(uint64 number) noexcept;
    // 쌓인 읽기를 lane에 올린다. 장면 연결이 packet을 낸 뒤에 부른다. packet을 내지 않는
    // 호스트에서는 다음 Update가 올린다.
    void PostRenderTargetReads() noexcept;

    // 곧 필요한 텍스처의 mip을 미리 올리고, 놓을 때까지 지킨다(Docs/Design/TextureStreaming
    // 5.10.4절). 컷신이나 캡처를 준비할 때 쓴다. 예산에 자리가 없으면 올리지 않고 그렇다고 답한다.
    // 텍스처를 불러오지는 않으므로 쓰는 쪽이 Acquire도 한다. 모든 mip이 꼭 있어야 하는 쪽은 pin
    // 대신 Full 사용자가 된다.
    //
    //   auto pin = textures.Pin({.texture = asset, .mips = 11, .priority = 10});
    //   // 프레임마다:
    //   switch (textures.PinStatus(pin.Value()).state) {
    //   case TexturePinState::Ready: 시작한다. break;
    //   case TexturePinState::Rejected: 자리가 없다. 기다리거나 그대로 시작한다. break;
    //   ...
    //   }
    //   textures.Unpin(pin.Value());
    //
    // 오류: TextureStreamer::Pin과 같다.
    Result<TexturePinId> Pin(const TexturePinDesc& desc) noexcept {
        return streamer_.Pin(desc);
    }
    // 놓는다. mip은 자리가 모자랄 때 내려간다. 죽은 id는 무시한다.
    void Unpin(TexturePinId pin) noexcept {
        streamer_.Unpin(pin);
    }
    // pin의 지금 상태다. 스트리밍하지 않는 텍스처(UI, cube, render target 등)는 올라왔으면 Ready,
    // 불러오지 못했거나 GPU에 올리지 않는 것이면 Failed다. 만들 때 뺀 mip은 세지 않는다.
    TexturePinStatus PinStatus(TexturePinId pin) const noexcept;

    // 상주 mip을 정하는 streamer다. 스트리밍을 켜고 끄거나, 설정과 사용 기록을 넣는 데 쓴다. 등록과
    // Tick과 Shutdown은 캐시가 하므로 부르지 않는다.
    TextureStreamer& Streamer() noexcept {
        return streamer_;
    }
    const TextureStreamer& Streamer() const noexcept {
        return streamer_;
    }

    // texture 항목의 lease로 쿠킹 데이터를 열어 visit을 부른다(도구·self-test의 CPU 기준). 읽는
    // 규칙은 VisitTexturePlatformData와 같다. render target의 쿠킹 데이터에는 샘플러만 있다. 오류:
    // 모르는 id NotFound, lease 없음(Loading·로드 실패) NotReady, VisitTexturePlatformData의 오류.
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
    uint32 UsersOf(const RenderTargetRef& texture) const noexcept;

private:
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
        // render target의 lease는 여기가 아니라 RenderTargetState가 갖는다.
        AssetLease lease;
        // 장치 텍스처의 상태다. 스트리밍하는 판에서 사용자가 볼 상태는 InfoOf가 정한다.
        TextureRenderInfo info;
        // 장치 텍스처가 준비되면 등록할 값이다. 스트리밍하지 않거나 등록했으면 null이다.
        UniquePtr<StreamedTextureDesc> pending;
        // streamer의 등록이다. 스트리밍하지 않으면 null이다.
        StreamedTextureId streamed;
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
        // render target이면 만든 모양이다(info.isRenderTarget).
        RenderTargetTextureDesc target;
        // WriteTarget으로 나간 적이 있다(버릴 때 놓기 대기 줄에 넣는다).
        bool handedOut = false;
        // 다시 저장한 에셋의 값을 담은 새 판이다(실행 중 모양만 바꾼 판은 거짓).
        bool fromAsset = true;
        // render target에 쓴 적이 있다(FinishRenderTargetWrite).
        bool written = false;
    };

    // 가장 새 에셋이 render target인 항목의 상태다(5.2절). 이것이 있으면 entry.next는 늘 handle이
    // 있는 render target 판이고, 다시 저장한 에셋은 reload로 읽는다.
    struct RenderTargetState {
        // 가장 새 에셋의 lease다. GPU 텍스처는 패키지를 빌리지 않으므로 항목에 하나면 된다. 놓으면
        // 에셋이 상주에서 빠져 뒤의 저장을 알아채지 못한다.
        AssetLease lease;
        TextureGroup group = TextureGroup::RenderTarget;
        // 가장 새 에셋의 필드와, 그 위에 실행 중 모양을 얹은 원하는 값이다.
        RenderTargetTextureDesc asset;
        RenderTargetTextureDesc desired;
        // 실행 중에 정한 모양이 있다.
        bool hasShape = false;
        // asset이 바뀌었지만 그 새 판을 아직 만들지 않았다.
        bool assetPending = false;
        // asset의 마지막 바뀐 값이 아직 어느 판에도 들어가지 않았다. assetPending과 달리 만들지
        // 못한 뒤에도 참이다 — 다음에 만드는 판이 그 값을 담는다.
        bool assetMissing = false;
        // 만들지 못한 모양과 그 오류다(None이면 없다). 원하는 값이 바뀔 때까지 다시 하지 않는다.
        RenderTargetTextureDesc failed;
        ErrorCode failure = ErrorCode::None;
        // 필터를 못 하는 형식이라고 한 번 알렸다.
        bool filterWarned = false;
        // 마지막으로 알린 샘플러 바꾸기의 오류다(None이면 없다). Update마다 다시 바꾸는 동안 같은
        // 오류를 되풀이해 알리지 않는다.
        ErrorCode samplerFailure = ErrorCode::None;
        // 다시 읽는 에셋이다(handle 없이 lease만 기다린다).
        UniquePtr<Version> reload;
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
        // 가장 새 에셋이 render target이면 그 상태다(아니면 null).
        UniquePtr<RenderTargetState> target;
        // 내용이 마지막으로 바뀐 번호다. 새 판으로 바뀌어도 이어진다.
        uint64 contentRevision = 0;
        // 반영한 저장소 값의 번호다(실행 중 render target).
        uint64 seenVersion = 0;
    };

    // 놓기를 기다리는 옛 판이다.
    struct Retired {
        RenderTargetRef texture;
        Version version;
    };

    // 에셋을 요청하고 준비 callback을 건다(version은 옮겨도 된다 — callback은 순번으로 찾는다).
    Result<void> Request(AssetId texture, Version& version) noexcept;
    // reported: 실패의 원인을 이미 Error로 남겼다(AssetDiagnostic::reported).
    void OnReady(AssetId texture, uint64 serial, Result<AssetLease> lease, bool reported) noexcept;
    // 판 번호가 바뀌었으면 새 판을 만든다(준비하던 새 판은 버린다).
    void StartNext(AssetId texture, Entry& entry) noexcept;
    void DropNext(const RenderTargetRef& texture, Entry& entry) noexcept;
    // 새 판을 요청해 slot에 둔다. 실패하면 slot을 비우고 Error를 남긴다.
    void RequestNewVersion(AssetId texture, Entry& entry, UniquePtr<Version>& slot) noexcept;
    void Upload(const RenderTargetRef& texture, Entry& entry, Version& version) noexcept;
    // 버리는 판의 handle을 놓는다. WriteTarget으로 나간 판이면 놓기 대기 줄에 넣는다.
    void Discard(const RenderTargetRef& texture, Version& version) noexcept;
    static bool IsRefreshing(const Entry& entry) noexcept;

    // --- 실행 중 render target(TextureRenderCacheRuntime.cpp) ---
    // 번호가 store인 붙은 저장소다(없으면 null).
    RuntimeRenderTargetStore* StoreOf(uint32 store) const noexcept;
    // id의 값이다(지웠거나 저장소가 떨어졌으면 null).
    const RuntimeRenderTargetStore::Record* RecordOf(RuntimeRenderTargetId id) const noexcept;
    // id의 항목을 찾거나 만들고 저장소의 새 값을 반영한다. 오류: 모르는 번호 NotFound, Shutdown 뒤
    // ShuttingDown, 할당 실패. 장치가 만들지 못한 것은 항목에 남는다.
    Result<Entry*> OpenRuntime(RuntimeRenderTargetId id) noexcept;
    // 저장소의 값이 바뀌었으면 원하는 값에 반영하고 맞춘다.
    void SyncRuntime(RuntimeRenderTargetId id, Entry& entry) noexcept;
    // 앞서 붙였을 때의 항목이 남아 있으면 내용을 clear 색으로 되돌린다(AttachStore).
    Result<void> RestartStore(uint32 store) noexcept;
    Result<void> RestartVersion(Version& version) noexcept;
    // 저장소에서 지워졌고 아무도 읽지 않는 항목 하나를 놓는다. 없으면 거짓이다.
    bool DropOneReleased() noexcept;
    // 쓰는 함수들의 항목이다. 실행 중 render target이면 열고 반영한다. 오류:
    // FindRenderTargetShape와 같다.
    Result<Entry*> OpenTarget(const RenderTargetRef& texture) noexcept;

    // --- render target(TextureRenderCacheTargets.cpp) ---

    // lease를 연 결과다.
    struct RenderTargetAsset {
        bool isRenderTarget = false;
        RenderTargetTextureDesc desc;
        TextureGroup group = TextureGroup::RenderTarget;
    };
    Result<void> ReadRenderTargetAsset(const AssetLease& lease,
                                       RenderTargetAsset& out) const noexcept;
    // 읽은 에셋이 render target인 첫 판이나 새 판이다. 항목의 상태를 만들고 GPU 텍스처를 만든다.
    void AdoptRenderTarget(const RenderTargetRef& texture, Entry& entry, Version& version,
                           const RenderTargetAsset& asset) noexcept;
    // 이번 프레임에 쓸 판이다(WriteTarget의 규칙과 오류). 나간 적이 있다고 적는다.
    Result<Version*> WritableVersion(const RenderTargetRef& texture) noexcept;
    // reload의 lease가 왔으면 원하는 값에 반영한다. render target이 아니게 됐으면 보통 새 판으로
    // 돌린다.
    void ApplyReload(const RenderTargetRef& texture, Entry& entry) noexcept;
    // 원하는 값과 가장 새 판을 맞춘다: 같은 텍스처면 샘플러와 clear 색만 고치고, 다르고 자리가 비어
    // 있으면 새 판을 만든다. 만들지 못하면 그 오류다.
    Result<void> ReconcileRenderTarget(const RenderTargetRef& texture, Entry& entry) noexcept;
    // version의 GPU 텍스처를 desc로 만든다. 오류는 로그를 남기지 않는다.
    Result<void> CreateRenderTarget(const RenderTargetRef& texture, RenderTargetState& state,
                                    Version& version, const RenderTargetTextureDesc& desc) noexcept;
    // 만들지 못한 새 판을 적는다(버리기 전에 부른다).
    static void NoteRenderTargetFailure(Entry& entry) noexcept;
    // 가장 새 render target 판이다(새 판, 없으면 지금 판, 둘 다 아니면 null).
    static Version* NewestRenderTarget(Entry& entry) noexcept;
    // entry(없으면 null)가 render target으로 준비됐는지다. 오류는 FindRenderTargetShape와 같다.
    static Result<void> CheckRenderTargetEntry(const Entry* entry) noexcept;
    static void LogRenderTargetFailure(const RenderTargetRef& texture,
                                       const RenderTargetTextureDesc& desc,
                                       ErrorCode error) noexcept;

    // Failed로 바꾸고 알린다(첫 판은 Warning, 새 판은 Error, 원인을 이미 남겼으면 Info).
    void Fail(const RenderTargetRef& texture, const Entry& entry, Version& version, ErrorCode error,
              render::CookedTextureIssue issue, const char* reason, bool reported = false) noexcept;
    void RetireHandle(const RenderTargetRef& texture, Version& version) noexcept;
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
    TextureAllocationSizes sizes_;
    MipProvider mips_;
    TextureStreamer streamer_;
    // 텍스처 에셋이나 실행 중 render target마다 하나다.
    HashMap<RenderTargetRef, Entry> entries_;
    // 캐시 handle → 항목 id다(통지 대조).
    HashMap<uint64, RenderTargetRef> handles_;
    // 놓기를 기다리는 옛 판이다(바뀐 순서).
    Array<Retired> retired_;
    // 스트리밍하지 않는 장치 텍스처의 바이트다. 더하고 뺄 때만 바꾼다. render target은 세지 않는다
    // (UE도 텍스처 풀에 넣지 않는다).
    uint64 nonStreamingBytes_ = 0;
    Array<RuntimeRenderTargetStore*> stores_;
    // retired_의 앞에서부터 PublishNext가 알린 수다.
    uint32 reportedRetired_ = 0;
    RenderTargetReadQueue reads_;
    uint64 contentEpoch_ = 0;
    uint64 nextSerial_ = 1;
    bool shutDown_ = false;
};

} // namespace rocks
