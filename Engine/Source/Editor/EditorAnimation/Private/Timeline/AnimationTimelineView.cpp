#include "AnimationTimelineView.h"

#include "../EditorAnimationLog.h"
#include "AnimationTimelinePreferences.h"
#include "AnimationTimelineReveal.h"
#include "AnimationTimelineRowCell.h"
#include "AnimationTimelineRowList.h"
#include "AnimationTimelineRowSource.h"
#include "AnimationTimelineTrackArea.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <ToolElements/Editing/EditChange.h>
#include <ToolElements/Time/PlayheadOverlay.h>
#include <ToolElements/Time/TimeFormat.h>
#include <ToolElements/Time/TimeRuler.h>
#include <ToolElements/Time/TimeScale.h>
#include <ToolElements/Time/TrackLaneView.h>
#include <UiCore/Styles/ComboBoxStyle.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/Splitter.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace animation_timeline_view {

constexpr TextLiteral SearchHint = Loc("AnimationTimeline.Search.Hint", "Search Tracks");
constexpr TextLiteral TimeToolTip =
    Loc("AnimationTimeline.Time.ToolTip", "Current time: {Seconds} (frame {Frame})");
constexpr TextLiteral TimeSecondsToolTip =
    Loc("AnimationTimeline.Time.SecondsToolTip", "Current time: {Seconds}");
constexpr TextLiteral OptionsText = Loc("AnimationTimeline.Options", "Options");
constexpr TextLiteral OptionsToolTip =
    Loc("AnimationTimeline.Options.ToolTip", "What dragged items snap to, and how time is shown.");
constexpr TextLiteral SnappingText = Loc("AnimationTimeline.Options.Snapping", "Snapping");
constexpr TextLiteral SnapFramesText = Loc("AnimationTimeline.Options.SnapFrames", "Frames");
constexpr TextLiteral SnapSectionsText = Loc("AnimationTimeline.Options.SnapSections", "Sections");
constexpr TextLiteral SnapSegmentsText = Loc("AnimationTimeline.Options.SnapSegments", "Segments");
constexpr TextLiteral SnapEventsText = Loc("AnimationTimeline.Options.SnapEvents", "Events");
constexpr TextLiteral FormatText = Loc("AnimationTimeline.Options.TimeFormat", "Time Format");
constexpr TextLiteral SecondsText = Loc("AnimationTimeline.Options.Seconds", "Seconds");
constexpr TextLiteral FramesText = Loc("AnimationTimeline.Options.Frames", "Frames");

constexpr TextLiteral ShowCurveKeysText =
    Loc("AnimationTimeline.Options.ShowCurveKeys", "Show Curve Keys");
constexpr TextLiteral ShowCurveKeysToolTip = Loc("AnimationTimeline.Options.ShowCurveKeysToolTip",
                                                 "Shows the keys on the curves of the timeline.");
constexpr TextLiteral TimingSectionsText =
    Loc("AnimationTimeline.Options.TimingSections", "Sections");
constexpr TextLiteral TimingEventsText = Loc("AnimationTimeline.Options.TimingEvents", "Events");
constexpr TextLiteral TimingEventEndsText =
    Loc("AnimationTimeline.Options.TimingEventEnds", "Ranged Event Ends");
constexpr TextLiteral TimingImmediateEventsText =
    Loc("AnimationTimeline.Options.TimingImmediateEvents", "Immediate Events");
constexpr TextLiteral TimingInTracksText =
    Loc("AnimationTimeline.Options.TimingInTracks", "Show Numbers in Tracks");
constexpr TextLiteral TimingShowText = Loc("AnimationTimeline.Options.TimingShow", "Show",
                                           {.note = "Heading above what the Timing row shows."});

// 이름과 트랙이 처음 나누는 비율이다(UE SAnimTimeline).
constexpr float NamesShare = 0.25f;
constexpr float TracksShare = 0.75f;
// 이름 쪽을 이보다 좁게 끌 수 없다.
constexpr float NamesMinimumWidth = 120.0f;
constexpr float TracksMinimumWidth = 160.0f;
constexpr float TimeBoxWidth = 64.0f;
constexpr float Gap = 4.0f;
// 전체를 맞출 때 양쪽에 두는 여유다(길이의 비율).
constexpr double FitMargin = 0.05;
constexpr double EmptySeconds = 1.0;
// 현재 시간을 초로 보일 때의 소수 자리다.
constexpr int32 SecondsDigits = 3;
constexpr double SecondsResolution = 0.001;
constexpr double SecondsStep = 0.01;

