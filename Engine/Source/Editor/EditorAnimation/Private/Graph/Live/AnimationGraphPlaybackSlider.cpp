#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphPlaybackSlider.h"

#include "../../EditorAnimationLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Localization/CultureRules.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Controls/Slider.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

#include <Base/InitializerList.h>

namespace rocks::editor {

namespace animation_graph_playback_slider {

constexpr TextLiteral NameText =
    Loc("AnimationGraphEditor.Live.PlaybackPosition", "Playback Position",
        {.note = "The slider in an animation graph node that shows and changes the current time of "
                 "the playing clip."});
constexpr TextLiteral PositionText =
    Loc("AnimationGraphEditor.Live.PlaybackToolTip", "Frame {Frame} ({Seconds}s)",
        {.note = "The current frame and the current time in seconds of a playing clip."});
constexpr TextLiteral PausedPositionText =
    Loc("AnimationGraphEditor.Live.PlaybackPausedToolTip",
        "Frame {Frame} ({Seconds}s)\nThe game is paused. The change applies when it resumes.",
        {.note = "The current frame and the current time in seconds of a clip in a paused game."});
constexpr TextLiteral CompositionText = Loc(
    "AnimationGraphEditor.Live.PlaybackFollowsComposition", "A composition leads this sync group",
    {.note = "Says why the playback position of a clip cannot be changed."});

// 막대 양옆의 여백이다(그래프 단위).
constexpr float SidePadding = 4.0f;
constexpr uint8 SecondDigits = 2;
// 프레임 수를 모르는 클립에서 키 하나가 옮기는 비율이다.
constexpr float DefaultStep = 0.01f;

float Ratio(const AnimationGraphPlaybackSlider::Playback& playback) noexcept {
    return playback.length > 0.0
               ? static_cast<float>(math::Clamp(playback.position / playback.length, 0.0, 1.0))
               : 0.0f;
}

} // namespace animation_graph_playback_slider

AnimationGraphPlaybackSlider::AnimationGraphPlaybackSlider(
    Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept
    : ui::Frame(allocator), allocator_(allocator), shaper_(Move(shaper)) {
}

AnimationGraphPlaybackSlider::~AnimationGraphPlaybackSlider() noexcept {
    // 끄는 동안 노드가 사라지면 막대는 포인터를 놓을 때까지 남는다.
    if (bar_) {
        bar_->SetOnChanged({});
        bar_->SetOnCaptureBegin({});
        bar_->SetOnCaptureEnd({});
    }
}

Result<void> AnimationGraphPlaybackSlider::Initialize(MoveHandler&& move) noexcept {
    using namespace animation_graph_playback_slider;
    if (bar_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || !move.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto bar = SharedPtr<ui::Slider>::TryMake(allocator_, allocator_);
    if (!bar) {
        return Result<void>::Failure(bar.Error());
    }

    Result<void> made = SetStyleBrush(ui::StyleBrush::None());
    if (made) {
        made = SetPadding(Vec4{SidePadding, 0.0f, SidePadding, 0.0f});
    }

    if (made) {
        made = bar.Value()->SetAccessibility(NameText, {}, ui::AccessibleBehavior::Custom,
                                             ui::AccessibleBehavior::Auto, false);
    }

    if (made) {
        made = TryAddChild(bar.Value());
    }

    if (!made) {
        return made;
    }

    move_ = Move(move);
    bar_ = bar.Value();
    bar_->SetLocked(true);
    bar_->SetOnChanged(
        Delegate<void(float)>::CreateRaw(this, &AnimationGraphPlaybackSlider::OnMoved));
    bar_->SetOnCaptureBegin(Delegate<void()>::CreateLambda([this]() noexcept {
        isDragging_ = true;
        dragged_.Reset();
    }));
    bar_->SetOnCaptureEnd(
        Delegate<void()>::CreateRaw(this, &AnimationGraphPlaybackSlider::OnDragEnded));
    return Result<void>::Success();
}

bool AnimationGraphPlaybackSlider::CanMove() const noexcept {
    return playback_ && playback_->length > 0.0 && !playback_->followsComposition;
}

bool AnimationGraphPlaybackSlider::IsHeld() const noexcept {
    return isDragging_ && dragged_ && CanMove() && playback_->isPaused;
}

void AnimationGraphPlaybackSlider::OnDragEnded() noexcept {
    const bool wasHeld = IsHeld();
    isDragging_ = false;
    dragged_.Reset();
    if (wasHeld) {
        movedAfter_.Reset();
        (void)bar_->SetValue(shownRatio_);
        ShowToolTip();
    }
}

void AnimationGraphPlaybackSlider::Show(const Optional<Playback>& playback, uint64 take) noexcept {
    using namespace animation_graph_playback_slider;
    if (!bar_) {
        return;
    }

    playback_ = playback;
    const bool canMove = CanMove();
    if (!canMove || (movedAfter_ && take > *movedAfter_)) {
        movedAfter_.Reset();
    }

    shownRatio_ = playback_ ? Ratio(*playback_) : 0.0f;
    if (!movedAfter_ && !IsHeld()) {
        (void)bar_->SetValue(shownRatio_);
    }

    if (canMove) {
        const double frames = playback_->length * playback_->frameRate;
        (void)bar_->SetStep(frames > 0.0 ? static_cast<float>(math::Min(1.0 / frames, 1.0))
                                         : DefaultStep);
    }

    bar_->SetLocked(!canMove);
    ShowToolTip();
}

void AnimationGraphPlaybackSlider::OnMoved(float ratio) noexcept {
    // 막대는 놓을 때도 포인터의 자리를 낸다. 누른 채 두었다 놓는 동안 나아간 재생을 되돌리지
    // 않는다.
    if (isDragging_ && dragged_ == Optional<float>(ratio)) {
        if (!movedAfter_ && !IsHeld()) {
            (void)bar_->SetValue(shownRatio_);
        }

        return;
    }

    if (isDragging_) {
        dragged_ = ratio;
    }

    const Optional<uint64> moved = CanMove() ? move_.Execute(ratio) : Optional<uint64>();
    if (moved) {
        movedAfter_ = moved;
    } else if (!movedAfter_) {
        (void)bar_->SetValue(shownRatio_);
    }

    ShowToolTip();
}

AnimationGraphPlaybackSlider::ToolTipKind
AnimationGraphPlaybackSlider::WantedToolTip() const noexcept {
    if (!playback_ || !(playback_->length > 0.0)) {
        return ToolTipKind::None;
    }

    if (playback_->followsComposition) {
        return ToolTipKind::FollowsComposition;
    }

    return playback_->isPaused ? ToolTipKind::PausedPosition : ToolTipKind::Position;
}

Text AnimationGraphPlaybackSlider::ToolTipText() const noexcept {
    using namespace animation_graph_playback_slider;
    const ToolTipKind kind = WantedToolTip();
    switch (kind) {
    case ToolTipKind::None:
        return {};
    case ToolTipKind::FollowsComposition:
        return Text(CompositionText);
    case ToolTipKind::Position:
    case ToolTipKind::PausedPosition:
        break;
    }

    const double seconds = static_cast<double>(bar_->GetValue()) * playback_->length;
    TextNumber number = TextNumber::Real(seconds);
    number.minFractionDigits = SecondDigits;
    number.maxFractionDigits = SecondDigits;
    String shown(allocator_);
    CultureRules::Root().FormatNumber(number, true, shown);
    return Text::Format(kind == ToolTipKind::PausedPosition ? PausedPositionText : PositionText,
                        {{"Frame", math::RoundToInt64(seconds * playback_->frameRate)},
                         {"Seconds", Text::FromValue(shown.View())}});
}

void AnimationGraphPlaybackSlider::ShowToolTip() noexcept {
    // 프레임마다 불린다. 글은 떠 있는 툴팁에서 바뀔 때만 만든다.
    const ToolTipKind kind = WantedToolTip();
    Result<void> shown = Result<void>::Success();
    if (kind != toolTipKind_) {
        // factory가 바뀌면 떠 있는 툴팁이 닫힌다. 글만 바뀔 때는 두고 고친다.
        toolTipLabel_ = {};
        toolTipKind_ = kind;
        shown =
            kind == ToolTipKind::None
                ? SetToolTipFactory({})
                : SetToolTipFactory(ToolTipFactory::CreateRaw(
                                        this, &AnimationGraphPlaybackSlider::MakePlaybackToolTip),
                                    ToolTipText());
    } else if (const SharedPtr<ui::TextLabel> label = toolTipLabel_.Lock();
               label && !(toolTipPlayback_ == playback_ && toolTipValue_ == bar_->GetValue())) {
        const Text text = ToolTipText();
        shown =
            ui::BindPlainLabel(*label, shaper_, ui::BlankIfEmpty(text), ui::ToolTipTextSize(*this));
        toolTipPlayback_ = playback_;
        toolTipValue_ = bar_->GetValue();
    }

    if (!shown) {
        Log::Warning(LogEditorAnimation,
                     "The tooltip of a playback position could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
        // 프레임마다 같은 경고를 되풀이하지 않는다. 다음 툴팁은 새로 만든다.
        toolTipLabel_ = {};
    }
}

Result<SharedPtr<ui::Element>> AnimationGraphPlaybackSlider::MakePlaybackToolTip() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    const Text text = ToolTipText();
    auto label =
        ui::MakePlainLabel(allocator_, shaper_, ui::BlankIfEmpty(text), ui::ToolTipTextSize(*this));
    auto tip = SharedPtr<ui::ToolTip>::TryMake(allocator_, allocator_);
    if (!label || !tip) {
        return Made::Failure(!label ? label.Error() : tip.Error());
    }

    if (auto made = tip.Value()->Construct({.text = label.Value()}); !made) {
        return Made::Failure(made.Error());
    }

    toolTipLabel_ = WeakPtr<ui::TextLabel>(label.Value());
    toolTipPlayback_ = playback_;
    toolTipValue_ = bar_->GetValue();
    return Made::Success(SharedPtr<ui::Element>(Move(tip.Value())));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
