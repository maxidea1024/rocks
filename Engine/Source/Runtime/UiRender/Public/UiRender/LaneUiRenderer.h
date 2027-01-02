#pragma once

#include <RenderBase/RenderLane.h>
#include <RenderGraph/RenderTargetPasses.h>
#include <UiCore/Rendering/UiRenderer.h>
#include <UiRender/UiFramePacket.h>
#include <UiRender/UiMaterialTable.h>

namespace rocks::ui {

class UiLaneRenderer;

namespace detail {

struct UiUploadFence;
struct UiUploadQueue;
struct UiMaterialReadState;

} // namespace detail

// RenderLane 위의 UiRenderer 구현이다(게임 lane, Docs/Design/UiToolkit 18.4절). 텍스처·렌더 타깃은
// 렌더 handle 예약 + 렌더 lane 생성 작업으로 만들고, DrawWindows는 draw buffer를 그 프레임 slot의
// arena에 복사해 SubmitFrame한다. lane 쪽 짝(UiLaneRenderer)이 그래프로 기록한다.
//
// - 창 표면의 생성·파괴는 lane 작업이 끝날 때까지 기다린다(생성 실패를 바로 알고, 파괴 뒤에는 그
//   창에 present할 프레임이 남지 않는다 — 그 뒤 native 창을 부순다).
// - 크기를 바꾼 렌더 타깃은 id가 그대로이고 새 렌더 handle을 쓴다. 이미 넘긴 프레임은 옛 handle을
//   쓰고, 옛 handle은 그 프레임의 GPU 완료 뒤 회수된다.
// - 화면 읽기는 lane 작업으로 읽어 보관한다. WaitCapture는 lane 표지를 기다린다(결정적).
// - 초기 업로드를 추적하는 텍스처(trackInitialUpload)는 텍스처마다 제출하지 않는다. 완료 지점은
//   묶음 제출 작업 하나가 정하고, 완료를 처음 묻거나 UI 프레임을 만들 때 게시한다(RenderBase
//   5.6절 개정 74).
//
// 스레드: 모든 함수가 lane.Start를 부른 게임 lane 전용이다. 수명: lane과 laneRenderer는 이 객체보다
// 오래 살고, 이 객체를 부수기 전에 만든 자원을 돌려준다(남은 것은 소멸자가 Retire하고, 머티리얼은
// 렌더 lane 표를 비운다 — 같은 laneRenderer에 다시 만들어도 된다).
// allocator: 텍스처 픽셀(RenderBlob)과 머티리얼 복사본을 만들어 렌더 lane이 놓으므로 다른 스레드의
// 해제를 허용해야 하고 laneRenderer보다 오래 살아야 한다. 머티리얼 복사본은 프레임보다 오래 사는
// 소유 배열이다 — LaneTransfer.h의 "가변 목록은 프레임 arena + Span" 규칙의 예외로, RenderBlob과
// 같은 소유 전달이다.
class ROCKS_UIRENDER_API LaneUiRenderer final : public UiRenderer {
public:
    LaneUiRenderer(Allocator& allocator, render::RenderLane& lane,
                   UiLaneRenderer& laneRenderer) noexcept;
    ~LaneUiRenderer() noexcept override;

