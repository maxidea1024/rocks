#include "AnimationPreviewCommands.h"

#include "../EditorAnimationLog.h"
#include "AnimationPreview.h"
#include "AnimationPreviewControl.h"
#include "AnimationPreviewTimeline.h"

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

namespace animation_preview_commands {

using Command = AnimationPreviewCommand;
using ControlRef = WeakPtr<AnimationPreviewControl>;
using Direction = AnimationPreviewDirection;

constexpr TextLiteral PlayText = Loc("AnimationPreview.Commands.Play", "Play");
constexpr TextLiteral PlayReverseText = Loc("AnimationPreview.Commands.Reverse", "Reverse");
constexpr TextLiteral PauseText = Loc("AnimationPreview.Commands.Pause", "Pause");
constexpr TextLiteral SpeedToolTipText =
    Loc("AnimationPreview.Commands.SpeedToolTip", "Set the animation playback speed to {Speed}");
constexpr TextLiteral CustomSpeedToolTipText =
    Loc("AnimationPreview.Commands.CustomSpeedToolTip",
        "Set the animation playback speed to assigned custom speed");

struct CommandRow {
    Command command;
    TextLiteral label;
    TextLiteral toolTip;
    ui::CommandChords chords{};
};

constexpr CommandRow CommandRows[] = {
    {Command::PlayPause,
     Loc("AnimationPreview.Commands.PlayPause", "Play/Pause"),
     Loc("AnimationPreview.Commands.PlayPauseToolTip", "Play or pause the preview animation"),
     {.primary = {.key = input::Key::Space}, .secondary = {}}},
    {Command::StepForward, Loc("AnimationPreview.Commands.StepForward", "Step Forward"),
     Loc("AnimationPreview.Commands.StepForwardToolTip",
         "Pause the preview animation and advance it by one frame")},
    {Command::Restart, Loc("AnimationPreview.Commands.Restart", "Restart"),
     Loc("AnimationPreview.Commands.RestartToolTip",
         "Start the preview animation again from the beginning")},
    {Command::RootMotionIgnore, Loc("AnimationPreview.Commands.RootMotionIgnore", "Ignore"),
     Loc("AnimationPreview.Commands.RootMotionIgnoreToolTip",
         "Preview mesh will not consume root motion")},
    {Command::RootMotionLoop, Loc("AnimationPreview.Commands.RootMotionLoop", "Loop"),
     Loc("AnimationPreview.Commands.RootMotionLoopToolTip",
         "Preview mesh will consume root motion continually")},
    {Command::PostProcess, Loc("AnimationPreview.Commands.PostProcess", "Post Process Graph"),
     Loc("AnimationPreview.Commands.PostProcessToolTip",
         "Run the post-process graph of the preview mesh")},
    {Command::PlayForward, Loc("AnimationPreview.Commands.PlayForward", "Play Forward"),
     Loc("AnimationPreview.Commands.PlayForwardToolTip",
         "Play the preview animation forward, or pause it")},
    {Command::PlayReverse, Loc("AnimationPreview.Commands.PlayReverse", "Play Reverse"),
     Loc("AnimationPreview.Commands.PlayReverseToolTip",
         "Play the preview animation backward, or pause it")},
    {Command::StepBackward,
     Loc("AnimationPreview.Commands.StepBackward", "Step Backward"),
     Loc("AnimationPreview.Commands.StepBackwardToolTip",
         "Pause the preview animation and move it back by one frame"),
     {.primary = {.key = input::Key::Left}, .secondary = {}}},
    {Command::ToStart,
     Loc("AnimationPreview.Commands.ToStart", "To Start"),
     Loc("AnimationPreview.Commands.ToStartToolTip",
         "Pause the preview animation at its beginning"),
     {.primary = {.key = input::Key::Home}, .secondary = {}}},
    {Command::ToEnd,
     Loc("AnimationPreview.Commands.ToEnd", "To End"),
     Loc("AnimationPreview.Commands.ToEndToolTip", "Pause the preview animation at its end"),
     {.primary = {.key = input::Key::End}, .secondary = {}}},
    {Command::Loop, Loc("AnimationPreview.Commands.Loop", "Loop"),
     Loc("AnimationPreview.Commands.LoopToolTip",
         "Start the preview animation again when it reaches its end")},
    {Command::RootMotionLoopAndReset,
     Loc("AnimationPreview.Commands.RootMotionLoopAndReset", "Loop and Reset"),
     Loc("AnimationPreview.Commands.RootMotionLoopAndResetToolTip",
         "Preview mesh will consume root motion and return to the origin each time the animation "
         "loops")},
    {Command::Events, Loc("AnimationPreview.Commands.Events", "Events"),
     Loc("AnimationPreview.Commands.EventsToolTip",
         "Show the names of the events that fire while the preview plays")}};

// 자리가 있는 재생에서 앞으로 한 프레임의 키다. 뒤로 한 프레임(왼쪽 화살표)과 짝이다. 자리가 없는
// 창에서는 화살표를 다른 곳이 쓴다.
constexpr ui::CommandChords TimelineStepForwardChords{.primary = {.key = input::Key::Right},
                                                      .secondary = {}};

constexpr usize SpeedCount = static_cast<usize>(AnimationPreviewSpeedChoice::Count);

// 조작이 살아 있으면 body(조작)를 부른다.
template <class Body>
Delegate<void()> Do(const ControlRef& weak, Body body) noexcept {
    return Delegate<void()>::CreateLambda([weak, body]() noexcept {
        if (const SharedPtr<AnimationPreviewControl> control = weak.Lock()) {
            body(*control);
        }
    });
}

// 조작이 살아 있고 test(조작)가 참인지다.
template <class Test>
Delegate<bool()> Ask(const ControlRef& weak, Test test) noexcept {
    return Delegate<bool()>::CreateLambda([weak, test]() noexcept {
        const SharedPtr<AnimationPreviewControl> control = weak.Lock();
        return control && test(*control);
    });
}

// 조작에 시간줄이 있고 test(시간줄)가 참인지다.
template <class Test>
Delegate<bool()> AskTimeline(const ControlRef& weak, Test test) noexcept {
    return Ask(weak, [test](const AnimationPreviewControl& control) noexcept {
        const AnimationPreviewTimeline* const timeline = control.Timeline();
        return timeline != nullptr && test(*timeline);
    });
}

// 조작에 시간줄이 있으면 body(시간줄)를 부른다.
template <class Body>
Delegate<void()> DoTimeline(const ControlRef& weak, Body body) noexcept {
    return Do(weak, [body](AnimationPreviewControl& control) noexcept {
        if (AnimationPreviewTimeline* const timeline = control.Timeline()) {
            body(*timeline);
        }
    });
}

bool IsPlayingTo(const AnimationPreviewControl& control, Direction direction) noexcept {
    const AnimationPreviewTimeline* const timeline = control.Timeline();
    return timeline != nullptr && control.IsPlaying() && timeline->Direction() == direction;
}

Text WhyStill(const AnimationPreviewControl& control) noexcept {
    const AnimationPreviewTimeline* const timeline = control.Timeline();
    return timeline != nullptr ? timeline->WhyStill() : control.WhyStill();
}

// 재생 단추를 켤지다.
Delegate<bool()> AskPlay(const ControlRef& weak) noexcept {
    return Ask(weak, [](const AnimationPreviewControl& control) noexcept {
        return control.CanPlay() && WhyStill(control).IsEmpty();
    });
}

Delegate<Text()> DescribeStill(const ControlRef& weak) noexcept {
    return Delegate<Text()>::CreateLambda([weak]() noexcept {
        const SharedPtr<AnimationPreviewControl> control = weak.Lock();
        return control ? WhyStill(*control) : Text();
    });
}

ui::VectorImageKey PlayIcon(Direction direction) noexcept {
    return direction == Direction::Forward ? ui::icons::Play : AnimationPreviewPlayReverseIcon;
}

ui::CommandAction PlayToAction(const ControlRef& weak, Direction direction) noexcept {
    return {.execute = Do(weak,
                          [direction](AnimationPreviewControl& control) noexcept {
                              if (IsPlayingTo(control, direction)) {
                                  control.SetPlaying(false);
                              } else if (AnimationPreviewTimeline* const timeline =
                                             control.Timeline()) {
                                  timeline->Play(direction);
                              }
                          }),
            .canExecute = AskPlay(weak),
            .describe = DescribeStill(weak),
            .label = Delegate<Text()>::CreateLambda([weak, direction]() noexcept {
                const SharedPtr<AnimationPreviewControl> control = weak.Lock();
                if (control && IsPlayingTo(*control, direction)) {
                    return Text(PauseText);
                }

                return Text(direction == Direction::Forward ? PlayText : PlayReverseText);
            }),
            .icon = Delegate<ui::VectorImageKey()>::CreateLambda([weak, direction]() noexcept {
                const SharedPtr<AnimationPreviewControl> control = weak.Lock();
                return control && IsPlayingTo(*control, direction) ? ui::icons::Pause
                                                                   : PlayIcon(direction);
            })};
}

// 자리를 옮기는 동작이다.
template <class Body>
ui::CommandAction SeekAction(const ControlRef& weak, Body body) noexcept {
    return {.execute = DoTimeline(weak, body),
            .canExecute = AskTimeline(weak, [](const AnimationPreviewTimeline& timeline) noexcept {
                return timeline.CanSeek();
            })};
}

ui::CommandAction LoopAction(const ControlRef& weak) noexcept {
    return {.execute = DoTimeline(weak,
                                  [](AnimationPreviewTimeline& timeline) noexcept {
                                      timeline.SetLooping(!timeline.IsLooping());
                                  }),
            .canExecute = Ask(
                weak,
                [](const AnimationPreviewControl& control) noexcept { return control.CanPlay(); }),
            .isChecked = AskTimeline(weak, [](const AnimationPreviewTimeline& timeline) noexcept {
                return timeline.IsLooping();
            })};
}

ui::CommandAction PlayPauseAction(const ControlRef& weak) noexcept {
    return {.execute = Do(weak,
                          [](AnimationPreviewControl& control) noexcept {
                              control.SetPlaying(!control.IsPlaying());
                          }),
            .canExecute = AskPlay(weak),
            .describe = DescribeStill(weak),
            .label = Delegate<Text()>::CreateLambda([weak]() noexcept {
                const SharedPtr<AnimationPreviewControl> control = weak.Lock();
                return control && control->IsPlaying() ? Text(PauseText) : Text(PlayText);
            }),
            .icon = Delegate<ui::VectorImageKey()>::CreateLambda([weak]() noexcept {
                const SharedPtr<AnimationPreviewControl> control = weak.Lock();
                return control && control->IsPlaying() ? ui::icons::Pause : ui::icons::Play;
            })};
}

ui::CommandAction SpeedAction(const ControlRef& weak, AnimationPreviewSpeedChoice choice) noexcept {
    return {.execute = Do(weak,
                          [choice](AnimationPreviewControl& control) noexcept {
                              control.ChooseSpeed(choice);
                          }),
            .canExecute = Ask(
                weak,
                [](const AnimationPreviewControl& control) noexcept { return control.CanPlay(); }),
            .isChecked = Ask(weak, [choice](const AnimationPreviewControl& control) noexcept {
                return control.Speed().Choice() == choice;
            })};
}

ui::CommandAction RootMotionAction(const ControlRef& weak,
                                   AnimationPreviewRootMotion motion) noexcept {
    return {.execute = Do(weak,
                          [motion](AnimationPreviewControl& control) noexcept {
                              AnimationPreview* const preview = control.Preview();
                              if (preview == nullptr) {
                                  return;
                              }

                              if (auto changed = preview->SetRootMotion(motion); !changed) {
                                  Log::Warning(LogEditorAnimation,
                                               "The preview character could not be moved back to "
                                               "the origin ({Error})",
                                               ErrorCodeName(changed.Error()));
                              }
                          }),
            .canExecute = Ask(weak,
                              [](const AnimationPreviewControl& control) noexcept {
                                  return control.CanPlay() && control.HasRootMotion();
                              }),
            .isChecked = Ask(weak, [motion](const AnimationPreviewControl& control) noexcept {
                const AnimationPreview* const preview = control.Preview();
                if (preview == nullptr) {
                    return false;
                }

                // 움직임이 없으면 무엇을 골랐든 제자리다.
                return motion == (control.HasRootMotion() ? preview->RootMotion()
                                                          : AnimationPreviewRootMotion::Ignore);
            })};
}

ui::CommandAction EventsAction(const ControlRef& weak) noexcept {
    return {.execute = Do(weak,
                          [](AnimationPreviewControl& control) noexcept {
                              if (AnimationPreview* const preview = control.Preview()) {
                                  preview->ShowEvents(!preview->AreEventsShown());
                              }
                          }),
            .canExecute = Ask(weak,
                              [](const AnimationPreviewControl& control) noexcept {
                                  return control.Preview() != nullptr;
                              }),
            .isChecked = Ask(weak, [](const AnimationPreviewControl& control) noexcept {
                const AnimationPreview* const preview = control.Preview();
                return preview != nullptr && preview->AreEventsShown();
            })};
}

ui::CommandAction ActionOf(const ControlRef& weak, Command command) noexcept {
    switch (command) {
    case Command::PlayPause:
        return PlayPauseAction(weak);
    case Command::StepForward:
        return {.execute = Do(
                    weak, [](AnimationPreviewControl& control) noexcept { control.StepForward(); }),
                .canExecute = Ask(weak,
                                  [](const AnimationPreviewControl& control) noexcept {
                                      const AnimationPreviewTimeline* const timeline =
                                          control.Timeline();
                                      return control.CanPlay() &&
                                             (timeline == nullptr || timeline->CanSeek());
                                  }),
                .repeat = true};
    case Command::Restart:
        return {.execute =
                    Do(weak, [](AnimationPreviewControl& control) noexcept { control.Restart(); }),
                .canExecute = Ask(weak, [](const AnimationPreviewControl& control) noexcept {
                    return control.CanRestart();
                })};
    case Command::RootMotionIgnore:
        return RootMotionAction(weak, AnimationPreviewRootMotion::Ignore);
    case Command::RootMotionLoop:
        return RootMotionAction(weak, AnimationPreviewRootMotion::Loop);
    case Command::PostProcess:
        return {.execute = Do(weak,
                              [](AnimationPreviewControl& control) noexcept {
                                  control.ShowPostProcess(!control.IsPostProcessShown());
                              }),
                .canExecute = Ask(weak,
                                  [](const AnimationPreviewControl& control) noexcept {
                                      return control.CanTogglePostProcess();
                                  }),
                .isChecked = Ask(weak, [](const AnimationPreviewControl& control) noexcept {
                    return control.IsPostProcessShown();
                })};
    case Command::PlayForward:
        return PlayToAction(weak, Direction::Forward);
    case Command::PlayReverse:
        return PlayToAction(weak, Direction::Reverse);
    case Command::StepBackward: {
        ui::CommandAction action = SeekAction(
            weak, [](AnimationPreviewTimeline& timeline) noexcept { timeline.StepBackward(); });
        action.repeat = true;
        return action;
    }
    case Command::ToStart:
        return SeekAction(weak,
                          [](AnimationPreviewTimeline& timeline) noexcept { timeline.ToStart(); });
    case Command::ToEnd:
        return SeekAction(weak,
                          [](AnimationPreviewTimeline& timeline) noexcept { timeline.ToEnd(); });
    case Command::Loop:
        return LoopAction(weak);
    case Command::RootMotionLoopAndReset:
        return RootMotionAction(weak, AnimationPreviewRootMotion::LoopAndReset);
    case Command::Events:
        return EventsAction(weak);
    default:
        break;
    }

    // 남은 것은 빠르기다.
    return SpeedAction(weak,
                       static_cast<AnimationPreviewSpeedChoice>(
                           static_cast<uint8>(command) - static_cast<uint8>(Command::FirstSpeed)));
}

} // namespace animation_preview_commands

