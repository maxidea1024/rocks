#pragma once

#include <Core/Delegate.h>
#include <Core/Math/IntVector.h>
#include <Core/Optional.h>
#include <UiFramework/Controls/Button.h>

namespace rocks::ui {

class Image;
class TextLabel;
class TextShaper;
class UiTimer;

// 스포이드 버튼 배치·모양 값이다(Docs/Design/UiToolkit 25.8절 — UE SEyeDropperButton: 여백
// (2, 2.5), 아이콘 20, 켜진 동안 아이콘 색 (0.3, 0.3, 0.3)).
inline constexpr Vec4 EyeDropperPadding{2.0f, 2.5f, 2.0f, 2.5f};
inline constexpr Vec2 EyeDropperIconSize{20.0f, 20.0f};
inline constexpr LinearColor EyeDropperActiveTint{0.3f, 0.3f, 0.3f, 1.0f};

// 화면 어디서나 화소 색을 집는 스포이드 버튼이다(Docs/Design/UiToolkit 25.8절 — UE
// SEyeDropperButton). 누르고 놓으면 켜지고 포인터를 capture하고 키보드 초점을 잡는다. 켜진 동안
// 프레임마다(Application::StartFrameTimer — UE OnPreTick) 화면 색 서비스로 OS 커서 아래 색을 읽어,
// 커서가 버튼을 한 번 벗어난 뒤 움직였으면 값 콜백(선형 RGB)으로 알린다. 버튼 위로 돌아오면 멈추고
// 다시 나가면 이어 간다. 그동안 커서는 MouseCursor::EyeDropper이고 버튼은 아이콘을 어둡게 하고
// "Esc"를 보인다.
//
// 끝: 다음 놓음 = 확정, Esc = 취소, 버튼 밖에서 capture를 잃으면 확정, 버튼 위에서 잃으면 취소(UE는
// 아무것도 하지 않는다 — Rocks 결정). 끝 콜백 인자는 취소 여부다. 키보드(Enter·Space)로는 켜지지
// 않는다(UE와 같다 — capture할 포인터가 없다). 화면 색 서비스가 없으면 비활성이고 툴팁이 까닭을
// 말한다. 읽기 실패 프레임은 색을 바꾸지 않는다(실패 종류가 바뀔 때 디버그 로그).
//
// 사용 예(선택기 안):
//   auto dropper = SharedPtr<EyeDropperButton>::TryMake(allocator, allocator, shaper);
//   (void)dropper.Value()->Initialize(13);
//   dropper.Value()->SetOnValueChanged(Delegate<void(LinearColor)>::CreateLambda(...));
//   dropper.Value()->SetOnComplete(Delegate<void(bool)>::CreateLambda(
//       [](bool cancelled) noexcept { ... }));
class ROCKS_UIFRAMEWORK_API EyeDropperButton final : public Button {
    ROCKS_UI_ELEMENT(EyeDropperButton, Button)

public:
    EyeDropperButton(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept;
    ~EyeDropperButton() noexcept override;

    // 아이콘·"Esc" 글자를 만든다. 한 번만 부른다(AlreadyExists). 글꼴 크기가 양의 유한수가 아니면
    // InvalidArgument, 만들기 실패는 그 오류다.
    Result<void> Initialize(float fontSize) noexcept;
    void SetOnValueChanged(Delegate<void(LinearColor)>&& callback) noexcept;
    void SetOnBegin(Delegate<void()>&& callback) noexcept;
    void SetOnComplete(Delegate<void(bool)>&& callback) noexcept;
    bool IsActive() const noexcept;
    // 켜져 있으면 취소로 끝낸다(선택기가 닫힐 때). 꺼져 있으면 아무것도 하지 않는다.
    void Cancel() noexcept;
    // 프레임 한 번의 읽기다(프레임 타이머가 부른다 — 시험은 프레임을 돌려 부른다).
    void SampleFrame() noexcept;

    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override;
    void OnPointerCaptureLost(PointerSource source, uint32 userId,
                              uint32 pointerId) noexcept override;
    input::MouseCursor QueryMouseCursor(Vec2 position) const noexcept override;

protected:
    void OnActivated() noexcept override;

private:
    void ApplyStyles(const UiHostServices& host) noexcept override;
    Result<SharedPtr<Element>> MakeToolTip() noexcept;
    bool HasService() const noexcept;
    void Start() noexcept;
    void Finish(bool cancelled) noexcept;
    void RefreshVisuals() noexcept;
    bool Sampling() const noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    float fontSize_ = 0;
    bool initialized_ = false;
    SharedPtr<Image> icon_;
    SharedPtr<TextLabel> escape_;
    Delegate<void(LinearColor)> valueChanged_;
    Delegate<void()> begin_;
    Delegate<void(bool)> complete_;
    SharedPtr<UiTimer> frameTimer_;
    // 켜짐·버튼을 벗어난 적 있음·다시 들어옴이다(UE bWasClickActivated·bWasLeft·bWasReEntered).
    bool active_ = false;
    bool left_ = false;
    bool reentered_ = false;
    // 포인터 놓음을 처리하는 중이다(그 놓음의 활성화만 켠다 — 키보드 활성화는 켜지 않는다).
    bool pointerUp_ = false;
    bool startedOnUp_ = false;
    PointerSource captureSource_ = PointerSource::Mouse;
    uint32 captureUser_ = 0;
    uint32 capturePointer_ = 0;
    Optional<IntVec2> lastCursor_{};
    ErrorCode lastFailure_ = ErrorCode::None;
};

} // namespace rocks::ui
