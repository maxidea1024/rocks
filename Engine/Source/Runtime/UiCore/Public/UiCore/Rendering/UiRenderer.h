#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <UiCore/Rendering/ColorVision.h>
#include <UiCore/Rendering/UiHdrOutput.h>
#include <UiCore/Rendering/UiDrawBuffer.h>
#include <UiCore/Rendering/UiMaterial.h>

namespace rocks::ui {

// 렌더러 생존 표지다(Docs/Design/UiToolkit 41.12절 6항). 렌더러가 SharedPtr로 쥐고, 렌더러보다 오래
// 살 수 있는 소유자(MaterialBrush)가 WeakPtr로 본다. 내용은 없다.
struct UiRendererLifetime {};

// 영역 갱신의 규칙이다(UiRenderer::UpdateTextureRegion — 모든 구현이 같은 검사를 쓴다). 실패는 모두
// InvalidArgument다:
// - 갱신 텍스처(UiTextureUsage::Dynamic)가 아니거나 형식이 External
// - 빈 사각형, 텍스처를 넘는 사각형
// - 행 byte보다 작은 rowPitch, 마지막 행까지 담지 못한 pixelBytes
ROCKS_UICORE_API Result<void> CheckUiTextureRegion(const UiTextureDesc& desc,
                                                   const UiTextureRegion& region, usize rowPitch,
                                                   usize pixelBytes) noexcept;

// UI 렌더러 계약이다(UE FSlateRenderer, Docs/Design/UiToolkit 3.7·18.3절). 그래픽 타입이 없고 모든
// 호출은 게임 lane 하나에서 한다(그래서 UE의 자원 critical section이 없다). UiRender가 RenderLane
// 위에 구현하고(LaneUiRenderer), NullUiRenderer는 headless 실행·CPU 시험에 쓴다.
//
// 자원은 id로만 오간다. 텍스처를 해제·크기 변경해도 이미 넘긴 프레임은 그때의 장치 자원을 쓰고,
// 장치 자원은 그 프레임의 GPU 완료 뒤 회수된다(구현의 책임).
//
// 사용 예(한 프레임):
//   auto buffer = renderer.AcquireDrawBuffer();              // 하나뿐이라 반환 전 다시 얻으면 Busy
//   recorder.Record(root, frame, width, height, *buffer.Value());
//   buffer.Value()->AddWindow(surface, width, height, background, batch);
//   glyphs.Upload(renderer);                                 // atlas 페이지는 기록 뒤·그리기 전
//   renderer.DrawWindows(*buffer.Value());
//   renderer.ReleaseDrawBuffer(*buffer.Value());
class ROCKS_UICORE_API UiRenderer {
public:
    explicit UiRenderer(Allocator& allocator) noexcept;
    virtual ~UiRenderer() noexcept = default;

    UiRenderer(const UiRenderer&) = delete;
    UiRenderer& operator=(const UiRenderer&) = delete;

    // 창 표면(스왑 체인)을 만든다. 결과를 동기로 돌려준다(도킹의 탭 띄우기가 실패를 바로 알도록).
    virtual Result<UiWindowSurfaceId>
    CreateWindowSurface(const UiWindowSurfaceDesc& desc) noexcept = 0;
    virtual Result<void> ResizeWindowSurface(UiWindowSurfaceId surface, uint32 width,
                                             uint32 height) noexcept = 0;
    // 돌아오면 그 표면으로 게시한 그리기가 모두 끝나 있다. 그 뒤 native 창을 부순다.
    virtual Result<void> DestroyWindowSurface(UiWindowSurfaceId surface) noexcept = 0;