struct SnapRow {
    TextLiteral label;
    bool AnimationTimelineOptions::* option;
    Result<void> (AnimationTimelinePreferences::*set)(bool) noexcept;
};

constexpr SnapRow SnapRows[] = {{SnapFramesText, &AnimationTimelineOptions::snapsToFrames,
                                 &AnimationTimelinePreferences::SetSnapsToFrames},
                                {SnapSectionsText, &AnimationTimelineOptions::snapsToSections,
                                 &AnimationTimelinePreferences::SetSnapsToSections},
                                {SnapSegmentsText, &AnimationTimelineOptions::snapsToSegments,
                                 &AnimationTimelinePreferences::SetSnapsToSegments},
                                {SnapEventsText, &AnimationTimelineOptions::snapsToEvents,
                                 &AnimationTimelinePreferences::SetSnapsToEvents}};

struct TimingRow {
    TextLiteral label;
    bool AnimationTimingOptions::* option;
    Result<void> (AnimationTimelinePreferences::*set)(bool) noexcept;
};

constexpr TimingRow TimingRows[] = {{TimingSectionsText, &AnimationTimingOptions::showsSections,
                                     &AnimationTimelinePreferences::SetShowsTimingSections},
                                    {TimingEventsText, &AnimationTimingOptions::showsEvents,
                                     &AnimationTimelinePreferences::SetShowsTimingEvents},
                                    {TimingEventEndsText, &AnimationTimingOptions::showsEventEnds,
                                     &AnimationTimelinePreferences::SetShowsTimingEventEnds},
                                    {TimingImmediateEventsText,
                                     &AnimationTimingOptions::showsImmediateEvents,
                                     &AnimationTimelinePreferences::SetShowsTimingImmediateEvents}};
constexpr TimingRow TimingInTracksRow = {TimingInTracksText, &AnimationTimingOptions::showsInTracks,
                                         &AnimationTimelinePreferences::SetShowsTimingInTracks};

struct FormatRow {
    TextLiteral label;
    ui::TimeDisplay display;
};

constexpr FormatRow FormatRows[] = {{SecondsText, ui::TimeDisplay::Seconds},
                                    {FramesText, ui::TimeDisplay::Frames}};

void Warn(const Result<void>& done, StringView what) noexcept {
    if (!done) {
        Log::Warning(LogEditorAnimation, "The timeline could not update its {What}: {Error}", what,
                     ErrorCodeName(done.Error()));
    }
}

} // namespace animation_timeline_view

AnimationTimelineView::AnimationTimelineView(Allocator& allocator) noexcept
    : StackPanel(allocator, ui::StackDirection::Vertical), allocator_(allocator),
      rulers_(allocator) {
}

AnimationTimelineView::~AnimationTimelineView() noexcept {
    Release();
}

