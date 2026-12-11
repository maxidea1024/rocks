#pragma once

#include <Core/Memory/SharedPtr.h>
#include <UiCore/PaintList.h>
#include <UiCore/Rendering/UiTexture.h>

namespace rocks::ui {

class ViewportSource;

} // namespace rocks::ui

namespace rocks::ui {

// 그리기 트리와 렌더 호스트 사이의 표면 계약이다. GPU 장치와 텍스처의 수명은 호스트가 관리한다.
enum class WidgetSurfaceKind : uint8 {
    RetainedContent,
    PostBuffer,
    Scene
};

inline constexpr uint32 PostBufferChannelCount = 5;

class ROCKS_UICORE_API WidgetSurface {
public:
    virtual ~WidgetSurface() noexcept = default;
    virtual WidgetSurfaceKind SurfaceKind() const noexcept = 0;
    virtual bool WantsManagedSurface() const noexcept = 0;
    virtual SlotHandle ManagedSurface() const noexcept = 0;
    virtual void SetManagedSurface(SlotHandle texture) noexcept = 0;

    // 장면 표면(viewport)에 장면을 대는 source다(Docs/Design/UiToolkit 18.3절). 없으면 외부 장면
    // 텍스처를 쓰거나 그리지 않는다.
    virtual SharedPtr<ViewportSource> GetViewportSource() const noexcept;
    // 같은 패스의 같은 채널은 한 표면을 공유한다. 비트 i는 i번 후처리 버퍼의 요청이다.
    virtual uint32 RequestedPostBuffers() const noexcept;
    virtual SlotHandle GetPostBuffer(uint32 channel) const noexcept;
    virtual void SetPostBuffer(uint32 channel, SlotHandle texture) noexcept;
    virtual bool NeedsCapture(uint64 frame) const noexcept;
    virtual Result<void> RecordContent(PaintList& output) const noexcept;

    // 아래는 보관 표면(RetainedContent)의 모양이다(Docs/Design/UiToolkit 45.6절 2·3·5항). 기본값은
    // 요소 사각형 그대로의 premultiplied 표면이고 자손을 대신 보인다(OffscreenLayer).
    //
    // 자손이 이 표면을 통해서만 보이는지다. 참이면 recorder가 자손 표면(post buffer·장면·안쪽 보관
    // 표면)을 이 표면에 묶는다. 거짓이면(모양 그림자 마스크 — 자손은 창에 직접 그려진다) 자손
    // 표면은 이 표면과 무관하게 남는다.
    virtual bool ReplacesContent() const noexcept;
    // 표면이 덮는 로컬 사각형이다. elementSize는 요소 크기이고 기본은 {0, elementSize}다.
    // RecordContent는 이 사각형 최소를 원점으로, SurfaceScale을 곱해 기록한다.
    virtual Box2<float> SurfaceBounds(Vec2 elementSize) const noexcept;
    // 로컬 단위 하나의 표면 화소 수다(기본 1). 타깃 크기는 ceil(사각형 크기 × 배율)이다.
    virtual float SurfaceScale() const noexcept;
    // 관리 표면을 읽는 방식이다(기본 Premultiplied).
    virtual UiTextureSampling SurfaceSampling() const noexcept;
    // 0보다 크면 recorder가 내용을 이 σ(표면 화소)로 흐린 두 번째 타깃을 만들어 그것을 관리
    // 표면으로 넘긴다(기본 0 — 흐리지 않는다).
    virtual float SurfaceBlurSigma() const noexcept;
};

} // namespace rocks::ui
