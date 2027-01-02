#pragma once

#include <Core/Delegate.h>
#include <UiCore/Element.h>
#include <ToolElements/Drawers/DrawerStyle.h>

namespace rocks::ui {

class DrawerResizeBand;
class Frame;
class UiTimer;

// 서랍 몸체 덮개다(Docs/Design/RocksStrata 20.10절 STD158·44.4.4절 — UE SDrawerOverlay·
// STabDrawer). 독 영역 같은 영역 전체를 덮는 층에 들어가고, 내용을 담은 몸체 Frame(둥근 Panel
// 바탕·그림자)을 그 영역의 style.edge 쪽(아래·왼쪽·오른쪽)에 둔다. 자신은 입력을 받지
// 않아(SelfHitTestInvisible) 몸체 밖 누름은 아래 부품이 받는다.
//
// - 길이(extent — 아래 서랍은 높이, 옆 서랍은 폭): 덮개 길이 × 목표 비율(minExtent 이상,
//   maxFraction 이하, 맞은편 여백 안). 몸체 바깥 가장자리 띠(resizeHandle)를 끌어 바꾸고, 끌기가
//   끝나면 SetOnExtentChanged로 비율을 알린다.
// - 미끄럼: 몸체는 늘 목표 길이로 배치하고 (목표 − 지금 길이)만큼 가장자리 밖으로 민다. 덮개 끝
//   밖은 잘린다(clip은 몸체 사각형 — 가장자리 쪽을 뺀 세 쪽을 그림자 여백만큼 넓힌다). Open·
//   Dismiss가 seconds초 QuadOut으로 움직인다(Application 프레임 타이머 — 주입 시계로 결정적, 트리
//   밖이면 끝값).
// - Esc(내용이 처리하지 않은 것)는 SetOnDismissRequested를 부른다(닫을지는 소유자가 정한다).
//
// 사용 예(DrawerBar가 만든다):
//   auto overlay = SharedPtr<DrawerOverlay>::TryMake(allocator, allocator, style);
//   (void)overlay.Value()->Initialize(content);
//   (void)host->TryAddSlot(overlay.Value(), layer);
//   overlay.Value()->Open();
//
// 수명: UI 스레드 전용이다. 콜백은 이 요소가 사는 동안만 부른다.
class ROCKS_TOOLELEMENTS_API DrawerOverlay final : public Element {
    ROCKS_UI_ELEMENT(DrawerOverlay, Element)

public:
    DrawerOverlay(Allocator& allocator, const DrawerStyle& style) noexcept;
    ~DrawerOverlay() noexcept override;

    // content를 몸체에 담는다. 한 번만 부른다(두 번째 AlreadyExists). 빈 content는
    // InvalidArgument, 그 밖은 몸체 만들기의 오류다.
    Result<void> Initialize(const SharedPtr<Element>& content) noexcept;
    // 몸체에서 내용을 뗀다(내용을 다른 부모로 옮기기 전에). 그 뒤 이 덮개는 다시 쓰지 않는다.
    void ReleaseContent() noexcept;

    // 목표 길이 비율이다(덮개 길이에 대한 몫 — 0..maxFraction으로 자른다, 비유한은 무시하고
    // Warning).
    void SetTargetFraction(float fraction) noexcept;
    float TargetFraction() const noexcept;
    // 지금 덮개 크기로 푼 목표 길이와 지금 길이다(배치 전이면 0 — 시험·판정).
    float TargetExtent() const noexcept;
    float CurrentExtent() const noexcept;
    // 열린 정도다(0 닫힘 .. 1 열림, easing 적용 값).
    float Openness() const noexcept;