Result<void> AnimationTimelineView::Initialize(Args&& args) noexcept {
    using namespace animation_timeline_view;
    if (columns_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (args.source == nullptr || args.preferences == nullptr || !args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    args_ = Move(args);
    auto scale = SharedPtr<ui::TimeScale>::TryMake(allocator_, allocator_);
    auto columns = SharedPtr<ui::Splitter>::TryMake(allocator_, allocator_);
    if (!scale || !columns) {
        return Result<void>::Failure(!scale ? scale.Error() : columns.Error());
    }

    scale_ = Move(scale.Value());
    columns_ = Move(columns.Value());
    // 줄 이름이 트랙의 높이를 따르므로 트랙을 먼저 만든다.
    auto tracks = MakeTracks();
    auto names = tracks ? MakeNames() : Result<SharedPtr<ui::Element>>::Failure(tracks.Error());
    auto options =
        names ? MakeOptionsButton() : Result<SharedPtr<ui::Element>>::Failure(names.Error());
    if (!options) {
        return Result<void>::Failure(options.Error());
    }

    auto done =
        columns_->AddSlot(names.Value(), {.value = NamesShare, .minSize = NamesMinimumWidth});
    if (done) {
        done = columns_->AddSlot(tracks.Value(),
                                 {.value = TracksShare, .minSize = TracksMinimumWidth});
    }

    if (done) {
        done = TryAddSlot(columns_, ui::Fill(1.0f));
    }

    if (done) {
        done = TryAddSlot(options.Value(), ui::Auto);
    }

    if (done) {
        ApplyOptions(args_.preferences->Options());
        ZoomToFit();
        ShowTime();
    }

    return done;
}

Result<SharedPtr<ui::Element>> AnimationTimelineView::MakeTracks() noexcept {
    using namespace animation_timeline_view;
    using Made = Result<SharedPtr<ui::Element>>;
    auto ruler = MakeRuler();
    auto lanes = SharedPtr<ui::TrackLaneView>::TryMake(allocator_, allocator_, args_.shaper);
    auto playhead = SharedPtr<ui::PlayheadOverlay>::TryMake(allocator_, allocator_);
    auto area = SharedPtr<AnimationTimelineTrackArea>::TryMake(allocator_, allocator_);
    auto stack =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    if (!ruler || !lanes || !playhead || !area || !stack) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    ruler_ = Move(ruler.Value());
    lanes_ = Move(lanes.Value());
    area_ = Move(area.Value());
    auto done =
        lanes_->Initialize({.scale = scale_, .source = args_.source, .listener = args_.listener});
    if (done) {
        done = playhead.Value()->Initialize({.scale = scale_});
    }

    if (done) {
        done = area_->TryAddChild(lanes_);
    }

    if (done) {
        done = area_->TryAddChild(playhead.Value());
    }

    if (done) {
        done = area_->Initialize();
    }

    if (done) {
        done = stack.Value()->TryAddSlot(ruler_, ui::Auto);
    }

    if (done) {
        done = stack.Value()->TryAddSlot(area_, ui::Fill(1.0f));
    }

    if (!done) {
        return Made::Failure(done.Error());
    }

    lanes_->SetOnScrolled(Delegate<void()>::CreateLambda([this]() noexcept {
        if (rows_) {
            rows_->Update();
        }
    }));
    // 트랙의 항목을 누르면 F2는 줄이 아니라 고른 것의 이름이다.
    area_->SetOnPressed(Delegate<void(const ui::PointerEvent&)>::CreateLambda(
        [this](const ui::PointerEvent& event) noexcept {
            if (rows_ && args_.source != nullptr) {
                const Optional<usize> lane = lanes_->FindLane(event.position);
                rows_->PressTrack(lane ? args_.source->RowAt(*lane).id : ui::TrackItemId::None);
            }
        }));
    return Made::Success(SharedPtr<ui::Element>(stack.Value()));
}

Result<SharedPtr<ui::Element>> AnimationTimelineView::MakeNames() noexcept {
    using namespace animation_timeline_view;
    using Made = Result<SharedPtr<ui::Element>>;
    auto search =
        SharedPtr<ui::SearchBox>::TryMake(allocator_, allocator_, args_.shaper, args_.platform);
    auto rows = SharedPtr<AnimationTimelineRowList>::TryMake(allocator_, allocator_);
    auto top = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto sized = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    auto stack =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    if (!search || !rows || !top || !sized || !stack) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    search_ = Move(search.Value());
    rows_ = Move(rows.Value());
    auto time = MakeTimeBox();
    if (!time) {
        return time;
    }

    auto done = search_->Initialize({.hint = Text(SearchHint),
                                     .fontSize = ui::SmallFontSize,
                                     .onTextChanged = Delegate<void(StringView)>::CreateLambda(
                                         [this](StringView text) noexcept {
                                             if (args_.source != nullptr) {
                                                 Warn(args_.source->SetFilter(text), "filter");
                                             }
                                         })});
    if (done) {
        done = rows_->Initialize({.source = args_.source,
                                  .lanes = lanes_,
                                  .shaper = args_.shaper,
                                  .platform = args_.platform});
    }

    if (done) {
        ui::StackSlot slot = ui::Fill(1.0f);
        slot.before = Gap;
        slot.after = Gap;
        slot.alignment = ui::StackAlignment::Center;
        done = top.Value()->TryAddSlot(search_, slot);
    }

    if (done) {
        done = top.Value()->TryAddSlot(time.Value(),
                                       {.after = Gap, .alignment = ui::StackAlignment::Center});
    }

    // 눈금 줄과 높이가 같아야 줄 이름과 트랙이 나란하다.
    if (done) {
        done = sized.Value()->SetHeightOverride(ui::TimeRulerDefaultSize.y);
    }

    if (done) {
        done = sized.Value()->TryAddChild(top.Value());
    }

    if (done) {
        done = stack.Value()->TryAddSlot(sized.Value(), ui::Auto);
    }

    if (done) {
        done = stack.Value()->TryAddSlot(rows_, ui::Fill(1.0f));
    }

    return done ? Made::Success(SharedPtr<ui::Element>(stack.Value()))
                : Made::Failure(done.Error());
}

Result<SharedPtr<ui::Element>> AnimationTimelineView::MakeTimeBox() noexcept {
    using namespace animation_timeline_view;
    using Made = Result<SharedPtr<ui::Element>>;
    auto box =
        SharedPtr<ui::SpinBox>::TryMake(allocator_, allocator_, args_.shaper, args_.platform);
    auto sized = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    if (!box || !sized) {
        return Made::Failure(!box ? box.Error() : sized.Error());
    }

    time_ = Move(box.Value());
    auto done = time_->Initialize(ui::SmallFontSize);
    if (done) {
        done = sized.Value()->SetWidthOverride(TimeBoxWidth);
    }

    if (done) {
        done = sized.Value()->TryAddChild(time_);
    }

    if (!done) {
        return Made::Failure(done.Error());
    }

    time_->SetRevertTextOnEscape(true);
    time_->SetOnChanged(Delegate<void(double)>::CreateLambda(
        [this](double value) noexcept { OnTimeTyped(value); }));
    time_->SetOnCommitted(Delegate<void(double, ui::SpinCommitReason)>::CreateLambda(
        [this](double value, ui::SpinCommitReason) noexcept { OnTimeTyped(value); }));
    return Made::Success(SharedPtr<ui::Element>(sized.Value()));
}

Result<SharedPtr<ui::Element>> AnimationTimelineView::MakeOptionsButton() noexcept {
    using namespace animation_timeline_view;
    using Made = Result<SharedPtr<ui::Element>>;
    auto label =
        ui::MakePlainLabel(allocator_, args_.shaper, Text(OptionsText), ui::NormalFontSize);
    auto combo = SharedPtr<ui::ComboButton>::TryMake(allocator_, allocator_);
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto footer = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    if (!label || !combo || !row || !footer) {
        return Made::Failure(!label ? label.Error() : ErrorCode::OutOfMemory);
    }

    options_ = Move(combo.Value());
    footerPlace_ = Move(footer.Value());
    auto done = options_->Construct({.content = label.Value(),
                                     .makeMenu = ui::MenuAnchor::MenuFactory::CreateRaw(
                                         this, &AnimationTimelineView::MakeOptionsMenu)});
    if (done) {
        done = options_->SetThemeComboStyle(ui::SimpleComboBoxStyleName,
                                            ui::DefaultSimpleComboBoxStyle);
    }

    if (done) {
        done = ui::SetTextToolTip(*options_, allocator_, args_.shaper, Text(OptionsToolTip));
    }

    if (done) {
        ui::StackSlot slot = ui::Fill(1.0f);
        slot.alignment = ui::StackAlignment::Center;
        done = row.Value()->TryAddSlot(footerPlace_, slot);
    }

    if (done) {
        done = row.Value()->TryAddSlot(
            options_, {.before = Gap, .after = Gap, .alignment = ui::StackAlignment::Center});
    }

    if (!done) {
        return Made::Failure(done.Error());
    }

    // 눌러도 키보드는 트랙에 남는다.
    options_->SetFocusable(false);
    return Made::Success(SharedPtr<ui::Element>(row.Value()));
}

Result<SharedPtr<ui::Element>> AnimationTimelineView::MakeOptionsMenu() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto context = ui::MenuContext::ForElement(allocator_, *options_, args_.shaper, *options_);
    if (!context) {
        return Made::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), options_.Get());
    FillOptionsMenu(menu);
    auto panel = menu.MakePanel();
    return panel ? Made::Success(SharedPtr<ui::Element>(panel.Value()))
                 : Made::Failure(panel.Error());
}