    // 텍스처를 만든다. pixels는 비었거나(렌더 타깃·나중에 채울 갱신 텍스처) 위에서 아래 순서의 전체
    // 픽셀(width × height × 형식 byte)이다. 크기가 틀리거나 렌더 타깃이 픽셀을 받거나 형식이
    // Rgba8·Rgba8Srgb가 아니거나 External(바깥 텍스처 — 구현의 등록 함수로 잇는다)이면
    // InvalidArgument다.
    virtual Result<UiTextureId> CreateTexture(const UiTextureDesc& desc,
                                              Span<const uint8> pixels) noexcept = 0;
    // 내용 전체를 바꾼다. 정적 텍스처·렌더 타깃은 InvalidArgument다.
    virtual Result<void> UpdateTexture(UiTextureId texture, Span<const uint8> pixels) noexcept = 0;
    // 사각형 region만 바꾼다(Docs/Design/UiToolkit 49.7절). pixels는 사각형 왼쪽 위 화소부터이고 행
    // 간격은 rowPitch byte다. 그래서 큰 원본의 일부를 다시 담지 않고 넘긴다. 호출이 돌아오면
    // pixels를 버려도 된다. 전체 갱신과 부른 순서대로 적용된다. 모르는 id는 NotFound, 나머지
    // 실패는 CheckUiTextureRegion과 같고, 실패한 갱신은 내용을 바꾸지 않는다.
    //
    // 사용 예(폭 width인 R8 원본의 (x, y)부터 8 × 8):
    //   const usize start = y * width + x;
    //   renderer.UpdateTextureRegion(id, {x, y, 8, 8}, width,
    //                                {source.Data() + start, source.Size() - start});
    virtual Result<void> UpdateTextureRegion(UiTextureId texture, const UiTextureRegion& region,
                                             usize rowPitch, Span<const uint8> pixels) noexcept = 0;
    // 렌더 타깃 크기를 바꾼다. id는 그대로이고 내용은 정해지지 않는다.
    virtual Result<void> ResizeRenderTarget(UiTextureId texture, uint32 width,
                                            uint32 height) noexcept = 0;
    virtual void ReleaseTexture(UiTextureId texture) noexcept = 0;
    // 텍스처 설명이다. 모르는 id는 NotFound다.
    virtual Result<UiTextureDesc> DescribeTexture(UiTextureId texture) const noexcept = 0;