bool HasAnimationPreviewCommand(AnimationPreviewKind kind,
                                AnimationPreviewCommand command) noexcept {
    if (command == AnimationPreviewCommand::Restart) {
        return kind == AnimationPreviewKind::Live;
    }

    const bool needsTimeline = command >= AnimationPreviewCommand::PlayForward &&
                               command <= AnimationPreviewCommand::RootMotionLoopAndReset;
    return !needsTimeline || kind == AnimationPreviewKind::Timeline;
}

Result<void> DefineAnimationPreviewCommands(ui::CommandSet& set, uint64 domain,
                                            AnimationPreviewKind kind, const Text& category,
                                            Allocator& allocator) noexcept {
    using namespace animation_preview_commands;
    for (const CommandRow& row : CommandRows) {
        if (!HasAnimationPreviewCommand(kind, row.command)) {
            continue;
        }

        const bool isTimelineStep =
            row.command == Command::StepForward && kind == AnimationPreviewKind::Timeline;
        if (auto added = set.Add(AnimationPreviewCommandId(domain, row.command), Text(row.label),
                                 Text(row.toolTip),
                                 isTimelineStep ? TimelineStepForwardChords : row.chords, category);
            !added) {
            return added;
        }
    }

    for (usize index = 0; index < SpeedCount; ++index) {
        const auto choice = static_cast<AnimationPreviewSpeedChoice>(index);
        const Text label = AnimationPreviewSpeed::ChoiceLabel(choice, allocator);
        const Text toolTip = choice == AnimationPreviewSpeedChoice::Custom
                                 ? Text(CustomSpeedToolTipText)
                                 : SpeedToolTipText.Format({{"Speed", label}});
        if (auto added =
                set.Add(AnimationPreviewCommandId(domain, AnimationPreviewSpeedCommand(choice)),
                        label, toolTip, {}, category);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> MapAnimationPreviewCommands(ui::CommandList& list, uint64 domain,
                                         AnimationPreviewKind kind,
                                         const WeakPtr<AnimationPreviewControl>& control) noexcept {
    using namespace animation_preview_commands;
    for (uint8 index = 0; index < static_cast<uint8>(Command::Count); ++index) {
        const auto command = static_cast<Command>(index);
        if (!HasAnimationPreviewCommand(kind, command)) {
            continue;
        }

        if (auto mapped =
                list.Map(AnimationPreviewCommandId(domain, command), ActionOf(control, command));
            !mapped) {
            return mapped;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