    Result<UiWindowSurfaceId>
    CreateWindowSurface(const UiWindowSurfaceDesc& desc) noexcept override;
    Result<void> ResizeWindowSurface(UiWindowSurfaceId surface, uint32 width,
                                     uint32 height) noexcept override;
    Result<void> DestroyWindowSurface(UiWindowSurfaceId surface) noexcept override;
    Result<UiTextureId> CreateTexture(const UiTextureDesc& desc,
                                      Span<const uint8> pixels) noexcept override;
    Result<void> UpdateTexture(UiTextureId texture, Span<const uint8> pixels) noexcept override;
    Result<void> UpdateTextureRegion(UiTextureId texture, const UiTextureRegion& region,
                                     usize rowPitch, Span<const uint8> pixels) noexcept override;
    Result<void> ResizeRenderTarget(UiTextureId texture, uint32 width,
                                    uint32 height) noexcept override;
    void ReleaseTexture(UiTextureId texture) noexcept override;
    Result<UiTextureDesc> DescribeTexture(UiTextureId texture) const noexcept override;
    Result<bool> IsInitialUploadComplete(UiTextureId texture) const noexcept override;
    bool IsDeviceLost() const noexcept override;
    // RenderLane::BeginFrame(프레임 slot 확보) 대기 시간이다.
    double LastDrawWaitMilliseconds() const noexcept override;
    // 렌더 lane 짝이 버린 대상 수다(UiLaneRenderer::DroppedTargets).
    uint64 DroppedTargetCount() const noexcept override;
    void NoteDroppedTargets(usize count) noexcept override;
    // 마지막으로 제출한 DrawWindows의 렌더 lane 프레임 번호다(RenderLane FrameTicket — 1부터, 아직
    // 없으면 0). 렌더 lane 프레임 함수의 RenderFrameContext::FrameNumber와 같은 번호라, GPU 계측
    // 기록(GpuTrace 프레임 번호)을 게임 lane 프레임 범위와 맞출 때 쓴다(Docs/Design/UiToolkit
    // 50.2절 "GPU 측정").
    //
    // 사용 예:
    //   const uint64 before = renderer.LastFrameNumber();
    //   ...프레임 N개...
    //   // 측정 프레임은 (before, renderer.LastFrameNumber()]
    //
    // 스레드: 게임 lane(DrawWindows를 부르는 스레드).
    uint64 LastFrameNumber() const noexcept {
        return lastFrameNumber_;
    }

    Result<void> DrawWindows(UiDrawBuffer& buffer) noexcept override;
    Result<uint64> RequestCapture(UiTextureId target) noexcept override;
    Result<void> WaitCapture(uint64 capture) noexcept override;
    Result<void> TakeCapture(uint64 capture, Array<uint8>& rgba) noexcept override;
    Result<void> Flush() noexcept override;
    // 머티리얼 값 읽기(LaneUiRendererValues.cpp — 41.11절 12항): 렌더 lane 작업이 그리고 비동기
    // readback을 건다. 어느 lane도 기다리지 않는다.
    Result<uint64> RequestMaterialValues(UiMaterialId material, uint32 width,
                                         uint32 height) noexcept override;
    Result<void> TakeMaterialValues(uint64 request, Array<LinearColor>& values) noexcept override;
    void CancelMaterialValues(uint64 request) noexcept override;
    // 머티리얼(41.11절 b3a): 기술을 부르는 동안 깊게 복사해 렌더 lane
    // 표(UiLaneRenderer::Materials)로 넘긴다. 텍스처 칸은 id마다 없음·해제·살아 있음(렌더
    // handle·크기)으로 바꿔 넘긴다. UpdateMaterial은 검사 뒤 값만 보류하고
    // FlushMaterialUpdates(RecordWindows 맨 앞)가 id마다 한 번 보낸다(41.12절 4항).
    Result<UiMaterialId> CreateMaterial(const UiMaterialDesc& desc) noexcept override;
    Result<void> UpdateMaterial(UiMaterialId material,
                                Span<const material::MaterialParameterInfo> parameters,
                                Span<const UiTextureId> textures) noexcept override;
    void ReleaseMaterial(UiMaterialId material) noexcept override;
    Result<void> SetDefaultMaterial(UiMaterialId material) noexcept override;
    bool HasPendingMaterialUpdates() const noexcept override;
    void NoteTextureContentChanged(UiTextureId texture) noexcept override;
    uint64 TextureContentRevision() const noexcept override;
    uint64 TextureContentRevision(UiTextureId texture) const noexcept override;
    uint64 MaterialContentRevision(UiMaterialId material) const noexcept override;
    WeakPtr<UiRendererLifetime> LifetimeToken() const noexcept override;

    // 보류한 머티리얼 갱신을 id마다 렌더 lane 작업 하나로 보낸다(41.12절 4항). 텍스처 칸은 이때
    // 렌더 lane 값으로 바꾼다(그 사이 해제된 텍스처는 Missing). 게시에 실패한 id는 보류로 남아 다음
    // Flush에서 다시 보내고 Error 로그를 id마다 한 번 남긴다. RecordWindows가 맨 앞에서 부른다 —
    // 호스트가 따로 부를 일은 없다.
    void FlushMaterialUpdates() noexcept;

    // 머티리얼 artifact를 고를 품질이다(기본 None — 엔진 호스트는 렌더러와 같은 값을 넣는다). 렌더
    // lane 표가 모든 머티리얼을 다시 판정한다. 오류: lane 작업 게시 실패.
    Result<void> SetMaterialQuality(material::MaterialQualityLevel quality) noexcept;