    // 초기 업로드 추적을 요청한(UiTextureDesc::trackInitialUpload) 정적 텍스처의 첫 업로드가
    // GPU에서 끝났는지 기다리지 않고 묻는다(원격 이미지가 다 올라간 뒤 페이드인 —
    // RemoteImage.ko.md). 진행 중이면 거짓, 쓸 수 있으면 참이다. 오류: 모르는·해제된 id는 NotFound,
    // 추적을 요청하지 않은 텍스처는 InvalidArgument, 생성·업로드 실패와 렌더 lane 실패는 그 원인
    // 오류, 장치 손실은 Destroyed, 만료된 렌더 자원은 StaleHandle, 이 기능이 없는 렌더러는
    // Unsupported다(기본 — 원격 이미지는 이때 실패로 보이므로 원격 이미지를 쓰는 렌더러는 반드시
    // 구현한다).
    //
    // 사용 예:
    //   auto done = renderer.IsInitialUploadComplete(texture);
    //   if (done && done.Value()) { StartFadeIn(); }
    virtual Result<bool> IsInitialUploadComplete(UiTextureId texture) const noexcept;
    // 머티리얼을 등록한다(Docs/Design/UiToolkit 41.4절 b2 — 기술·수명은 UiMaterial.h).
    // brush.material에 넣어 그린다. 판정(셰이더·형식 artifact·텍스처)은 그릴 때 하고 실패는 대체로
    // 그린다(b3 표) — 등록은 기술 모양만 검사한다. 오류: textures 수 < referencedTextureCount는
    // InvalidArgument, 머티리얼을 그리지 않는 렌더러는 Unsupported(기본).
    //
    // 사용 예:
    //   auto id = renderer.CreateMaterial(desc);
    //   if (id) { brush.material = id.Value(); }
    virtual Result<UiMaterialId> CreateMaterial(const UiMaterialDesc& desc) noexcept;
    // 파라미터·텍스처를 바꾼다(동적 인스턴스 값 — 41.12절 4항). 검사는 바로 하고, 값은 id마다
    // 마지막 것만 남겨 다음 프레임 기록(DrawWindows) 앞에 한 번 보낸다(같은 프레임에 여러 번 불러도
    // 렌더 작업은 하나다). 파라미터는 등록 때 표와 수·키·종류가 같아야 하고(값만 다르다), 텍스처는
    // referencedTextureCount 칸 이상이어야 한다(런타임 칸 수는 바뀔 수 있다). 값은 돌아오기 전에
    // 복사된다(UiMaterial.h 수명). 오류: 모르는 id NotFound, 수·키·종류가 틀리면 InvalidArgument,
    // 할당 실패, 기본 Unsupported.
    virtual Result<void> UpdateMaterial(UiMaterialId material,
                                        Span<const material::MaterialParameterInfo> parameters,
                                        Span<const UiTextureId> textures) noexcept;
    // 해제한다. 이미 넘긴 프레임은 그때의 머티리얼로 그린다. 대체 머티리얼(SetDefaultMaterial)이면
    // 대체도 지운다. 모르는 id는 무시한다.
    virtual void ReleaseMaterial(UiMaterialId material) noexcept;
    // 자기 머티리얼을 그릴 수 없는 brush가 대신 쓸 머티리얼이다(b3 대체 표 — 엔진 기본 머티리얼).
    // 호스트가 부른다. NoUiMaterial은 대체를 지운다. 오류: 모르는 id NotFound, 기본 Unsupported.
    virtual Result<void> SetDefaultMaterial(UiMaterialId material) noexcept;
    // 아직 보내지 않은 머티리얼 갱신이 있는지다(41.12절 5항 — 창은 바뀐 프레임만 그리므로, 값만
    // 바뀐 프레임도 호스트가 이것을 보고 다시 그린다). 게시가 실패해 재시도를 기다리는 갱신은 세지
    // 않는다(다른 이유로 그리는 프레임에 다시 보낸다 — 41.12절 4항). 기본 거짓이다.
    virtual bool HasPendingMaterialUpdates() const noexcept;
    // UI 그리기 밖에서 텍스처 내용이 바뀌었다고 알린다(Docs/Design/UiToolkit 41.18절 — 장면
    // viewport가 렌더 타깃을 그린 프레임 등). 창은 그리기 목록이 바뀐 프레임만 제출하므로, 이
    // 텍스처를 그리는 창은 목록이 같아도 다음 프레임에 다시 제출한다.
    // UpdateTexture·ResizeRenderTarget은 구현이 스스로 올린다. 모르는 id는 무시한다. 기본은 아무
    // 일도 하지 않는다.
    //
    // 사용 예(장면 프레임이 타깃을 그린 뒤):
    //   renderer.NoteTextureContentChanged(viewportTarget);
    virtual void NoteTextureContentChanged(UiTextureId texture) noexcept;
    // 텍스처 내용 revision이다(41.18절). 인자 없는 것은 모든 텍스처의 바뀜을 세고, 텍스처별 것은 그
    // 텍스처가 마지막으로 바뀐 때의 전체 값이다. 둘 다 늘기만 한다. 모르는 id·기본은 0이다.
    virtual uint64 TextureContentRevision() const noexcept;
    virtual uint64 TextureContentRevision(UiTextureId texture) const noexcept;
    // 머티리얼이 읽는 텍스처의 내용 revision 가운데 가장 큰 값이다. 머티리얼로 그린 상자는 명령에
    // 그 텍스처가 없으므로, 다시 그릴지 볼 때 함께 묻는다(DrawsChangedContent). 모르는 id와 기본은
    // 0이다.
    virtual uint64 MaterialContentRevision(UiMaterialId material) const noexcept;
    // 렌더러 생존 표지다(41.12절 6항). 머티리얼을 그리는 렌더러는 첫 CreateMaterial 때 만들어
    // 소멸할 때까지 쥔다. 표지가 없으면 빈 WeakPtr다(기본).
    virtual WeakPtr<UiRendererLifetime> LifetimeToken() const noexcept;

    // RequestMaterialValues가 받는 가장 큰 한 변이다.
    static constexpr uint32 MaxMaterialValueSize = 4096;

