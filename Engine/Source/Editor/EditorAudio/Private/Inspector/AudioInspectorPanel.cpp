#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AudioInspectorPanel.h"

#include "AudioInspectorEventsView.h"
#include "AudioInspectorPlaybacksView.h"
#include "AudioInspectorPreferences.h"
#include "AudioInspectorSession.h"

#include <Core/Move.h>
#include <Localization/Loc.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockTabSpawners.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr float StatusPadding = 8.0f;
// 아래 이벤트 탭의 몫이다.
constexpr float EventsShare = 0.35f;

constexpr TextLiteral PlaybacksTabText = Loc("AudioInspector.Tab.Playbacks", "Playbacks");
constexpr TextLiteral EventsTabText = Loc("AudioInspector.Tab.Events", "Events");

constexpr TextLiteral SourceText = Loc("AudioInspector.Source", "Engine");
constexpr TextLiteral SourceToolTipText =
    Loc("AudioInspector.SourceToolTip", "Choose which engine the panel watches.");
constexpr TextLiteral SourceAutomaticText = Loc("AudioInspector.Source.Automatic", "Automatic");
constexpr TextLiteral SourceTryoutText = Loc("AudioInspector.Source.Tryout", "Tryout");
constexpr TextLiteral SourcePreviewText = Loc("AudioInspector.Source.Preview", "Sound Preview");

constexpr TextLiteral MuteSelectedText = Loc("AudioInspector.MuteSelected", "Mute Selected");
constexpr TextLiteral MuteSelectedToolTipText =
    Loc("AudioInspector.MuteSelectedToolTip", "Mutes the selected sounds, or turns them on again.");
constexpr TextLiteral SoloSelectedText = Loc("AudioInspector.SoloSelected", "Solo Selected");
constexpr TextLiteral SoloSelectedToolTipText = Loc(
    "AudioInspector.SoloSelectedToolTip", "Mutes every sound except the selected ones, or stops "
                                          "doing so.");
constexpr TextLiteral ClearAuditionText =
    Loc("AudioInspector.ClearMutesAndSolos", "Clear Mutes and Solos");
constexpr TextLiteral ClearAuditionToolTipText =
    Loc("AudioInspector.ClearMutesAndSolosToolTip", "Turns every muted sound on again.");
constexpr TextLiteral ShowInWorldText = Loc("AudioInspector.ShowInWorld", "Show in World");
constexpr TextLiteral ShowInWorldToolTipText =
    Loc("AudioInspector.ShowInWorldToolTip",
        "Draws the sounds in the world. The selected sound also shows its attenuation shape.");
constexpr TextLiteral DecibelsText = Loc("AudioInspector.Decibels", "Decibels");
constexpr TextLiteral DecibelsToolTipText =
    Loc("AudioInspector.DecibelsToolTip",
        "Shows volume and amplitude in decibels instead of linear values.");

constexpr TextLiteral NoEngineText =
    Loc("AudioInspector.Status.NoEngine", "No sound engine is running.");
constexpr TextLiteral WatchingTryoutText = Loc("AudioInspector.Status.Tryout", "Watching Tryout");
constexpr TextLiteral WatchingPreviewText =
    Loc("AudioInspector.Status.Preview", "Watching the sound preview");
constexpr TextLiteral TryoutEndedText =
    Loc("AudioInspector.Status.TryoutEnded", "Tryout has ended. This is its last state.");
constexpr TextLiteral PreviewEndedText = Loc(
    "AudioInspector.Status.PreviewEnded", "The sound preview has ended. This is its last state.");

} // namespace

AudioInspectorPanel::AudioInspectorPanel(Allocator& allocator,
                                         const AudioInspectorViewArgs& args) noexcept
    : Element(allocator), allocator_(allocator), args_(args) {
}

AudioInspectorPanel::~AudioInspectorPanel() noexcept = default;