    usize LiveMaterials() const noexcept;

    // lane 쪽 짝이다(그 lane 작업 값에 담는다 — 렌더 lane 객체 주소).
    UiLaneRenderer& LaneRenderer() const noexcept {
        return laneRenderer_;
    }

    // id의 렌더 handle이다(다른 처리기가 직접 그릴 때). 모르는 id는 빈 handle이다.
    render::RenderHandle HandleOf(UiTextureId texture) const noexcept;
    // 남이 만든 렌더 텍스처를 UI 텍스처 id로 잇는다(Docs/Design/UiToolkit 41.16절 5항 — UE
    // FSlateUTextureResource처럼 픽셀을 복사하지 않는다. 형식·mip·sRGB는 장치 텍스처와 그 view가
    // 정한다). desc는 형식 External·용도 Static이고, width·height는 논리 크기다. sampling은 읽는
    // 방식이다: 색 그림은 Image, R이 덮임률이면 Mask, R만 있는 회색 그림이면 Grayscale이다. 장치가
    // 채널을 복제해 주지 않으므로(RenderBase 6.5절) 한 채널 텍스처를 Image로 이으면 빨갛게 보인다.
    // handle은 이 렌더러와 같은 RenderLane의 장치 자원이 이어진(Ready) 텍스처다. 2D인지는 호출자가
    // 본다(UiAssetBrushes가 2D 텍스처만 넘긴다). ReleaseTexture·소멸자는 id만 치우고(그 id를 쓰는
    // 머티리얼 칸은 해제가 된다) handle을 Retire하지 않는다 — 주인은 handle을 Retire하기 전에 id를
    // 놓거나 UpdateExternalTexture로 바꾼다(이미 넘긴 프레임은 lane 규칙대로 GPU 완료 뒤
    // 회수된다). UpdateTexture· ResizeRenderTarget·RequestCapture·IsInitialUploadComplete는
    // External을 InvalidArgument로 거부한다. 오류: null handle·크기 0·생성이 실패한 handle·텍스처가
    // 아닌 handle·그 밖의 sampling은 InvalidArgument, 아직 잇지 않은 handle(Pending)은 NotReady,
    // Retire됐거나 표에 없는 handle은 StaleHandle(표 조회 오류는 그 오류), 할당 실패는 그 오류.
    //
    // 사용 예(텍스처 에셋 — UiWorld UiAssetBrushes):
    //   auto id = renderer.RegisterExternalTexture(info.handle, width, height);
    //   brush.resource = id.Value();
    //   ...
    //   renderer.ReleaseTexture(id.Value());   // 그 뒤 주인이 handle을 Retire한다
    Result<UiTextureId>
    RegisterExternalTexture(render::RenderHandle handle, uint32 width, uint32 height,
                            UiTextureSampling sampling = UiTextureSampling::Image) noexcept;
    // 바깥 텍스처 id가 가리키는 handle, 논리 크기, 읽는 방식을 바꾼다(에셋이 다시 저장되어 새 판의
    // 장치 텍스처로 옮길 때, render target의 크기를 바꿨을 때 —
    // Docs/Design/RenderTargetTexture 6.1절). id는 그대로라 그것을 담은 brush와 머티리얼(동적
    // 인스턴스 포함)이 새 텍스처를 따라간다. 이 텍스처를 그리는 창은 목록이 같아도 다음 프레임에
    // 다시 제출한다. 머티리얼 칸을 갱신하는 lane 작업을 바로 내므로 주인은 이 호출 뒤에 옛 handle을
    // Retire한다. handle이 그대로여도 그 내용이 바뀐 것으로 본다(더 큰 mip이 올라왔을 때). 바뀐
    // 때에만 부른다. 내용만 바뀌었으면 NoteTextureContentChanged로 충분하다. 오류: 모르는 id는
    // NotFound, 바깥 텍스처가 아니면 InvalidArgument, 그 밖은 RegisterExternalTexture의 handle
    // 오류와 같다. 실패하면 옛 텍스처가 남는다.
    Result<void>
    UpdateExternalTexture(UiTextureId texture, render::RenderHandle handle, uint32 width,
                          uint32 height,
                          UiTextureSampling sampling = UiTextureSampling::Image) noexcept;