    // 장치를 잃었는지다(어느 스레드에서나 부른다). 잃은 뒤에는 캐시에 남은 텍스처도 표시를 멈춘다.
    // 헤드리스 렌더러는 거짓이다.
    virtual bool IsDeviceLost() const noexcept;
    // 마지막 DrawWindows가 렌더 lane 프레임 slot을 기다린 시간(ms)이다(Docs/Design/UiToolkit 50.2절
    // — 예산 측정이 제출 CPU에서 뺀다). 기다리는 slot이 없는 렌더러는 0이다(기본).
    virtual double LastDrawWaitMilliseconds() const noexcept;
    // 받아 놓고 그리지 못한 UI 대상(창·오프스크린과 그 앞 표면 pass)의 누계다. 늘기만 하고 어느
    // 스레드에서나 읽는다. 표면 기록기가 이 수가 늘면 보관 표면을 다시 캡처한다(버려진 pass의
    // 타깃은 비었거나 옛 내용인데 요소는 그렸다고 안다 — Docs/Design/UiToolkit 53.10.8절 6항).
    // 제출한 프레임을 버릴 수 없는 렌더러는 0이다(기본).
    virtual uint64 DroppedTargetCount() const noexcept;
    // 모아 둔 대상을 그리지 못하고 버렸음을 알린다(DroppedTargetCount가 count만큼 는다). 그 대상을
    // 그렸다고 여긴 창과 보관 표면이 다시 그린다. 세지 않는 렌더러에서는 아무 일도 하지
    // 않는다(기본).
    //
    // 사용 예(글리프를 올리지 못해 프레임을 내지 않는다):
    //   if (!uploaded) { renderer.NoteDroppedTargets(buffer.Targets().Size()); }
    virtual void NoteDroppedTargets(usize count) noexcept;

    // buffer의 대상을 그린다. 내용은 돌아오기 전에 복사된다. 대상이 없으면 아무것도 하지 않는다.
    // 실패: 모르는 창 표면·오프스크린 대상 NotFound, 오프스크린 대상이 렌더 타깃이 아니거나 크기가
    // 다르면 InvalidArgument. 모르는(해제된) 표면 pass 대상은 그 pass만 건너뛰고, 모르는 텍스처
    // id를 읽는 그리기 명령도 건너뛴다(단색으로 그리지 않는다).
    virtual Result<void> DrawWindows(UiDrawBuffer& buffer) noexcept = 0;

    // 렌더 타깃 내용을 읽는다(그 텍스처를 그린 DrawWindows 뒤). 결과는 WaitCapture 뒤 TakeCapture로
    // 받는다: 위에서 아래 순서 RGBA8(형식 그대로, 4 byte/픽셀). TakeCapture는 모르는(이미 가져간)
    // 번호면 NotFound, 아직 결과가 없으면 NotReady다.
    virtual Result<uint64> RequestCapture(UiTextureId target) noexcept = 0;
    virtual Result<void> WaitCapture(uint64 capture) noexcept = 0;
    virtual Result<void> TakeCapture(uint64 capture, Array<uint8>& rgba) noexcept = 0;

    // 머티리얼 하나를 화면과 따로 그려 선형 색을 읽는다(Docs/Design/UiToolkit 41.11절 12항 — 노드
    // 미리보기의 값 툴팁). 기다리지 않는다: 요청 번호로 TakeMaterialValues를 NotReady가 아닐 때까지
    // 부른다. uv 0–1인 사각형을 width x height로 검은 바탕 위에 그리고, 시간은 마지막으로 그린
    // 프레임의 것이다. 보류한 UpdateMaterial 값은 다음 프레임부터 보인다. 오류: 모르는 id NotFound,
    // 크기가 0이거나 MaxMaterialValueSize를 넘으면 InvalidArgument, 렌더 lane 게시 실패, 기본
    // Unsupported.
    //
    // 사용 예:
    //   auto request = renderer.RequestMaterialValues(brush->Id(), 16, 16);
    //   ... 프레임마다 ...
    //   Array<LinearColor> values(allocator);
    //   auto taken = renderer.TakeMaterialValues(request.Value(), values);
    //   if (taken) { Show(values[y * 16 + x]); }
    //   else if (taken.Error() != ErrorCode::NotReady) { ... 다시 묻지 않는다 ... }
    virtual Result<uint64> RequestMaterialValues(UiMaterialId material, uint32 width,
                                                 uint32 height) noexcept;
    // 읽은 값을 가져간다: 위에서 아래 순서, 한 칸에 색 하나. 성공과 NotReady 아닌 오류는 요청을
    // 끝낸다. 오류: 아직이면 NotReady, 모르는(끝난) 번호 NotFound, 머티리얼을 그리지 못했거나
    // 읽지 못했으면 DependencyFailed, 할당 실패, 렌더 lane 실패는 그 오류.
    virtual Result<void> TakeMaterialValues(uint64 request, Array<LinearColor>& values) noexcept;
    // 요청을 거둔다. 모르는 번호는 무시한다.
    virtual void CancelMaterialValues(uint64 request) noexcept;