void AnimationTimelineView::FillOptionsMenu(ui::MenuBuilder& menu) noexcept {
    using namespace animation_timeline_view;
    menu.BeginSection(Text(SnappingText));
    for (const SnapRow& row : SnapRows) {
        const SnapRow* const shown = &row;
        menu.AddEntry(Text(row.label),
                      {.execute = Delegate<void()>::CreateLambda([this, shown]() noexcept {
                           if (args_.preferences != nullptr) {
                               const bool snaps = args_.preferences->Options().*shown->option;
                               Warn((args_.preferences->*shown->set)(!snaps), "snapping");
                               Update();
                           }
                       }),
                       .isChecked = Delegate<bool()>::CreateLambda([this, shown]() noexcept {
                           return args_.preferences != nullptr &&
                                  args_.preferences->Options().*shown->option;
                       }),
                       .check = ui::MenuCheckKind::Check});
    }

    menu.BeginSection(Text(FormatText));
    for (const FormatRow& row : FormatRows) {
        const ui::TimeDisplay display = row.display;
        menu.AddEntry(Text(row.label),
                      {.execute = Delegate<void()>::CreateLambda([this, display]() noexcept {
                           if (args_.preferences != nullptr) {
                               Warn(args_.preferences->SetDisplay(display), "time format");
                               Update();
                           }
                       }),
                       .isChecked = Delegate<bool()>::CreateLambda([this, display]() noexcept {
                           return args_.preferences != nullptr &&
                                  args_.preferences->Options().display == display;
                       }),
                       .check = ui::MenuCheckKind::Radio});
    }
}

