#pragma once

#include <UiCore/CacheRoot.h>
#include <UiCore/Declarative.h>
#include <UiCore/Styles/BoxShadow.h>
#include <UiCore/WidgetSurface.h>

#include <UiFramework/Layout/SizeBox.h>

namespace rocks::ui {

// 그림자 모양의 출처다(Docs/Design/UiToolkit 45.3절 6항·45.6절).
enum class ShadowShape : uint8 {
    // 자기 사각형(모서리 반경 cornerRadius)의 상자 그림자다(CSS box-shadow).
    Box,
    // 자식이 그린 알파(글자·아이콘·이미지·임의 조합)를 따르는 그림자다(CSS filter: drop-shadow).
    Content
};

// Content 마스크 화소 σ의 상한이다. 흐림이 이보다 크면 마스크 배율을 낮춘다(흐려서 보이지 않는다
// — 45.6절 3항).
inline constexpr float ShadowMaskSigmaPixels = 8.0f;
// Content 마스크의 긴 변 상한(화소)이다.
inline constexpr float MaxShadowMaskPixels = 4096.0f;
// Content 마스크 배율을 맞추는 단위(1/16)다. 배치 배율이 조금 흔들려도 타깃을 다시 만들지 않는다.
inline constexpr float ShadowMaskScaleSteps = 16.0f;

// 자식 하나 뒤에 그림자를 그린다(UE에는 없다 — CSS box-shadow·drop-shadow, Docs/Design/UiToolkit
// 45.3절 6항·45.6절). 아무 요소나 감싸면 그림자가 생기는 범용 경로다. 원하는 크기는 자식과 같고
// 그림자는 배치에 영향이 없다. 그림자는 자기 경계 밖으로 나가며 자기 경계로는 자르지 않는다(자르는
// 부모 안에서는 잘린다). 보관 표면(OffscreenLayer처럼 요소 경계 크기의 표면) 안에 두면 그림자가 그
// 표면 경계에서 잘리므로, 그림자 범위(offset + spread + 1.5 × blur)만큼 여백을 두고 감싼다.
//
// 모양:
// - Box: 사각형(cornerRadius)의 해석식 그림자다. 원래 상자 안에는 그림자를 그리지 않아 반투명 자식
//   아래로 비치지 않는다.
// - Content: 자식 알파를 마스크 표면에 그려 흐린 그림자다(SurfaceRecorder가 표면을 만든다 — 그
//   전·recorder 없는 기록에서는 그림자 없이 자식만 그린다). spread는 없다(0이 아니면
//   InvalidArgument). 원래 모양 안을 비우지 않아(CSS drop-shadow와 같다) 반투명 자식 아래로
//   그림자가 비친다. 자식은 창에 그대로 그려지고(화질·입력·배치 그대로), 마스크는 자식 기록이
//   바뀔 때만 다시 그린다(이동·스크롤만 한 프레임은 다시 그리지 않는다). 마스크는 자기 경계에
//   흐림 여백(3σ)을 더한 사각형이라, 그 밖으로 넘친 자식 그림에는 그림자가 없다.
//
// 사용 예(둥근 카드에 중간 높이 그림자, 아이콘 모양 그림자):
//   auto card = ShadowBox::Make(allocator, {.content = panel,
//                                           .shadow = ShadowElevationMedium,
//                                           .cornerRadius = {8, 8, 8, 8}});
//   auto icon = ShadowBox::Make(allocator, {.content = image,
//                                           .shadow = ShadowElevationLow,
//                                           .shape = ShadowShape::Content});
class ROCKS_UIFRAMEWORK_API ShadowBox final : public SizeBox, public WidgetSurface {
    ROCKS_UI_ELEMENT(ShadowBox, SizeBox)

public:
    struct Args {
        ElementChild content{};
        BoxShadow shadow{};
        // 그림자 상자의 모서리 반경(왼쪽 위부터 시계 방향, 로컬 단위)이다. 자식 모양과 맞춘다(Box만
        // 쓴다).
        Vec4 cornerRadius{};
        ShadowShape shape = ShadowShape::Box;
        ElementArgs common{};
    };

    // Build·Make로 중첩할 때 자식과 그림자를 한 번에 연결한다. 값이 무효면 InvalidArgument다.
    Result<void> Construct(Args&& args) noexcept;

    explicit ShadowBox(Allocator& allocator) noexcept;

