#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AudioInspectorPanel.h"

#include "AudioInspectorEventsView.h"
#include "AudioInspectorPlaybacksView.h"
#include "AudioInspectorPreferences.h"
#include "AudioInspectorValueTable.h"

#include <Core/Move.h>
#include <EngineAudio/AudioEngineSubsystem.h>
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
// 오른쪽 출력 탭의 몫이다.
constexpr float OutputShare = 0.3f;

constexpr TextLiteral PlaybacksTabText = Loc("AudioInspector.Tab.Playbacks", "Playbacks");
constexpr TextLiteral BusesTabText = Loc("AudioInspector.Tab.Buses", "Buses");
constexpr TextLiteral ModulationTabText = Loc("AudioInspector.Tab.Modulation", "Modulation");
constexpr TextLiteral DeviceTabText = Loc("AudioInspector.Tab.Device", "Device");
constexpr TextLiteral OutputTabText = Loc("AudioInspector.Tab.Output", "Output");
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
    : Element(allocator), allocator_(allocator), args_(args), buses_(allocator, args),
      modulation_(allocator, args), device_(allocator, args), output_(allocator) {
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
        built = BuildViews();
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

Result<void> AudioInspectorPanel::BuildViews() noexcept {
    Result<void> built = buses_.Initialize();
    if (built) {
        built = modulation_.Initialize();
    }

    if (built) {
        built = device_.Initialize();
    }

    if (built) {
        built = args_.session.Output().Prepare();
    }

    // Spectrogram을 보이지 않으므로 렌더러가 없어도 된다.
    return built ? output_.Initialize(args_.shaper, args_.session.Output().Analyzers(), nullptr)
                 : Move(built);
}

Result<void> AudioInspectorPanel::BuildDocks() noexcept {
    auto docks = SharedPtr<ui::DockManager>::TryMake(allocator_, allocator_);
    if (!docks) {
        return Result<void>::Failure(docks.Error());
    }

    ui::DockManager& area = *docks.Value();
    area.SetTextShaper(args_.shaper);
    const auto add = [&](StringView id, TextLiteral text,
                         SharedPtr<ui::Element> content) noexcept -> Result<void> {
        auto spawner = ui::MakeDockTabSpawner(allocator_, args_.shaper, text, Move(content));
        return spawner ? area.RegisterSpawner(id, Text(text), {}, ui::DockRole::Panel, true, true,
                                              Move(spawner.Value()))
                       : Result<void>::Failure(spawner.Error());
    };

    struct Tab {
        StringView id;
        TextLiteral text;
        SharedPtr<ui::Element> content;
    };

    // 가운데 묶음의 탭이다.
    const Tab tables[] = {
        {AudioInspectorPlaybacksTab, PlaybacksTabText, playbacks_},
        {AudioInspectorBusesTab, BusesTabText, buses_.Table()},
        {AudioInspectorModulationTab, ModulationTabText, modulation_.Root()},
        {AudioInspectorDeviceTab, DeviceTabText, device_.Table()},
    };
    Result<void> ready = Result<void>::Success();
    for (const Tab& tab : tables) {
        if (ready) {
            ready = add(tab.id, tab.text, tab.content);
        }

        if (ready) {
            ready = area.OpenTab(tab.id);
        }
    }

    if (ready) {
        ready = area.ActivateTab(AudioInspectorPlaybacksTab);
    }

    if (ready) {
        ready = add(AudioInspectorEventsTab, EventsTabText, events_);
    }

    if (ready) {
        ready = area.DockAtEdge(AudioInspectorEventsTab, ui::DockSide::Bottom, EventsShare);
    }

    if (ready) {
        ready = add(AudioInspectorOutputTab, OutputTabText, output_.Root());
    }

    if (ready) {
        ready = area.DockAtEdge(AudioInspectorOutputTab, ui::DockSide::Right, OutputShare);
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

AudioInspectorShown AudioInspectorPanel::Shown() const noexcept {
    const bool shown = docks_ && IsShown();
    return {.panel = shown,
            .buses = shown && docks_->IsActive(AudioInspectorBusesTab),
            .output = shown && docks_->IsActive(AudioInspectorOutputTab)};
}

void AudioInspectorPanel::Refresh() noexcept {
    if (!docks_) {
        return;
    }

    AudioInspectorSession& session = args_.session;
    if (watch_ != session.WatchCount()) {
        watch_ = session.WatchCount();
        ClearValues();
    }

    playbacks_->Refresh(session.IsLive());
    events_->Refresh();
    SetLive(session.IsLive());
    if (AudioEngineSubsystem* audio = session.Audio(); audio != nullptr) {
        if (docks_->IsActive(AudioInspectorBusesTab)) {
            buses_.Show(audio->BusMeters(), audio->SignalBusMeters(), session.Names());
        }

        if (docks_->IsActive(AudioInspectorModulationTab)) {
            modulation_.Refresh(*audio, session.Names());
        }

        if (docks_->IsActive(AudioInspectorDeviceTab)) {
            device_.Refresh(*audio);
        }
    }

    UpdateStatus();
}

void AudioInspectorPanel::UpdateOutput() noexcept {
    if (docks_ && docks_->IsActive(AudioInspectorOutputTab)) {
        output_.Update(args_.preferences.OutputAnalyzers());
    }
}

void AudioInspectorPanel::SetLive(bool live) noexcept {
    buses_.Table()->SetLive(live);
    modulation_.SetLive(live);
    device_.Table()->SetLive(live);
}

void AudioInspectorPanel::ClearValues() noexcept {
    buses_.Table()->Clear();
    modulation_.Clear();
    device_.Clear();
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