void AnimationTimelineView::FillCurveOptions(ui::MenuBuilder& menu) noexcept {
    using namespace animation_timeline_view;
    menu.AddEntry(Text(ShowCurveKeysText),
                  {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
                       if (args_.preferences != nullptr) {
                           const bool shows = args_.preferences->Options().showsCurveKeys;
                           Warn(args_.preferences->SetShowsCurveKeys(!shows), "curve keys");
                           Update();
                       }
                   }),
                   .isChecked = Delegate<bool()>::CreateLambda([this]() noexcept {
                       return args_.preferences != nullptr &&
                              args_.preferences->Options().showsCurveKeys;
                   }),
                   .check = ui::MenuCheckKind::Check,
                   .toolTip = Text(ShowCurveKeysToolTip)});
}

void AnimationTimelineView::FillTimingOptions(ui::MenuBuilder& menu) noexcept {
    using namespace animation_timeline_view;
    const auto add = [&](const TimingRow& row) noexcept {
        const TimingRow* const shown = &row;
        menu.AddEntry(Text(row.label),
                      {.execute = Delegate<void()>::CreateLambda([this, shown]() noexcept {
                           if (args_.preferences != nullptr) {
                               const bool shows =
                                   args_.preferences->Options().timing.*shown->option;
                               Warn((args_.preferences->*shown->set)(!shows), "timing");
                               Update();
                           }
                       }),
                       .isChecked = Delegate<bool()>::CreateLambda([this, shown]() noexcept {
                           return args_.preferences != nullptr &&
                                  args_.preferences->Options().timing.*shown->option;
                       }),
                       .check = ui::MenuCheckKind::Check});
    };
    menu.BeginSection(Text(TimingShowText));
    for (const TimingRow& row : TimingRows) {
        add(row);
    }

    menu.AddSeparator();
    add(TimingInTracksRow);
}

void AnimationTimelineView::Release() noexcept {
    timer_.Reset();
    if (footerPlace_) {
        // 떼는 것은 실패하지 않는다.
        (void)SetFooter({});
    }

    if (options_) {
        options_->DisconnectMenu();
    }

    if (search_) {
        search_->ResetCallbacks();
    }

    if (time_) {
        time_->SetOnChanged({});
        time_->SetOnCommitted({});
    }

    for (const SharedPtr<ui::TimeRuler>& ruler : rulers_) {
        ruler->SetOnScrub({});
    }

    rulers_.Clear();

    if (area_) {
        area_->SetOnPressed({});
        area_->SetOnKey({});
        area_->SetDropHandler({});
        area_->SetMenuFactory({});
    }

    if (rows_) {
        rows_->Release();
    }

    if (lanes_) {
        lanes_->SetOnScrolled({});
        // 끌고 있으면 여기서 취소된다.
        lanes_->SetSource(nullptr);
    }

    onTimeChanged_ = {};
    onOptionsChanged_ = {};
    args_ = {};
}