    // 그림자다. 값이 유한하지 않거나 blur가 음수이거나 색이 무효면 InvalidArgument이고 값은
    // 그대로다. Content에서 spread ≠ 0도 InvalidArgument다.
    Result<void> SetShadow(const BoxShadow& shadow) noexcept;
    const BoxShadow& GetShadow() const noexcept;
    // 모서리 반경이다. 음수·유한하지 않으면 InvalidArgument다.
    Result<void> SetCornerRadius(Vec4 corners) noexcept;
    Vec4 GetCornerRadius() const noexcept;
    // 모양 출처다. 지금 그림자의 spread가 0이 아니면 Content는 InvalidArgument다.
    Result<void> SetShape(ShadowShape shape) noexcept;
    ShadowShape GetShape() const noexcept;

    Result<void> TryAddChild(const SharedPtr<Element>& child) noexcept override;
    bool RemoveChild(Element& child) noexcept override;

    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;

    // WidgetSurface(Content의 그림자 마스크 — 45.6절 2·3항). Box에서는 GetWidgetSurface가 null이다.
    WidgetSurface* GetWidgetSurface() noexcept override;
    WidgetSurfaceKind SurfaceKind() const noexcept override;
    bool WantsManagedSurface() const noexcept override;
    SlotHandle ManagedSurface() const noexcept override;
    void SetManagedSurface(SlotHandle texture) noexcept override;
    bool NeedsCapture(uint64 frame) const noexcept override;
    Result<void> RecordContent(PaintList& output) const noexcept override;
    bool ReplacesContent() const noexcept override;
    Box2<float> SurfaceBounds(Vec2 elementSize) const noexcept override;
    float SurfaceScale() const noexcept override;
    UiTextureSampling SurfaceSampling() const noexcept override;
    float SurfaceBlurSigma() const noexcept override;

private:
    // 마스크를 다시 그릴지 가르는 값이다(이 값과 로컬 기록이 같으면 다시 그리지 않는다).
    struct CaptureKey {
        Box2<float> bounds{};
        float scale = 0.0f;
        float sigma = 0.0f;
        LinearColor foreground{1, 1, 1, 1};
        bool disabled = false;

        bool operator==(const CaptureKey&) const noexcept = default;
    };

    CaptureKey CurrentKey() const noexcept;
    // 자식 기록을 갱신하고, 바뀌었으면 표면 좌표로 바꾼 기록을 pending_에 만든다. output이 있으면
    // (RecordContent) 그 목록의 벡터 brush resolver·프레임 시각을 자식 기록에 넘긴다. 테마는
    // 마지막 OnPaint가 본 것이다.
    Result<void> PrepareCapture(const PaintList* output) const noexcept;
    // pending_이 마지막 캡처(captured_)와 같은지다.
    bool PendingMatchesCaptured() const noexcept;
    void ResetCapture() noexcept;

    BoxShadow shadow_{};
    Vec4 cornerRadius_{};
    ShadowShape shape_ = ShadowShape::Box;
    SlotHandle surface_{};
    // 자식 전용 기록과 표면 좌표 기록(준비한 것·마지막으로 캡처한 것)이다.
    mutable CacheRoot contentCache_;
    mutable PaintList pending_;
    mutable PaintList captured_;
    mutable uint64 pendingRevision_ = 0;
    mutable bool pendingValid_ = false;
    mutable CaptureKey pendingKey_{};
    mutable CaptureKey capturedKey_{};
    mutable bool capturedValid_ = false;
    // 마지막 OnPaint가 본 물려받은 전경색·비활성이다(마스크 기록이 창과 같은 알파가 되게).
    mutable LinearColor paintForeground_{1, 1, 1, 1};
    mutable bool paintDisabled_ = false;
    // 마지막 OnPaint가 본 테마와, 자식 기록에 넘긴 테마·resolver다(바뀔 때만 넘긴다 — 넘기면 자식
    // 기록을 모두 다시 만든다).
    mutable const ThemeColors* paintTheme_ = nullptr;
    mutable uint64 paintThemeRevision_ = 0;
    mutable const ThemeColors* recordTheme_ = nullptr;
    mutable uint64 recordThemeRevision_ = 0;
    mutable VectorImageResolver* recordVectorImages_ = nullptr;
    // 회전 + 자르는 자식 Warning을 한 번만 남긴다.
    mutable bool unsupportedWarned_ = false;
};

} // namespace rocks::ui
