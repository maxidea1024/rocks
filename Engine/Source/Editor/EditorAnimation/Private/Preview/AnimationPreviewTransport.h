#pragma once

#include "AnimationPreviewKind.h"
#include "AnimationPreviewSpeed.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class ComboButton;
class CommandList;
class HorizontalStack;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationPreviewControl;

// 재생 줄의 재료다.
struct AnimationPreviewTransportArgs {
    SharedPtr<ui::TextShaper> shaper{};
    // MapAnimationPreviewCommands를 한 목록과 그 영역이다. 목록은 줄이 함께 쥔다. 목록이 빌린 명령
    // 셋은 Release까지 산다.
    SharedPtr<ui::CommandList> commands{};
    uint64 domain = 0;
    AnimationPreviewKind kind = AnimationPreviewKind::Live;
    WeakPtr<AnimationPreviewControl> control{};
};

// 재생 줄이다(Docs/Design/AnimationGraph 23.6절, AnimationBlend 10.11.2절 — UE
// SAnimationScrubPanel): 가운데에 단추, 오른쪽에 지금 빠르기가 적힌 Playback 콤보. Live의 단추는
// 다시 시작, 재생과 일시정지, 한 프레임이다. Timeline의 단추는 처음, 뒤로 한 프레임, 역재생, 재생,
// 앞으로 한 프레임, 끝, 반복이다.
//
// 사용 예(창의 Viewport 탭):
//   auto transport = UniquePtr<AnimationPreviewTransport>::TryMake(allocator, allocator);
//   (void)transport.Value()->Build({.shaper = shaper, .commands = commands_, .domain = domain,
//                                   .control = control});
//   (void)stack->TryAddSlot(transport.Value()->Element(), ui::Auto);
//   transport.Value()->Update();    // 프레임마다
//   transport.Value()->Release();   // 미리 보기를 놓기 전
//
// 수명: 요소는 이 객체보다 오래 살 수 있다. Release 뒤에는 콤보가 열리지 않는다. UI 스레드
// 전용이다.
class AnimationPreviewTransport final {
public:
    explicit AnimationPreviewTransport(Allocator& allocator) noexcept;
    ~AnimationPreviewTransport() noexcept;

    AnimationPreviewTransport(const AnimationPreviewTransport&) = delete;
    AnimationPreviewTransport& operator=(const AnimationPreviewTransport&) = delete;

    // 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists, 요소 만들기의 오류.
    Result<void> Build(AnimationPreviewTransportArgs&& args) noexcept;

    // 콤보의 글을 지금 빠르기로 맞춘다.
    void Update() noexcept;

    // 열린 메뉴를 닫고 재료를 놓는다. 여러 번 불러도 된다.
    void Release() noexcept;

    SharedPtr<ui::Element> Element() const noexcept;

    // 빠르기 콤보다(시험).
    ui::ComboButton* SpeedCombo() const noexcept {
        return speed_.Get();
    }

private:
    Result<void> BuildSpeed() noexcept;
    Result<SharedPtr<ui::Element>> MakeButtons() noexcept;
    Result<SharedPtr<ui::Element>> MakeSpeedMenu() noexcept;

    Allocator& allocator_;
    AnimationPreviewTransportArgs args_{};
    SharedPtr<ui::HorizontalStack> row_;
    SharedPtr<ui::ComboButton> speed_;
    SharedPtr<ui::TextLabel> speedText_;
    // 콤보에 보이는 빠르기다. 값이 같아도 고른 것에 따라 자릿수가 다르다(x0.25와 Custom의 x0.3).
    double shownSpeed_ = 0.0;
    AnimationPreviewSpeedChoice shownChoice_ = AnimationPreviewSpeedChoice::Count;
};

} // namespace rocks::editor