Result<void> AnimationTimelineView::SetFooter(const SharedPtr<ui::Element>& footer) noexcept {
    if (!footerPlace_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (footer_) {
        (void)footerPlace_->RemoveChild(*footer_);
        footer_.Reset();
    }

    if (!footer) {
        return Result<void>::Success();
    }

    auto added = footerPlace_->TryAddChild(footer);
    if (added) {
        footer_ = footer;
    }

    return added;
}

// ---- 시간 ----

Result<SharedPtr<ui::TimeRuler>> AnimationTimelineView::MakeRuler() noexcept {
    using Made = Result<SharedPtr<ui::TimeRuler>>;
    if (!scale_ || !args_.shaper) {
        return Made::Failure(ErrorCode::NotReady);
    }

    auto ruler = SharedPtr<ui::TimeRuler>::TryMake(allocator_, allocator_, args_.shaper);
    if (!ruler) {
        return ruler;
    }

    auto done = ruler.Value()->Initialize({.scale = scale_});
    done = done ? rulers_.TryPushBack(ruler.Value()) : Move(done);
    if (!done) {
        return Made::Failure(done.Error());
    }

    ruler.Value()->SetPlayRangeLocked(true);
    // 이 키는 창의 재생 명령이다.
    ruler.Value()->SetHandlesPlayheadKeys(false);
    ruler.Value()->SetOnScrub(
        ui::TimeRuler::ScrubHandler::CreateRaw(this, &AnimationTimelineView::OnScrub));
    return ruler;
}

bool AnimationTimelineView::IsScrubbing() const noexcept {
    for (const SharedPtr<ui::TimeRuler>& ruler : rulers_) {
        if (ruler->IsScrubbing()) {
            return true;
        }
    }

    return false;
}

bool AnimationTimelineView::ShowsFrames() const noexcept {
    return scale_->Format().display == ui::TimeDisplay::Frames;
}

double AnimationTimelineView::ToBoxValue(double seconds) const noexcept {
    return ShowsFrames() ? scale_->Format().FrameAt(seconds) : seconds;
}

double AnimationTimelineView::ToSeconds(double boxValue) const noexcept {
    return ShowsFrames() ? boxValue / rate_->AsDecimal() : boxValue;
}

double AnimationTimelineView::Length() const noexcept {
    return length_;
}

double AnimationTimelineView::CurrentTime() const noexcept {
    return scale_ ? scale_->CurrentTime() : 0.0;
}

void AnimationTimelineView::SetTimeline(double length, const Optional<FrameRate>& rate) noexcept {
    const double seconds = math::IsFinite(length) ? math::Max(length, 0.0) : 0.0;
    const bool isSameRate =
        static_cast<bool>(rate) == static_cast<bool>(rate_) && (!rate || *rate == *rate_);
    if (!scale_ || (hasTimeline_ && seconds == length_ && isSameRate)) {
        return;
    }

    // 치던 프레임 번호가 초로 읽히지 않게 확정한 뒤에 바꾼다. 부르는 쪽이 프레임마다 다시 부른다.
    if (!isSameRate && IsUsingTimeBox()) {
        return;
    }

    const bool needsFit = !hasTimeline_ || (length_ == 0.0 && seconds > 0.0);
    hasTimeline_ = true;
    length_ = seconds;
    rate_ = rate;
    animation_timeline_view::Warn(scale_->SetPlayRange(Interval<double>{0.0, seconds}),
                                  "play range");
    animation_timeline_view::Warn(ApplyFormat(), "time format");
    if (needsFit) {
        ZoomToFit();
    }

    // 사용자가 옮긴 것이 아니라 알리지 않는다. 재생은 새 판을 받을 때 스스로 자른다.
    if (scale_->CurrentTime() > seconds) {
        SetCurrentTime(seconds);
    }
}

AnimationTimelineTrackArea& AnimationTimelineView::TrackArea() const noexcept {
    return *area_;
}

void AnimationTimelineView::ZoomToFit() noexcept {
    using namespace animation_timeline_view;
    if (length_ > 0.0) {
        ZoomTo({0.0, length_});
    } else {
        Warn(scale_->SetRange({0.0, EmptySeconds}), "visible range");
    }
}

void AnimationTimelineView::ZoomTo(const Interval<double>& range) noexcept {
    using namespace animation_timeline_view;
    const double span = range.max - range.min;
    if (math::IsFinite(range.min) && math::IsFinite(range.max) && span > 0.0) {
        const double margin = span * FitMargin;
        Warn(scale_->SetRange({range.min - margin, range.max + margin}), "visible range");
    }
}

void AnimationTimelineView::RevealTime(double time) noexcept {
    const Interval<double>& range = scale_->Range();
    if (math::IsFinite(time) && !range.Contains(time)) {
        scale_->Pan(time - (range.min + range.max) * 0.5);
    }
}

void AnimationTimelineView::RevealLane(usize lane) noexcept {
    if (args_.source == nullptr) {
        return;
    }

    lanes_->Refresh();
    if (lane >= args_.source->LaneCount()) {
        return;
    }

    double top = 0.0;
    for (usize above = 0; above < lane; ++above) {
        top += static_cast<double>(args_.source->LaneAt(above).height);
    }

    const double bottom = top + static_cast<double>(args_.source->LaneAt(lane).height);
    const double shown = static_cast<double>(lanes_->GetGeometry().size.y);
    const double offset = lanes_->ScrollOffset();
    if (top < offset || bottom - top > shown) {
        lanes_->SetScrollOffset(top);
    } else if (bottom > offset + shown) {
        lanes_->SetScrollOffset(bottom - shown);
    }

    rows_->Update();
}

ui::TrackItemId AnimationTimelineView::PressedRow() const noexcept {
    return rows_->PressedRow();
}

ui::TrackItemId AnimationTimelineView::LastPressedRow() const noexcept {
    return rows_->LastPressedRow();
}

bool AnimationTimelineView::CanRenamePressedRow() const noexcept {
    const Optional<usize> lane = args_.source != nullptr
                                     ? FindAnimationTimelineRow(*args_.source, PressedRow())
                                     : Optional<usize>();
    return lane && args_.source->RowAt(*lane).canRename;
}

void AnimationTimelineView::RenameRow(ui::TrackItemId row, uint32 user) noexcept {
    if (args_.source == nullptr) {
        return;
    }

    ShowAnimationTimelineRow(*this, *args_.source, row);
    renamedRow_ = row;
    renameUser_ = user;
}

void AnimationTimelineView::OpenPendingName() noexcept {
    const ui::TrackItemId row = renamedRow_;
    renamedRow_ = ui::TrackItemId::None;
    const Optional<usize> lane =
        args_.source != nullptr ? FindAnimationTimelineRow(*args_.source, row) : Optional<usize>();
    // 줄 이름은 이번 Update에서 이미 짰다. 요소가 없으면 화면이 줄 하나보다 낮은 것이다.
    AnimationTimelineRowCell* const cell = lane ? rows_->FindCell(*lane) : nullptr;
    if (cell != nullptr) {
        cell->StartRename(renameUser_);
    }
}

void AnimationTimelineView::ClearFilter() noexcept {
    if (args_.source == nullptr || search_->GetText().IsEmpty()) {
        return;
    }

    animation_timeline_view::Warn(search_->SetText({}), "search box");
    animation_timeline_view::Warn(args_.source->SetFilter({}), "filter");
}

void AnimationTimelineView::MoveTime(double time) noexcept {
    const double before = scale_->CurrentTime();
    scale_->SetCurrentTime(math::Clamp(time, 0.0, length_));
    ShowTime();
    if (scale_->CurrentTime() != before) {
        onTimeChanged_.ExecuteIfBound(scale_->CurrentTime(), true);
    }
}

void AnimationTimelineView::SetCurrentTime(double time) noexcept {
    if (scale_ && math::IsFinite(time)) {
        scale_->SetCurrentTime(math::Clamp(time, 0.0, length_));
        ShowTime();
    }
}

void AnimationTimelineView::SetOnTimeChanged(TimeHandler&& handler) noexcept {
    onTimeChanged_ = Move(handler);
}

void AnimationTimelineView::SetOnOptionsChanged(OptionsHandler&& handler) noexcept {
    onOptionsChanged_ = Move(handler);
}

void AnimationTimelineView::OnScrub(double time, ui::EditChange change, bool evaluate) noexcept {
    (void)change;
    // 눈금 줄은 양쪽의 여유까지 긁힌다. 축에는 긁은 시간이 이미 들어 있다.
    const double inside = math::Clamp(time, 0.0, length_);
    if (inside != scale_->CurrentTime()) {
        scale_->SetCurrentTime(inside, evaluate);
    }

    ShowTime();
    onTimeChanged_.ExecuteIfBound(inside, evaluate);
}

void AnimationTimelineView::OnTimeTyped(double value) noexcept {
    // 칸을 거치기만 했으면 옮기지 않는다. 프레임 사이의 시간이 잘리거나, 재생하는 동안 치기 시작한
    // 때로 돌아가지 않는다.
    if (boxValue_ && value == *boxValue_) {
        return;
    }

    boxValue_ = value;
    MoveTime(ToSeconds(value));
}

void AnimationTimelineView::ShowTime() noexcept {
    using namespace animation_timeline_view;
    const double time = scale_->CurrentTime();
    if (IsUsingTimeBox() || (shownTime_ && *shownTime_ == time)) {
        return;
    }

    shownTime_ = time;
    boxValue_ = ToBoxValue(time);
    Warn(time_->SetValue(*boxValue_), "current time");
    String seconds(allocator_);
    if (auto written =
            ui::FormatTime({.display = ui::TimeDisplay::Seconds}, time, SecondsResolution, seconds);
        !written) {
        Warn(written, "current time");
        return;
    }

    const Text secondsText = Text::FromValue(seconds.View());
    const Text toolTip =
        rate_ ? TimeToolTip.Format({{"Seconds", secondsText},
                                    {"Frame", static_cast<int64>(scale_->Format().FrameAt(time))}})
              : TimeSecondsToolTip.Format({{"Seconds", secondsText}});
    Warn(ui::SetTextToolTip(*time_, allocator_, args_.shaper, toolTip), "current time");
}

// ---- 설정 ----

Result<void> AnimationTimelineView::ApplyFormat() noexcept {
    using namespace animation_timeline_view;
    // 프레임 속도를 모르면 초로 보인다.
    const ui::TimeDisplay display = rate_ ? shownOptions_.display : ui::TimeDisplay::Seconds;
    if (auto set = scale_->SetFormat({.display = display, .rate = rate_}); !set) {
        return set;
    }

    scale_->SetWholeFrames(shownOptions_.snapsToFrames);
    const bool showsFrames = ShowsFrames();
    auto done =
        time_->SetNumericKind(showsFrames ? ui::NumericKind::Int32 : ui::NumericKind::Double);
    if (done) {
        done = time_->SetFractionalDigits(0, showsFrames ? 0 : SecondsDigits);
    }

    if (done) {
        done = time_->SetDelta(showsFrames ? 1.0 : SecondsStep);
    }

    if (done) {
        done = time_->SetValueRange(0.0, ToBoxValue(length_));
    }

    shownTime_ = {};
    ShowTime();
    return done;
}

bool AnimationTimelineView::IsUsingTimeBox() const noexcept {
    return time_->IsEditing() || time_->IsDragging();
}

void AnimationTimelineView::ApplyOptions(const AnimationTimelineOptions& options) noexcept {
    shownOptions_ = options;
    animation_timeline_view::Warn(ApplyFormat(), "time format");
    onOptionsChanged_.ExecuteIfBound(options);
}

void AnimationTimelineView::Update() noexcept {
    if (args_.preferences == nullptr) {
        return;
    }

    if (const AnimationTimelineOptions options = args_.preferences->Options();
        options != shownOptions_ && !IsUsingTimeBox()) {
        ApplyOptions(options);
    }

    // 글자를 치는 동안 미룬 시간도 여기서 보인다.
    ShowTime();
    rows_->Update();
    if (renamedRow_ != ui::TrackItemId::None) {
        OpenPendingName();
    }
}

void AnimationTimelineView::StartWatching() noexcept {
    if (timer_ || args_.source == nullptr) {
        return;
    }

    ui::Application* const app = ui::Application::Find(*this);
    const SharedPtr<ui::Element> self =
        Parent() != nullptr ? Parent()->FindChild(this) : SharedPtr<ui::Element>{};
    if (app == nullptr || !self) {
        return;
    }

    auto timer = app->StartFrameTimer(
        self, Delegate<void(double)>::CreateLambda([this](double) noexcept { Update(); }));
    if (!timer) {
        Log::Warning(LogEditorAnimation, "The timeline cannot follow outside changes: {Error}",
                     ErrorCodeName(timer.Error()));
        return;
    }

    timer_ = Move(timer.Value());
}

Result<void> AnimationTimelineView::Arrange(const ui::Geometry& geometry) noexcept {
    StartWatching();
    return StackPanel::Arrange(geometry);
}

ui::TrackLaneView& AnimationTimelineView::Lanes() const noexcept {
    return *lanes_;
}

ui::TimeScale& AnimationTimelineView::Scale() const noexcept {
    return *scale_;
}

} // namespace rocks::editor