    // 열린 쪽으로 움직인다(닫는 중이면 그 자리에서 되돌린다).
    void Open() noexcept;
    // 닫힌 쪽으로 움직인다. 닫힘에 닿으면 SetOnDismissed를 부른다(애니메이션 없이 닿아도).
    void Dismiss() noexcept;
    // 애니메이션 없이 닫힘 자리로 간다(SetOnDismissed를 부르지 않는다 — 떼는 쪽이 부른다, UE
    // CloseDrawerImmediately).
    void SnapClosed() noexcept;
    // 진행 중인 애니메이션을 끝값으로 바로 끝낸다(닫는 중이면 SetOnDismissed를 부른다 — self-test가
    // 시간을 기다리지 않고 끝 모습을 본다). 애니메이션 중이 아니면 아무것도 하지 않는다.
    void FinishAnimation() noexcept;
    bool IsAnimating() const noexcept;
    // Dismiss를 받아 닫히는 중이거나 닫혔는지다.
    bool IsDismissing() const noexcept;
    bool IsResizing() const noexcept;
    // 크기 조절 띠다(Initialize 전 null — 시험).
    DrawerResizeBand* ResizeBand() const noexcept;

    // 몸체 Frame이다(Initialize 전 null — 바깥 누름 판정·시험).
    Frame* Body() const noexcept;
    // 지금 몸체 사각형의 창 좌표 geometry다(미끄러진 자리 — 시험).
    Geometry BodyGeometry() const noexcept;

    void SetOnDismissed(Delegate<void()>&& callback) noexcept;
    // 닫았으면 참을 돌려준다. 거짓이면(고정한 서랍) Esc를 바깥 요소로 넘긴다.
    void SetOnDismissRequested(Delegate<bool()>&& callback) noexcept;
    void SetOnExtentChanged(Delegate<void(float)>&& callback) noexcept;

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Geometry ClipGeometry() const noexcept override;
    PointerReply OnPreviewPointerDown(const PointerEvent& event) noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    void OnPointerCaptureLost(PointerSource source, uint32 userId,
                              uint32 pointerId) noexcept override;
    input::MouseCursor QueryMouseCursor(Vec2 position) const noexcept override;
    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override;
    bool SupportsKeyboardFocus() const noexcept override;
    Result<void> OnPaintOverlay(PaintList& list, int32 layer) const noexcept override;

private:
    // 길이를 재는 축이 가로인지다(옆 서랍).
    bool IsHorizontal() const noexcept;
    // value의 길이 축 성분이다.
    float Along(Vec2 value) const noexcept;
    // 덮개 길이로 푼 목표 길이다.
    float ResolveTargetExtent(float hostExtent) const noexcept;
    // 크기 조절 띠다(몸체 로컬 — 몸체의 바로 바깥).
    Box2<float> HandleRect() const noexcept;
    // 끌기 상태와 띠의 강조를 함께 바꾼다.
    void SetResizing(bool resizing) noexcept;
    // 몸체 사각형의 왼쪽 위(덮개 로컬 — 미끄럼 전)와 크기다.
    Vec2 BodyOrigin() const noexcept;
    Vec2 BodySize() const noexcept;
    bool IsOnHandle(Vec2 local) const noexcept;
    // 진행 방향으로 타이머를 건다(트리 밖이면 끝값으로 바로 간다).
    void Animate() noexcept;
    void Step(double delta) noexcept;
    void ApplyProgress(float progress) noexcept;
    // 끝값에 닿았다 — 타이머를 놓고 닫힘이면 알린다.
    void Arrive() noexcept;

    Allocator& allocator_;
    DrawerStyle style_;
    SharedPtr<Frame> body_;
    SharedPtr<DrawerResizeBand> band_;
    SharedPtr<UiTimer> timer_;
    Delegate<void()> onDismissed_;
    Delegate<bool()> onDismissRequested_;
    Delegate<void(float)> onExtentChanged_;
    float fraction_ = DrawerInitialFraction;
    // 선형 진행(0..1)이다. 열린 정도는 그 QuadOut 값이다(닫기는 같은 곡선을 거꾸로 — UE
    // FCurveSequence::Reverse).
    float progress_ = 0;
    // 끌기 시작 때의 포인터 자리(덮개 로컬, 길이 축)와 목표 길이다.
    float grabPosition_ = 0;
    float grabExtent_ = 0;
    PointerSource resizeSource_ = PointerSource::Mouse;
    uint32 resizeUser_ = 0;
    uint32 resizePointer_ = 0;
    bool resizing_ = false;
    bool dismissing_ = false;
};

} // namespace rocks::ui