    // 지금까지 넘긴 그리기·자원 작업이 렌더러에서 처리될 때까지 기다린다(UE
    // FlushRenderingCommands). 창 그리기는 이때 present까지 끝나 있다 — 크기 조절 중 그리기가 OS
    // 크기 변경 루프로 돌아가기 전에 부른다(Docs/Design/UiToolkit 18.5절).
    virtual Result<void> Flush() noexcept = 0;

    // 모든 창의 색각 보정·흉내를 정한다(Docs/Design/Renderer 51.8.8절). 창에 UI를 다 그린 뒤 창
    // 전체 색에 건다 — 게임 화면도 함께 바뀐다. 오프스크린 대상에는 걸지 않는다. 창은 바뀐 것이
    // 없어도 다음 프레임에 다시 그려진다(OutputRevision). 실패: 모르는 종류·NaN은 InvalidArgument,
    // 색각을 걸지 못하는 렌더러는 Unsupported, 렌더 lane 게시 실패. 실패하면 앞 설정을 그대로 쓴다.
    //
    // 사용 예(게임 설정 화면):
    //   windows.Renderer().SetColorVision({ColorVisionType::Deuteranope, 1.0f, true, false});
    Result<void> SetColorVision(const ColorVisionSettings& settings) noexcept;
    const ColorVisionSettings& ColorVision() const noexcept;
    // 창을 HDR 화면에 내는 설정을 정한다(Docs/Design/Renderer 51.8.17절). 모든 창에 걸고, 화면의
    // HDR이 꺼져 있는 창은 SDR 그대로다. 같은 값이면 아무 일도 없어 프레임마다 불러도 된다. 창은
    // 바뀐 것이 없어도 다시 그려진다. 실패: 범위 밖 값은 InvalidArgument, HDR 창을 내지 못하는
    // 렌더러는 Unsupported, 렌더 lane 게시 실패. 실패하면 앞 설정을 그대로 쓴다.
    //
    // 사용 예:
    //   renderer.SetHdrOutput({.enabled = true, .encoding = UiHdrEncoding::ScRgb});
    Result<void> SetHdrOutput(const UiHdrOutputSettings& settings) noexcept;
    const UiHdrOutputSettings& HdrOutput() const noexcept;
    // 창 전체의 색을 바꾸는 설정이 바뀔 때마다 는다. 창은 그리기 목록이 바뀐 프레임만 제출하므로 이
    // 값이 달라지면 목록이 같아도 다시 제출한다.
    uint64 OutputRevision() const noexcept;

    // 렌더 타깃(UiTextureUsage::RenderTarget)을 만든다. blendSpace가 형식을 정한다(Gamma는 Rgba8,
    // Linear는 Rgba8Srgb). 창에 보일 UI는 Gamma, 3D 장면이 그리거나 읽는 타깃은 Linear다.
    Result<UiTextureId>
    CreateRenderTarget(uint32 width, uint32 height, UiTextureSampling sampling,
                       UiTargetBlendSpace blendSpace = UiTargetBlendSpace::Gamma) noexcept;

    // 그리기 버퍼를 얻는다(UE AcquireDrawBuffer). 비워져 있다. 반환하기 전에 다시 얻으면 Busy다.
    Result<UiDrawBuffer*> AcquireDrawBuffer() noexcept;
    // 얻은 버퍼를 돌려준다(내용은 버린다).
    void ReleaseDrawBuffer(UiDrawBuffer& buffer) noexcept;

protected:
    // SetColorVision이 고친 설정을 구현에 넘긴다. 기본은 Unsupported다.
    virtual Result<void> ApplyColorVision(const ColorVisionSettings& settings) noexcept;
    // SetHdrOutput이 고친 설정을 구현에 넘긴다. 기본은 Unsupported다.
    virtual Result<void> ApplyHdrOutput(const UiHdrOutputSettings& settings) noexcept;

private:
    UiDrawBuffer buffer_;
    ColorVisionSettings colorVision_;
    UiHdrOutputSettings hdrOutput_;
    uint64 outputRevision_ = 0;
    bool acquired_ = false;
};

} // namespace rocks::ui