    // buffer를 frame arena로 복사한 packet을 만든다(처리기가 프레임을 직접 잡는 경우 — Sandbox).
    // buffer의 장면 packet은 arena로 옮겨진다.
    Result<UiFramePacket> RecordWindows(FrameArena& arena, UiDrawBuffer& buffer) noexcept;

    // batch를 frame arena로 복사해, 게임의 render target에 이어 그리는 pass를 만든다(Docs/Design/
    // ScreenCanvas 7장). 돌려준 것은 arena와 수명이 같다. 좌표는 대상의 픽셀이고 대상에는 선형 값을
    // 쓴다. 머티리얼의 시간은 요청이 정한다. 그릴 준비가 되지 않았으면 pass가 NotReady를
    // 돌려주므로, 요청하는 쪽이 다음 프레임에 batch를 다시 기록한다. 오류: 배경 흐림이나 유리가
    // 있으면 InvalidArgument, 할당 실패는 그 오류.
    //
    // 사용 예(RenderTargetPassSource::Record):
    //   return renderer.RecordTargetPasses(arena, batch);
    Result<const render::RenderTargetPasses*> RecordTargetPasses(FrameArena& arena,
                                                                 const DrawBatch& batch) noexcept;

    usize LiveTextures() const noexcept;
    usize LiveWindowSurfaces() const noexcept;
    uint64 FramesSubmitted() const noexcept;

protected:
    // 설정을 렌더 lane으로 보낸다. 오류: lane 작업 게시 실패.
    Result<void> ApplyColorVision(const ColorVisionSettings& settings) noexcept override;
    Result<void> ApplyHdrOutput(const UiHdrOutputSettings& settings) noexcept override;

private:
    struct TextureEntry {
        render::RenderHandle handle{};
        UiTextureDesc desc{};
        SharedPtr<detail::UiUploadFence> initialUpload;
        // 내용이 마지막으로 바뀐 때의 전체 내용 revision이다(41.18절 — 0은 만든 뒤 바뀐 적 없음).
        uint64 contentRevision = 0;
    };

    struct WindowEntry {
        uint32 width = 0;
        uint32 height = 0;
    };

    // 끝나지 않은 머티리얼 값 요청이다.
    struct ValueRequest {
        uint64 id = 0;
        SharedPtr<detail::UiMaterialReadState> state;
        uint32 width = 0;
        uint32 height = 0;
        // 거두었다. readback이 끝나면 결과를 버린다.
        bool cancelled = false;
    };

    // 게임 lane 머티리얼 기록이다(갱신 검사·텍스처 변경 재게시 — 41.11절 4항, 보류 갱신 — 41.12절
    // 4항).
    struct MaterialEntry {
        explicit MaterialEntry(Allocator& allocator) noexcept
            : parameters(allocator), textures(allocator), pendingValues(allocator),
              pendingTextures(allocator) {
        }

        // 등록 때 파라미터 표다(갱신의 수·키·종류 검사).
        Array<material::MaterialParameterInfo> parameters;
        uint32 referencedTextureCount = 0;
        // 렌더 lane에 보낸 텍스처 id다(텍스처 크기 변경·해제 재게시가 본다).
        Array<UiTextureId> textures;
        // 보내지 않은 마지막 갱신이다(pending일 때만 뜻이 있다 — 할당은 재사용한다).
        Array<material::MaterialParameterValue> pendingValues;
        Array<UiTextureId> pendingTextures;
        bool pending = false;
        // Flush 게시 실패를 알렸는지다(성공하면 다음 실패를 다시 알린다).
        bool flushFailureReported = false;
        // 게시가 실패해 다음에 그리는 프레임을 기다리는지다(다시 그리기를 요청하지 않는다 —
        // 41.12절 4항). 새 UpdateMaterial이 지운다.
        bool retrying = false;
    };

