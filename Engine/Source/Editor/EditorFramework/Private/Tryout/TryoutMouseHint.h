#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorBackend/Tryout/TryoutPlaySettings.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/ElementAnimation.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

class CommandList;
class Frame;
class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

struct TryoutMouseHintArgs {
    // null이면 안내 글을 두지 않는다(Show Mouse Control Label이 꺼짐, 시험).
    SharedPtr<ui::TextShaper> shaper{};
    // Mouse Control 명령의 지금 단축키를 읽는 목록이다(Strata.PlayWorld). 없으면 기본 단축키다.
    SharedPtr<const ui::CommandList> commands{};
    TryoutMouseHintPosition position = TryoutMouseHintPosition::TopLeft;
};

// 게임 화면 위의 마우스 안내 글이다(Docs/Design/RocksStrata 53.5b절 — UE SLevelViewport
// ShowMouseCaptureLabel). 게임이 마우스를 잡고 있지 않으면 누르라고, 잡고 있으면 어떤 키로
// 돌려받는지 알린다. 시작 테두리와 함께 나타나 5초에 걸쳐 사라지고, 게임이 마우스를 놓으면 다시
// 보인다. 플레이어가 커서를 보이는 동안에는 숨는다. 포인터는 게임 화면으로 지나간다.
//
// 사용 예(TryoutGameScreen):
//   (void)hint->Initialize(args);
//   (void)overlay->TryAddChild(hint);     // 게임 화면 위
//   hint->Start();
//   hint->Sync(playerCursorHidden, input.IsMouseCaptured());   // 셸 프레임마다
//
// 수명: allocator는 요소보다 오래 산다. UI 스레드 전용이다.
class TryoutMouseHint final : public ui::Element {
    ROCKS_UI_ELEMENT(TryoutMouseHint, Element)

public:
    explicit TryoutMouseHint(Allocator& allocator) noexcept;

    // 상자, 커서 아이콘, 글을 만든다. 한 번만 부른다. 오류: shaper 없음 InvalidArgument, 두 번째
    // AlreadyExists, 할당과 셰이핑의 오류.
    Result<void> Initialize(const TryoutMouseHintArgs& args) noexcept;

    // 나타났다 사라지는 순서를 처음부터 시작한다. 화면 트리에 붙은 뒤의 첫 Sync가 실제로 튼다.
    void Start() noexcept {
        startPending_ = true;
    }

    // 플레이어가 커서를 숨겼는지와 게임이 마우스를 잡았는지를 맞춘다.
    void Sync(bool playerCursorHidden, bool mouseCaptured) noexcept;

    // 지금 진하기다(0이면 보이지 않는다).
    float Alpha() const noexcept {
        return alpha_;
    }

    // 상자와 글이다(시험 — Initialize 전이면 null).
    const ui::Frame* Box() const noexcept {
        return box_.Get();
    }

    const ui::TextLabel* Label() const noexcept {
        return label_.Get();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    void Step(float ratio) noexcept;
    void Play(double seconds, bool fadingIn) noexcept;
    void SetAlpha(float alpha) noexcept;
    // 지금 상태의 글이다.
    Text HintText() const noexcept;
    void UpdateText() noexcept;
    void UpdateVisibility() noexcept;

    Allocator& allocator_;
    TryoutMouseHintArgs args_;
    SharedPtr<ui::Frame> box_;
    SharedPtr<ui::TextLabel> label_;
    ui::ElementAnimation fade_;
    float alpha_ = 0.0f;
    bool startPending_ = false;
    bool fadingIn_ = false;
    bool playerCursorHidden_ = false;
    bool captured_ = false;
    bool reported_ = false;
};

} // namespace rocks::editor
