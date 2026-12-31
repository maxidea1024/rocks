#pragma once

#include <UiCore/Rendering/UiRenderer.h>

namespace rocks::ui {

// 그리지 않는 렌더러다(UE FSlateNullRenderer). headless 실행과 CPU 시험에 쓴다. id를 발급·반환하고
// 그리기 호출을 센다. 캡처는 0으로 채운 픽셀이다.
class ROCKS_UICORE_API NullUiRenderer final : public UiRenderer {
public:
    struct Stats {
        uint64 drawCalls = 0;
        uint64 targetsDrawn = 0;
        uint64 passesDrawn = 0;
        uint64 packetsDrawn = 0;
        // 성공한 갱신 수다(전체와 영역 모두).
        uint64 textureUpdates = 0;
        // 그 가운데 영역 갱신(UpdateTextureRegion) 수다.
        uint64 textureRegionUpdates = 0;
        // 갱신한 화소의 byte 합이다(영역은 사각형 안의 화소만).
        uint64 textureUpdateBytes = 0;
        uint64 passesSkipped = 0;
        uint64 materialUpdates = 0;
        // 그린 흐림 pass 수다(passesDrawn에도 든다 — Docs/Design/UiToolkit 45.6절 5항).
        uint64 blurPassesDrawn = 0;
        // 받은 머티리얼 값 읽기 요청 수다.
        uint64 materialValueRequests = 0;
    };

    explicit NullUiRenderer(Allocator& allocator) noexcept;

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
    // 머티리얼은 id만 발급하고 기술 모양(수)만 검사한다(41.4절 b2 6항 — UpdateMaterial의 키·종류
    // 검사는 하지 않는다: UiCore는 MaterialSchema에 의존하지 않는다, 41.12절 4항). 갱신은 실제
    // 렌더러처럼
    // 다음 DrawWindows까지 보류로 센다(HasPendingMaterialUpdates — 41.12절 5항, 호스트 다시 그리기
    // 시험).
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
    Result<bool> IsInitialUploadComplete(UiTextureId texture) const noexcept override;
    Result<void> DrawWindows(UiDrawBuffer& buffer) noexcept override;
    Result<uint64> RequestCapture(UiTextureId target) noexcept override;
    Result<void> WaitCapture(uint64 capture) noexcept override;
    Result<void> TakeCapture(uint64 capture, Array<uint8>& rgba) noexcept override;
    // 모든 칸이 SetMaterialValue의 색인 결과를 바로 준다.
    Result<uint64> RequestMaterialValues(UiMaterialId material, uint32 width,
                                         uint32 height) noexcept override;
    Result<void> TakeMaterialValues(uint64 request, Array<LinearColor>& values) noexcept override;
    void CancelMaterialValues(uint64 request) noexcept override;
    Result<void> Flush() noexcept override;
    uint64 DroppedTargetCount() const noexcept override {
        return droppedTargets_;
    }

    // 렌더 lane이 대상 하나를 버린 것으로 친다(DroppedTargetCount를 쓰는 쪽의 시험).
    void NoteDroppedTarget() noexcept {
        ++droppedTargets_;
    }

    // 올바른 다음 텍스처 갱신 하나(전체 또는 영역)를 error로 실패시킨다(쓰는 쪽의 실패 시험).
    void FailNextTextureUpdate(ErrorCode error) noexcept {
        nextUpdateError_ = error;
    }

    // 마지막으로 성공한 영역 갱신의 사각형이다(없었으면 빈 사각형).
    UiTextureRegion LastTextureRegion() const noexcept {
        return lastRegion_;
    }

    // 살아 있는 텍스처·창 표면 수다(누수 확인).
    usize LiveTextures() const noexcept;
    usize LiveWindowSurfaces() const noexcept;
    usize LiveMaterials() const noexcept;
    // 가져가거나 거두지 않은 머티리얼 값 요청 수다.
    usize LiveMaterialValueRequests() const noexcept;
    // 머티리얼 값 읽기의 결과다(시험). state가 None이면 모든 칸이 value이고, 아니면
    // TakeMaterialValues가 그 오류를 돌려준다(NotReady면 요청이 남는다).
    void SetMaterialValue(const LinearColor& value, ErrorCode state = ErrorCode::None) noexcept;
    // SetDefaultMaterial로 정한 대체 머티리얼이다(없으면 NoUiMaterial).
    UiMaterialId DefaultMaterial() const noexcept;
    // 마지막 DrawWindows 버퍼의 머티리얼 시간이다(호스트 시간 시험 — 41.15절).
    const UiMaterialTime& LastMaterialTime() const noexcept {
        return lastMaterialTime_;
    }

    const Stats& Statistics() const noexcept;

protected:
    // 그리지 않으므로 받기만 한다(headless 게임의 설정 화면도 성공한다).
    Result<void> ApplyColorVision(const ColorVisionSettings& settings) noexcept override;
    Result<void> ApplyHdrOutput(const UiHdrOutputSettings& settings) noexcept override;

private:
    // FailNextTextureUpdate로 정한 오류를 꺼낸다(없으면 성공).
    Result<void> TakeUpdateFailure() noexcept;

    uint64 droppedTargets_ = 0;
    ErrorCode nextUpdateError_ = ErrorCode::None;
    UiTextureRegion lastRegion_{};

    // 갱신 검사에 쓰는 등록 때 수다.
    struct MaterialShape {
        explicit MaterialShape(Allocator& allocator) noexcept : textures(allocator) {
        }

        usize parameterCount = 0;
        uint32 referencedTextureCount = 0;
        // 다음 DrawWindows까지 보류한 갱신이 있는지다.
        bool pending = false;
        // 읽는 텍스처다(MaterialContentRevision).
        Array<UiTextureId> textures;
    };

    struct Capture {
        uint64 id = 0;
        uint32 width = 0;
        uint32 height = 0;
    };

    struct ValueRequest {
        uint64 id = 0;
        uint32 width = 0;
        uint32 height = 0;
    };

    // 텍스처 내용이 마지막으로 바뀐 때의 전체 revision이다(41.18절 — 바뀐 적 없는 텍스처는 목록에
    // 없다).
    struct ContentMark {
        UiTextureId texture{};
        uint64 revision = 0;
    };

    Allocator& allocator_;
    SlotArray<UiTextureDesc> textures_;
    SlotArray<UiWindowSurfaceDesc> windows_;
    SlotArray<MaterialShape> materials_;
    usize pendingMaterials_ = 0;
    UiMaterialId defaultMaterial_ = NoUiMaterial;
    UiMaterialTime lastMaterialTime_{};
    Array<Capture> captures_;
    Array<ValueRequest> valueRequests_;
    LinearColor materialValue_{};
    ErrorCode materialValueState_ = ErrorCode::None;
    Array<ContentMark> contentMarks_;
    uint64 textureContentRevision_ = 0;
    uint64 nextCapture_ = 0;
    uint64 nextValueRequest_ = 0;
    Stats stats_;
    // 렌더러 생존 표지다(첫 CreateMaterial 때 만든다 — 41.12절 6항).
    SharedPtr<UiRendererLifetime> lifetime_;
};

} // namespace rocks::ui
