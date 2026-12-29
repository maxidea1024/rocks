#pragma once

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks::ui {

class Slider;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 클립을 재생하는 노드 안의 재생 위치 막대다(Docs/Design/AnimationGraph 26.4절). 끌거나 왼쪽·오른쪽
// 키를 누르면 처리기가 도는 클립을 옮긴다. 손잡이는 옮긴 뒤에 모은 자료가 올 때까지 그 자리에
// 있다. UI 스레드 전용이다.
//
// 사용 예:
//   (void)slider->Initialize(MoveHandler::CreateLambda([...](float ratio) noexcept { ... }));
//   slider->Show(playback, live.ShownTake());   // 자료가 바뀔 때마다
class AnimationGraphPlaybackSlider final : public ui::Frame {
    ROCKS_UI_ELEMENT(AnimationGraphPlaybackSlider, ui::Frame)

public:
    // 재생하는 클립이다. 시간은 초다.
    struct Playback {
        double position = 0.0;
        double length = 0.0;
        // 클립의 1초에 든 프레임 수다.
        double frameRate = 0.0;
        // 컴포지션이 이끄는 동기 그룹이라 옮길 수 없다.
        bool followsComposition = false;
        // 캐릭터의 게임이 멈춰 있어, 옮긴 것이 다시 돌 때 바뀐다. 끄는 동안 막대는 포인터의 자리에
        // 있고 놓으면 지금 위치로 돌아간다.
        bool isPaused = false;

        friend bool operator==(const Playback&, const Playback&) noexcept = default;
    };

    // 길이의 ratio(0–1)로 옮긴다. 옮겼으면 옮기기 전의 것일 수 있는 자료의 수를 돌려준다. 그 뒤에
    // 모은 자료부터 옮긴 자리다. 비면 옮기지 못한 것이다. 처리기 안에서 Show를 부르지 않는다.
    using MoveHandler = Delegate<Optional<uint64>(float ratio)>;

    // allocator는 이 요소보다 오래 산다.
    AnimationGraphPlaybackSlider(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~AnimationGraphPlaybackSlider() noexcept override;

    // 한 번만 부른다. 오류: 처리기나 shaper가 없음 InvalidArgument, 두 번 AlreadyExists, 할당
    // 실패.
    Result<void> Initialize(MoveHandler&& move) noexcept;

    // 지금 재생이다. 비면 돌지 않는 노드라 꺼진 채 처음에 있다. take는 자료를 몇째로 모았는지다.
    void Show(const Optional<Playback>& playback, uint64 take) noexcept;

    // 안의 막대다(시험·진단). Initialize 전에는 null이다.
    ui::Slider* Bar() const noexcept {
        return bar_.Get();
    }

private:
    enum class ToolTipKind : uint8 {
        None,
        Position,
        // 꺼진 까닭이다.
        FollowsComposition,
        // 위치와, 옮긴 것이 아직 바뀌지 않는다는 말이다.
        PausedPosition,
    };

    void OnMoved(float ratio) noexcept;
    void OnDragEnded() noexcept;
    // 멈춘 게임의 클립을 끄는 중이라 막대를 포인터의 자리에 두는지다.
    bool IsHeld() const noexcept;
    bool CanMove() const noexcept;
    ToolTipKind WantedToolTip() const noexcept;
    void ShowToolTip() noexcept;
    Text ToolTipText() const noexcept;
    Result<SharedPtr<ui::Element>> MakePlaybackToolTip() noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::Slider> bar_;
    MoveHandler move_;
    Optional<Playback> playback_;
    // 옮기기 전의 자료를 넘기려고 둔다. 이 수보다 뒤에 모은 자료부터 따른다.
    Optional<uint64> movedAfter_;
    // 누르고 있는 동안 막대가 마지막으로 낸 비율이다.
    Optional<float> dragged_;
    bool isDragging_ = false;
    // 마지막으로 보인 자료의 비율이다. 옮기지 못했으면 이리로 돌아간다.
    float shownRatio_ = 0.0f;
    ToolTipKind toolTipKind_ = ToolTipKind::None;
    // 떠 있는 툴팁의 글이다. 프레임마다 고친다.
    WeakPtr<ui::TextLabel> toolTipLabel_;
    // 그 글을 만든 재생과 막대의 값이다. 같으면 글을 다시 만들지 않는다.
    Optional<Playback> toolTipPlayback_;
    float toolTipValue_ = 0.0f;
};

} // namespace rocks::editor