    // 바깥 텍스처로 이을 수 있는 handle과 크기인지 본다(RegisterExternalTexture의 오류).
    Result<void> CheckExternalTexture(render::RenderHandle handle, UiTextureSampling sampling,
                                      uint32 width, uint32 height) const noexcept;
    Result<render::RenderHandle>
    CreateDeviceTexture(const UiTextureDesc& desc, Span<const uint8> pixels,
                        SharedPtr<detail::UiUploadFence> upload = {}) noexcept;
    Result<UiFrameBatch> CopyBatch(FrameArena& arena, const DrawBatch& batch) noexcept;
    // 마지막 묶음 제출 뒤 게시한 추적 텍스처 생성이 있으면 묶음 제출 작업을 게시한다(게임 lane —
    // 완료 질의가 const라 표지는 mutable이다).
    void PostUploadSubmit() const noexcept;
    // 텍스처 id들을 렌더 lane 칸 값으로 바꾼다(없음·해제·살아 있음).
    Result<void> MakeTextureInputs(Span<const UiTextureId> ids,
                                   Array<UiMaterialTextureInput>& inputs) const noexcept;
    // texture를 쓰는 머티리얼마다 텍스처 칸 갱신 작업을 낸다(크기 변경·해제 — 같은 호출에서
    // 텍스처 Retire보다 먼저 부른다). 쓰는 머티리얼이 있으면 참이다.
    bool PostMaterialTextureUpdates(UiTextureId texture) noexcept;
    // 보류 갱신 하나를 렌더 lane에 보낸다(FlushMaterialUpdates의 한 칸 — 실패하면 보류로 남는다).
    void FlushMaterialEntry(usize index) noexcept;
    // 마지막으로 보낸 텍스처 목록에 texture가 있는 머티리얼의 보류 갱신만 먼저 보낸다(해제 직전 —
    // Docs/Design/UiToolkit 41.15절 b7b1 7항). 다른 머티리얼의 보류는 그대로 둬서 다음 프레임의
    // 다시 그리기 요청(HasPendingMaterialUpdates — 41.12절 4항)이 빠지지 않는다.
    void FlushMaterialUpdatesUsing(UiTextureId texture) noexcept;
    // 요청의 결과를 렌더 lane에서 꺼낸다. 아직이면 NotReady다.
    Result<render::RenderBlob> TakeValueBlob(const ValueRequest& request) noexcept;
    // 거둔 요청 가운데 끝난 것을 버린다.
    void DropCancelledValues() noexcept;
    // 모든 요청을 거둔다(소멸자).
    void CancelAllValues() noexcept;
    // 렌더 lane 머티리얼 표를 비운다(소멸자 — 41.11절 b3a 리뷰 2항).
    void ClearMaterials() noexcept;

    Allocator& allocator_;
    render::RenderLane& lane_;
    UiLaneRenderer& laneRenderer_;
    SlotArray<TextureEntry> textures_;
    SlotArray<WindowEntry> windows_;
    SlotArray<MaterialEntry> materials_;
    // 보류 갱신이 있는 머티리얼 수와 그중 재시도 중인 수다.
    usize pendingMaterials_ = 0;
    usize retryingMaterials_ = 0;
    // 머티리얼이 읽는 바깥 텍스처가 바뀌었다. 다음 프레임 기록까지 다시 그리기를 요청한다.
    bool materialTexturesReplaced_ = false;
    // 렌더러 생존 표지다(첫 CreateMaterial 때 만든다 — 41.12절 6항).
    SharedPtr<UiRendererLifetime> lifetime_;
    // 요청했고 아직 가져가지 않은 화면 읽기 번호다(모르는 번호 NotFound와 대기 중 NotReady를
    // 가른다).
    Array<uint64> captures_;
    uint64 nextCapture_ = 0;
    Array<ValueRequest> valueRequests_;
    uint64 nextValueRequest_ = 0;
    // 마지막으로 기록한 프레임의 머티리얼 시간이다.
    UiMaterialTime materialTime_{};
    uint64 framesSubmitted_ = 0;
    // 텍스처 내용 바뀜 수다(41.18절 — 창이 마지막으로 본 값과 비교한다).
    uint64 textureContentRevision_ = 0;
    // 마지막 DrawWindows의 slot 대기(ms)다(대상이 없어 그리지 않았으면 0).
    double lastDrawWaitMilliseconds_ = 0;
    uint64 lastFrameNumber_ = 0;
    // lane 쪽 추적 업로드 대기 목록이다(lane 작업만 만진다 — 할당 실패면 null이고 생성 작업이
    // 텍스처마다 제출한다).
    SharedPtr<detail::UiUploadQueue> uploadQueue_;
    // 게시한 추적 텍스처 생성 수와, 묶음 제출을 게시했을 때의 그 수다.
    uint64 trackedCreates_ = 0;
    mutable uint64 submittedCreates_ = 0;
};

} // namespace rocks::ui
