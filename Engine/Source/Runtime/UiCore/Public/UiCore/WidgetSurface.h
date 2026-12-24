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

// 보관 표면 배율을 맞추는 단위(1/16)다. 배치 배율이 조금 흔들려도 타깃을 다시 만들지 않는다
// (Docs/Design/UiToolkit 45.6절 3항·45.7절 SH-F1).
inline constexpr float SurfaceScaleSteps = 16.0f;
// 보관 내용 표면 긴 변의 상한(화소)이다. 선명해야 하므로 데스크톱 장치가 보장하는 2D 텍스처
// 크기(D3D11 FL11·Vulkan 일반)로 둔다(5K 창 전체 레이어도 배율 2 그대로다). 장치 한계가 이보다
// 작으면 렌더 타깃 만들기가 실패해 Record 오류로 올라온다(조용히 줄이지 않는다).
inline constexpr float MaxSurfacePixels = 16384.0f;

// 보관 표면 배율이다. layout 변환(DPI·배치 배율)의 x축 길이를 1/16 단위로 맞추고 최소 1/16이다.
// render 변환(팝업 확대 애니메이션 등)은 넣지 않는다 — 애니메이션 동안 타깃을 매 프레임 다시
// 만들지 않게. 예: 배율 2 창 → 2, 1.3 → 1.3125.
ROCKS_UICORE_API float QuantizedSurfaceScale(const AffineTransform2D& layout) noexcept;
// bounds의 긴 변 × scale의 올림이 maxPixels를 넘으면 넘지 않게 낮춘 배율이고, 아니면 scale이다.
ROCKS_UICORE_API float LimitSurfaceScale(float scale, const Box2<float>& bounds,
                                         float maxPixels = MaxSurfacePixels) noexcept;

// 보관 표면 전체를 덮는 표면 좌표 기하다(원점에서 ceil(bounds 크기 × scale) 화소 — 타깃 크기).
// 표면 기록(RecordContent)은 이 기하의 always clip을 쌓고 기록을 붙인다. 표면 밖은 그려지지
// 않으므로 그 안의 교차 없는 clip도 표면 밖으로 나가지 않는다는 것을 clip 상태로 나타낸다
// (Docs/Design/UiToolkit 48.2.3절 — 장벽).
//   bounds: SurfaceBounds(요소 크기)가 준 로컬 사각형. scale: SurfaceScale().
//   PaintList::ClipOptions barrier;
//   barrier.always = true;
//   if (auto pushed = output.PushClip(SurfaceClipGeometry(bounds, scale), barrier); pushed) {
//       auto appended = output.TryAppendRecorded(boxes, pools);
//       output.PopClip();
//   }
ROCKS_UICORE_API Geometry SurfaceClipGeometry(const Box2<float>& bounds, float scale) noexcept;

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
    // 안쪽 표면(보관 표면·viewport)이 다시 그려지면 이 표면도 같은 프레임에 다시 캡처하는지다(기본
    // 거짓 — 자기 NeedsCapture만 따른다). 안쪽 표면은 같은 텍스처에 다시 그려지므로 내용 기록만
    // 보는 표면은 그 변화를 알 수 없다(Docs/Design/UiToolkit 53.10.3절 4항).
    virtual bool FollowsInnerSurfaces() const noexcept;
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