Result<void> AudioInspectorPanel::Initialize() noexcept {
    if (stack_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args_.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto bar = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto status = ui::MakePlainLabel(allocator_, args_.shaper, NoEngineText, ui::NormalFontSize);
    auto playbacks = SharedPtr<AudioInspectorPlaybacksView>::TryMake(allocator_, allocator_, args_);
    auto events = SharedPtr<AudioInspectorEventsView>::TryMake(allocator_, allocator_, args_);
    if (!stack || !bar || !status || !playbacks || !events) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    stack_ = stack.Value();
    status_ = status.Value();
    status_->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::White25));
    status_->SetVisibility(ui::Visibility::HitTestInvisible);
    playbacks_ = playbacks.Value();
    events_ = events.Value();
    Result<void> built = playbacks_->Initialize();
    if (built) {
        built = events_->Initialize();
    }

    if (built) {
        built = BuildDocks();
    }

    if (!built) {
        return built;
    }

    auto tools = MakeToolBar();
    if (!tools) {
        return Result<void>::Failure(tools.Error());
    }

    // 좁으면 툴바가 넘침 메뉴로 줄어든다.
    built = bar.Value()->TryAddSlot(tools.Value(), ui::Fill(1));
    if (built) {
        built = bar.Value()->TryAddSlot(status_, {.before = StatusPadding,
                                                  .after = StatusPadding,
                                                  .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = stack_->TryAddSlot(bar.Value(), {});
    }

    if (built) {
        built = stack_->TryAddSlot(docks_, ui::Fill(1));
    }

    if (built) {
        built = TryAddChild(stack_);
    }

    if (built) {
        Refresh();
    }

    return built;
}

Result<SharedPtr<ui::Element>> AudioInspectorPanel::MakeToolBar() noexcept {
    AudioInspectorPanel* self = this;
    AudioInspectorSession* session = &args_.session;
    AudioInspectorPreferences* preferences = &args_.preferences;
    ui::ToolBarBuilder tools(allocator_, args_.shaper, {}, ui::ToolBarKind::Slim);
    tools.SetLabelVisibility(true);
    tools.AddComboButton(Text(SourceText), {},
                         ui::MenuFill::CreateLambda([self](ui::MenuBuilder& menu) noexcept {
                             return self->FillSourceMenu(menu);
                         }),
                         Text(SourceToolTipText));
    tools.AddSeparator();
    const auto hasSelection = [self]() noexcept {
        return self->args_.session.IsLive() && self->playbacks_->HasSelection();
    };
    tools.AddButton(Text(MuteSelectedText), ui::VectorImageKey::FromPath("AudioInspector/Mute"),
                    {.execute = Delegate<void()>::CreateLambda(
                         [self]() noexcept { self->playbacks_->ToggleSelectedMute(); }),
                     .canExecute = Delegate<bool()>::CreateLambda(hasSelection)},
                    Text(MuteSelectedToolTipText));
    tools.AddButton(Text(SoloSelectedText), ui::VectorImageKey::FromPath("ControlMixEditor/Solo"),
                    {.execute = Delegate<void()>::CreateLambda(
                         [self]() noexcept { self->playbacks_->ToggleSelectedSolo(); }),
                     .canExecute = Delegate<bool()>::CreateLambda(hasSelection)},
                    Text(SoloSelectedToolTipText));
    tools.AddButton(Text(ClearAuditionText), {},
                    {.execute = Delegate<void()>::CreateLambda([self]() noexcept {
                         self->args_.session.ClearMutesAndSolos();
                         self->Refresh();
                     }),
                     .canExecute = Delegate<bool()>::CreateLambda(
                         [session]() noexcept { return session->HasMutesOrSolos(); })},
                    Text(ClearAuditionToolTipText));
    tools.AddSeparator();
    tools.AddToggle(
        Text(ShowInWorldText), ui::VectorImageKey::FromPath("Common/Visible"),
        Delegate<bool()>::CreateLambda([session]() noexcept { return session->IsShownInWorld(); }),
        Delegate<void(bool)>::CreateLambda(
            [session](bool shown) noexcept { session->SetShownInWorld(shown); }),
        Text(ShowInWorldToolTipText));
    tools.AddToggle(Text(DecibelsText), {},
                    Delegate<bool()>::CreateLambda(
                        [preferences]() noexcept { return preferences->Values().showDecibels; }),
                    Delegate<void(bool)>::CreateLambda([self](bool shows) noexcept {
                        self->args_.preferences.SetShowsDecibels(shows);
                        self->Refresh();
                    }),
                    Text(DecibelsToolTipText));
    auto made = tools.MakeToolBar();
    return made ? Result<SharedPtr<ui::Element>>::Success(made.Value())
                : Result<SharedPtr<ui::Element>>::Failure(made.Error());
}

Result<void> AudioInspectorPanel::FillSourceMenu(ui::MenuBuilder& menu) noexcept {
    AudioInspectorSession* session = &args_.session;
    const auto source = [session](AudioInspectorSource value) noexcept -> ui::MenuAction {
        return {.execute = Delegate<void()>::CreateLambda(
                    [session, value]() noexcept { session->SetSource(value); }),
                .isChecked = Delegate<bool()>::CreateLambda(
                    [session, value]() noexcept { return session->Source() == value; }),
                .check = ui::MenuCheckKind::Radio};
    };
    menu.AddEntry(Text(SourceAutomaticText), source(AudioInspectorSource::Automatic));
    menu.AddEntry(Text(SourceTryoutText), source(AudioInspectorSource::Tryout));
    menu.AddEntry(Text(SourcePreviewText), source(AudioInspectorSource::Preview));
    return Result<void>::Success();
}

Result<void> AudioInspectorPanel::BuildDocks() noexcept {
    auto docks = SharedPtr<ui::DockManager>::TryMake(allocator_, allocator_);
    if (!docks) {
        return Result<void>::Failure(docks.Error());
    }

    auto playbacks = ui::MakeDockTabSpawner(allocator_, args_.shaper, PlaybacksTabText,
                                            SharedPtr<ui::Element>(playbacks_));
    if (!playbacks) {
        return Result<void>::Failure(playbacks.Error());
    }

    auto events = ui::MakeDockTabSpawner(allocator_, args_.shaper, EventsTabText,
                                         SharedPtr<ui::Element>(events_));
    if (!events) {
        return Result<void>::Failure(events.Error());
    }

    ui::DockManager& area = *docks.Value();
    area.SetTextShaper(args_.shaper);
    Result<void> ready =
        area.RegisterSpawner(AudioInspectorPlaybacksTab, Text(PlaybacksTabText), {},
                             ui::DockRole::Panel, true, true, Move(playbacks.Value()));
    if (ready) {
        ready = area.RegisterSpawner(AudioInspectorEventsTab, Text(EventsTabText), {},
                                     ui::DockRole::Panel, true, true, Move(events.Value()));
    }

    if (ready) {
        ready = area.OpenTab(AudioInspectorPlaybacksTab);
    }

    if (ready) {
        ready = area.DockAtEdge(AudioInspectorEventsTab, ui::DockSide::Bottom, EventsShare);
    }

    if (ready) {
        docks_ = Move(docks.Value());
    }

    return ready;
}

bool AudioInspectorPanel::IsShown() const noexcept {
    const ui::Application* app = ui::Application::Find(*this);
    return app != nullptr && app->GetRoot() && IsInputPathActive(*app->GetRoot(), false);
}

void AudioInspectorPanel::Refresh() noexcept {
    if (!docks_) {
        return;
    }

    playbacks_->Refresh(args_.session.IsLive());
    events_->Refresh();
    UpdateStatus();
}

void AudioInspectorPanel::UpdateStatus() noexcept {
    const bool live = args_.session.IsLive();
    Status status = Status::NoEngine;
    TextLiteral text = NoEngineText;
    switch (args_.session.Watched()) {
    case AudioInspectorSource::Tryout:
        status = live ? Status::Tryout : Status::TryoutEnded;
        text = live ? WatchingTryoutText : TryoutEndedText;
        break;
    case AudioInspectorSource::Preview:
        status = live ? Status::Preview : Status::PreviewEnded;
        text = live ? WatchingPreviewText : PreviewEndedText;
        break;
    case AudioInspectorSource::Automatic:
        break;
    }

    // 아무것도 보지 못한 채 끝난 엔진은 남긴 모습이 없다.
    if (!live && args_.session.Model().RowCount() == 0 &&
        args_.session.Model().Events().IsEmpty()) {
        status = Status::NoEngine;
        text = NoEngineText;
    }

    if (shownStatus_ != status) {
        shownStatus_ = status;
        (void)ui::BindPlainLabel(*status_, args_.shaper, text, ui::NormalFontSize);
    }
}

StringView AudioInspectorPanel::StatusText() const noexcept {
    return status_->GetText();
}

Vec2 AudioInspectorPanel::ComputeDesiredSize(float) const noexcept {
    return stack_ ? stack_->GetDesiredSize() : Vec2{};
}

Result<void> AudioInspectorPanel::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return stack_ ? stack_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {}, {}, {}))
                  : Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
