#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AudioInspectorPlaybacksView.h"

#include "../EditorAudioLog.h"
#include "AudioInspectorPreferences.h"
#include "AudioInspectorSession.h"
#include "AudioInspectorTable.h"
#include "AudioInspectorText.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <Localization/Loc.h>
#include <PlatformWindow/Clipboard.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr float BarPadding = 4.0f;
constexpr float BarGap = 8.0f;
constexpr float StatesIconGap = 4.0f;
constexpr float IconColumnWidth = 48.0f;
constexpr float MinColumnWidth = 40.0f;

constexpr ui::VectorImageKey MuteIcon = ui::VectorImageKey::FromPath("AudioInspector/Mute");
constexpr ui::VectorImageKey SoloIcon = ui::VectorImageKey::FromPath("ControlMixEditor/Solo");

constexpr TextLiteral StatesText = Loc("AudioInspector.States", "States");
constexpr TextLiteral StatesToolTipText =
    Loc("AudioInspector.StatesToolTip", "Choose which states the table shows.");
constexpr TextLiteral ShowAllStatesText = Loc("AudioInspector.ShowAllStates", "Show All");
constexpr TextLiteral SearchHintText = Loc("AudioInspector.SearchHint", "Search Sounds");
constexpr TextLiteral NoPlaybacksText = Loc("AudioInspector.NoPlaybacks", "No sounds are playing.");
constexpr TextLiteral NoMatchesText =
    Loc("AudioInspector.NoMatches", "No sound matches the search and the chosen states.");
constexpr TextLiteral MuteText = Loc("AudioInspector.Mute", "Mute");
constexpr TextLiteral SoloText = Loc("AudioInspector.Solo", "Solo");
constexpr TextLiteral StopText = Loc("AudioInspector.Stop", "Stop");
constexpr TextLiteral EditAssetText = Loc("AudioInspector.EditAsset", "Edit Asset");
constexpr TextLiteral ShowInBrowserText =
    Loc("AudioInspector.ShowInAssetBrowser", "Show in Asset Browser");

// 열의 폭(남는 폭을 나누는 무게)과 처음에 보일지다.
struct ColumnLook {
    AudioInspectorColumn column;
    float weight = 1.0f;
    bool visible = true;
};

constexpr ColumnLook Columns[] = {{AudioInspectorColumn::Mute, 0.0f},
                                  {AudioInspectorColumn::Solo, 0.0f},
                                  {AudioInspectorColumn::Name, 2.4f},
                                  {AudioInspectorColumn::PlayOrder, 0.8f},
                                  {AudioInspectorColumn::State, 1.2f},
                                  {AudioInspectorColumn::Category, 1.2f},
                                  {AudioInspectorColumn::Priority, 0.7f},
                                  {AudioInspectorColumn::Distance, 0.8f},
                                  {AudioInspectorColumn::DistanceAttenuation, 1.4f},
                                  {AudioInspectorColumn::Amplitude, 1.3f},
                                  {AudioInspectorColumn::Volume, 0.8f},
                                  {AudioInspectorColumn::LowPass, 0.7f, false},
                                  {AudioInspectorColumn::HighPass, 0.7f, false},
                                  {AudioInspectorColumn::Pitch, 0.6f},
                                  {AudioInspectorColumn::Actor, 1.2f, false},
                                  {AudioInspectorColumn::Component, 1.2f, false}};
static_assert(sizeof(Columns) / sizeof(Columns[0]) == AudioInspectorColumnCount);

constexpr PlaybackActivity FilterActivities[] = {
    PlaybackActivity::Waiting, PlaybackActivity::Playing, PlaybackActivity::Voiceless,
    PlaybackActivity::Virtual, PlaybackActivity::Stopping};

constexpr bool IsIconColumn(AudioInspectorColumn column) noexcept {
    return column == AudioInspectorColumn::Mute || column == AudioInspectorColumn::Solo;
}

// 상태 칸이 보이는 글자를 가리키는 값이다.
int64 StateStamp(const AudioInspectorRow& row) noexcept {
    constexpr int64 EndedBase = 1000;
    return row.ended
               ? EndedBase + static_cast<int64>(row.reason)
               : static_cast<int64>(row.playback.activity) * 2 + (row.playback.paused ? 1 : 0);
}

ui::StackSlot BarSlot() noexcept {
    return {.before = BarPadding,
            .after = BarPadding,
            .crossBefore = BarPadding,
            .crossAfter = BarPadding};
}

} // namespace

// 테이블의 행 소스다. 키는 재생의 순번이다.
class AudioInspectorPlaybacksView::RowSource final : public ui::TableRowSource {
public:
    explicit RowSource(AudioInspectorPlaybacksView& view) noexcept : view_(view) {
    }

    uint32 RootCount() const noexcept override {
        return static_cast<uint32>(view_.session_.Model().VisibleCount());
    }

    uint64 RootKey(uint32 index) const noexcept override {
        return view_.session_.Model().VisibleRow(index).Key();
    }

    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override {
        auto row = SharedPtr<AudioInspectorTableRow>::TryMake(allocator, allocator, view_.shaper_,
                                                              view_.header_);
        if (!row) {
            return Result<SharedPtr<ui::Element>>::Failure(row.Error());
        }

        AudioInspectorPlaybacksView* view = &view_;
        auto ready = row.Value()->Initialize(AudioInspectorTableRow::IconHandler::CreateLambda(
            [view](uint64 key, usize column) noexcept { view->PressIcon(key, column); }));
        return ready ? Result<SharedPtr<ui::Element>>::Success(row.Value())
                     : Result<SharedPtr<ui::Element>>::Failure(ready.Error());
    }

    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override {
        auto& shown = ui::StaticElementCast<AudioInspectorTableRow>(row);
        shown.SetItem(item);
        view_.BindRow(shown);
        return Result<void>::Success();
    }

    void SetRowSelected(ui::Element& row, ui::TableItem, bool selected) noexcept override {
        ui::StaticElementCast<AudioInspectorTableRow>(row).SetSelected(selected);
    }

private:
    AudioInspectorPlaybacksView& view_;
};

AudioInspectorPlaybacksView::AudioInspectorPlaybacksView(
    Allocator& allocator, const AudioInspectorViewArgs& args) noexcept
    : Element(allocator), allocator_(allocator), session_(args.session),
      preferences_(args.preferences), shaper_(args.shaper), assets_(args.assets),
      kinds_(args.kinds), browsing_(args.browsing) {
}

AudioInspectorPlaybacksView::~AudioInspectorPlaybacksView() noexcept = default;

Result<void> AudioInspectorPlaybacksView::Initialize() noexcept {
    if (stack_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto menu = SharedPtr<ui::MenuAnchor>::TryMake(allocator_, allocator_);
    if (!stack || !menu) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    stack_ = stack.Value();
    rowMenu_ = menu.Value();
    rowMenu_->SetMenuFactory(
        ui::MenuAnchor::MenuFactory::CreateRaw(this, &AudioInspectorPlaybacksView::MakeRowMenu));
    Result<void> built = BuildBar(*stack_);
    if (built) {
        built = BuildTable(*stack_);
    }

    if (built) {
        built = TryAddChild(stack_);
    }

    if (built) {
        built = TryAddChild(rowMenu_);
    }

    if (built) {
        Refresh(session_.IsLive());
    }

    return built;
}

Result<void> AudioInspectorPlaybacksView::BuildBar(ui::VerticalStack& stack) noexcept {
    auto bar = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto states = SharedPtr<ui::MenuAnchor>::TryMake(allocator_, allocator_);
    auto content = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto label = ui::MakePlainLabel(allocator_, shaper_, StatesText, ui::NormalFontSize);
    auto search = SharedPtr<ui::SearchBox>::TryMake(
        allocator_, allocator_, shaper_,
        ui::Platform{.readClipboardText = &platform::ReadClipboardText,
                     .writeClipboardText = &platform::WriteClipboardText});
    if (!bar || !states || !content || !icon || !label || !search) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    states_ = states.Value();
    search_ = search.Value();
    icon.Value()->SetDesiredSize(ui::icons::Icon16);
    icon.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    label.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    Result<void> built = icon.Value()->SetStyleBrush(
        ui::StyleBrush::Svg(ui::icons::Filter, ui::icons::Icon16, ui::ThemeSlot::Foreground));
    if (built) {
        built =
            content.Value()->TryAddSlot(icon.Value(), {.alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = content.Value()->TryAddSlot(
            label.Value(), {.before = StatesIconGap, .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = states_->Construct({.content = content.Value(),
                                    .makeMenu = ui::MenuAnchor::MenuFactory::CreateRaw(
                                        this, &AudioInspectorPlaybacksView::MakeStateMenu)});
    }

    if (built) {
        built = states_->SetThemeStyle(ui::SimpleButtonStyleName, ui::SimpleButtonStyle);
    }

    if (built) {
        built = ui::SetTextToolTip(*states_, allocator_, shaper_, Text(StatesToolTipText));
    }

    if (built) {
        AudioInspectorPlaybacksView* self = this;
        built = search_->Initialize(
            {.hint = SearchHintText,
             .fontSize = ui::NormalFontSize,
             .onTextChanged = Delegate<void(StringView)>::CreateLambda(
                 [self](StringView text) noexcept { self->ApplySearch(text); })});
    }

    if (built) {
        built = bar.Value()->TryAddSlot(states_, {.alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = bar.Value()->TryAddSlot(search_, {.rule = ui::StackSizeRule::Fill,
                                                  .before = BarGap,
                                                  .alignment = ui::StackAlignment::Center});
    }

    return built ? stack.TryAddSlot(bar.Value(), BarSlot()) : Move(built);
}

Result<void> AudioInspectorPlaybacksView::BuildTable(ui::VerticalStack& stack) noexcept {
    auto header = SharedPtr<ui::HeaderRow>::TryMake(allocator_, allocator_, shaper_);
    auto source = SharedPtr<RowSource>::TryMake(allocator_, *this);
    auto hint = ui::MakePlainLabel(allocator_, shaper_, NoPlaybacksText, ui::NormalFontSize);
    if (!header || !source || !hint) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    header_ = header.Value();
    source_ = source.Value();
    hint_ = hint.Value();
    hint_->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::White25));
    hint_->SetVisibility(ui::Visibility::Collapsed);
    Result<void> built = header_->Initialize(ui::NormalFontSize);
    for (const ColumnLook& look : Columns) {
        if (!built) {
            return built;
        }

        const bool icon = IsIconColumn(look.column);
        const bool sorted = session_.Model().SortColumn() == look.column;
        auto added = header_->AddColumn(
            {.id = AudioInspectorColumnId(look.column),
             .label = AudioInspectorColumnText(look.column),
             .toolTip = AudioInspectorColumnToolTip(look.column),
             .sizing = icon ? ui::HeaderColumnSizing::Fixed : ui::HeaderColumnSizing::Fill,
             .width = icon ? IconColumnWidth : look.weight,
             .minWidth = icon ? 0.0f : MinColumnWidth,
             .sortable = !icon,
             .sortMode = !sorted                             ? ui::ColumnSortMode::None
                         : session_.Model().SortDescending() ? ui::ColumnSortMode::Descending
                                                             : ui::ColumnSortMode::Ascending,
             .hideable = look.column != AudioInspectorColumn::Name,
             .visible = look.visible});
        built = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    }

    if (!built) {
        return built;
    }

    header_->SetCanSelectColumns(true);
    auto list = SharedPtr<ui::ListView>::TryMake(allocator_, allocator_, source_.ToSharedRef());
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    list_ = list.Value();
    list_->SetSelectionMode(ui::ListSelectionMode::Multi);
    list_->SetHeaderRow(header_);
    LinkAudioInspectorColumns(*header_, *list_);
    AudioInspectorPlaybacksView* self = this;
    header_->SetOnSort(ui::HeaderRow::SortRequest::CreateLambda(
        [self](usize column, ui::ColumnSortMode mode) noexcept { self->ApplySort(column, mode); }));
    list_->SetOnSelectionChanged(
        Delegate<void(ui::SelectionCause)>::CreateLambda([self](ui::SelectionCause) noexcept {
            const Array<uint64> selected = self->SelectedPlaybacks();
            self->session_.SelectPlayback(selected.Size() == 1 ? selected[0] : 0);
        }));
    list_->SetOnItemDoubleClicked(Delegate<void(uint64)>::CreateLambda([self](uint64 key) noexcept {
        if (const AudioInspectorRow* row = self->session_.Model().Find(key); row != nullptr) {
            self->OpenAsset(row->playback.asset);
        }
    }));
    built = list_->SetRowHeight(AudioInspectorRowHeight);
    if (built) {
        built = stack.TryAddSlot(header_, {});
    }

    if (built) {
        built = stack.TryAddSlot(hint_, BarSlot());
    }

    return built ? stack.TryAddSlot(list_, ui::Fill(1)) : Move(built);
}

void AudioInspectorPlaybacksView::Refresh(bool live) noexcept {
    if (!list_) {
        return;
    }

    live_ = live;
    const AudioInspectorModel& model = session_.Model();
    const auto count = static_cast<uint32>(model.VisibleCount());
    RefreshAudioInspectorList(*list_, count);
    RefreshRows();
    if (count != 0) {
        hint_->SetVisibility(ui::Visibility::Collapsed);
        return;
    }

    const bool filtered = model.RowCount() != 0;
    if (filtered != hintForFilter_) {
        hintForFilter_ = filtered;
        (void)ui::BindPlainLabel(*hint_, shaper_, filtered ? NoMatchesText : NoPlaybacksText,
                                 ui::NormalFontSize);
    }

    hint_->SetVisibility(ui::Visibility::HitTestInvisible);
}

void AudioInspectorPlaybacksView::RefreshRows() noexcept {
    ForEachAudioInspectorRow(*list_,
                             Delegate<void(AudioInspectorTableRow&)>::CreateLambda(
                                 [this](AudioInspectorTableRow& row) noexcept { BindRow(row); }));
}

void AudioInspectorPlaybacksView::BindRow(AudioInspectorTableRow& row) noexcept {
    // 사라진 줄의 행은 다음 배치가 거둔다.
    const AudioInspectorRow* playback = session_.Model().Find(row.Key());
    if (playback == nullptr) {
        return;
    }

    const AssetId sound = playback->playback.asset;
    row.SetFaded(playback->ended || !live_);
    row.SetIcon(static_cast<usize>(AudioInspectorColumn::Mute), MuteIcon,
                IsAudition(Audition::Mute, sound));
    row.SetIcon(static_cast<usize>(AudioInspectorColumn::Solo), SoloIcon,
                IsAudition(Audition::Solo, sound));
    for (const ColumnLook& look : Columns) {
        if (IsIconColumn(look.column)) {
            continue;
        }

        if (auto bound = BindCell(row, *playback, look.column); !bound) {
            Log::Warning(LogEditorAudio,
                         "The Audio Inspector could not show {Column} of playback {Playback} "
                         "({Error})",
                         AudioInspectorColumnId(look.column), row.Key(),
                         ErrorCodeName(bound.Error()));
        }
    }
}

Result<void> AudioInspectorPlaybacksView::BindCell(AudioInspectorTableRow& row,
                                                   const AudioInspectorRow& playback,
                                                   AudioInspectorColumn column) noexcept {
    const auto cell = static_cast<usize>(column);
    switch (column) {
    case AudioInspectorColumn::Name:
        return row.SetText(cell, playback.name.View());
    case AudioInspectorColumn::Category:
        return row.SetText(cell, playback.category.View());
    case AudioInspectorColumn::Actor:
        return row.SetText(cell, playback.actor.View());
    case AudioInspectorColumn::Component:
        return row.SetText(cell, playback.component.View());
    case AudioInspectorColumn::State: {
        const int64 stamp = StateStamp(playback);
        if (row.Shows(cell, stamp)) {
            return Result<void>::Success();
        }

        return row.SetValue(cell, stamp,
                            playback.ended ? PlaybackEndReasonText(playback.reason)
                                           : AudioInspectorStateText(playback));
    }
    default:
        break;
    }

    const bool decibels = preferences_.Values().showDecibels;
    const Optional<int64> value = AudioInspectorCellValue(playback, column, decibels);
    // dB와 선형은 같은 수라도 글자가 다르다.
    const Optional<int64> stamp =
        value ? Optional<int64>(*value * 2 + (decibels ? 1 : 0)) : Optional<int64>();
    if (row.Shows(cell, stamp)) {
        return Result<void>::Success();
    }

    return value ? row.SetValue(cell, *stamp, AudioInspectorCellText(column, *value, decibels))
                 : row.ClearValue(cell);
}

void AudioInspectorPlaybacksView::ApplySort(usize column, ui::ColumnSortMode mode) noexcept {
    // 테이블은 늘 한 열로 정렬한다.
    const bool descending = mode == ui::ColumnSortMode::Descending;
    const ui::ColumnSortMode shown =
        descending ? ui::ColumnSortMode::Descending : ui::ColumnSortMode::Ascending;
    session_.Model().SetSort(static_cast<AudioInspectorColumn>(column), descending);
    for (usize at = 0; at < header_->ColumnCount(); ++at) {
        (void)header_->SetSortMode(at, at == column ? shown : ui::ColumnSortMode::None);
    }

    Refresh(live_);
}

void AudioInspectorPlaybacksView::ApplySearch(StringView text) noexcept {
    // 다 쓰지 않은 식은 틀린 식이다. 그동안은 맞는 줄이 없다고 보인다.
    (void)session_.Model().SetFilter(text);
    Refresh(live_);
}

bool AudioInspectorPlaybacksView::IsAudition(Audition what, AssetId sound) const noexcept {
    return what == Audition::Mute ? session_.IsMuted(sound) : session_.IsSolo(sound);
}

void AudioInspectorPlaybacksView::SetAudition(Audition what, AssetId sound, bool on) noexcept {
    auto set = what == Audition::Mute ? session_.SetMuted(sound, on) : session_.SetSolo(sound, on);
    if (!set) {
        Log::Warning(LogEditorAudio,
                     "The {Command} of sound {Sound} could not be changed ({Error})",
                     what == Audition::Mute ? StringView("mute") : StringView("solo"), sound,
                     ErrorCodeName(set.Error()));
    }
}

void AudioInspectorPlaybacksView::PressIcon(uint64 key, usize column) noexcept {
    const AudioInspectorRow* row = session_.Model().Find(key);
    if (row == nullptr || !live_) {
        return;
    }

    const Audition what = static_cast<AudioInspectorColumn>(column) == AudioInspectorColumn::Mute
                              ? Audition::Mute
                              : Audition::Solo;
    const AssetId sound = row->playback.asset;
    SetAudition(what, sound, !IsAudition(what, sound));
    RefreshRows();
}

Array<uint64> AudioInspectorPlaybacksView::SelectedPlaybacks() const noexcept {
    Array<uint64> keys(allocator_);
    for (const uint64 key : list_->SelectedKeys()) {
        if (session_.Model().Find(key) != nullptr) {
            (void)keys.TryPushBack(key);
        }
    }

    return keys;
}

bool AudioInspectorPlaybacksView::HasSelection() const noexcept {
    return !SelectedPlaybacks().IsEmpty();
}

bool AudioInspectorPlaybacksView::AreAllSelected(Audition what) const noexcept {
    const Array<uint64> keys = SelectedPlaybacks();
    for (const uint64 key : keys) {
        if (!IsAudition(what, session_.Model().Find(key)->playback.asset)) {
            return false;
        }
    }

    return !keys.IsEmpty();
}

void AudioInspectorPlaybacksView::ToggleSelected(Audition what) noexcept {
    const bool on = !AreAllSelected(what);
    for (const uint64 key : SelectedPlaybacks()) {
        SetAudition(what, session_.Model().Find(key)->playback.asset, on);
    }

    RefreshRows();
}

void AudioInspectorPlaybacksView::ToggleSelectedMute() noexcept {
    ToggleSelected(Audition::Mute);
}

void AudioInspectorPlaybacksView::ToggleSelectedSolo() noexcept {
    ToggleSelected(Audition::Solo);
}

bool AudioInspectorPlaybacksView::CanStopSelected() const noexcept {
    if (!session_.IsLive()) {
        return false;
    }

    for (const uint64 key : SelectedPlaybacks()) {
        if (!session_.Model().Find(key)->ended) {
            return true;
        }
    }

    return false;
}

void AudioInspectorPlaybacksView::StopSelected() noexcept {
    for (const uint64 key : SelectedPlaybacks()) {
        if (session_.Model().Find(key)->ended) {
            continue;
        }

        if (auto stopped = session_.Stop(key); !stopped) {
            Log::Warning(LogEditorAudio, "Playback {Playback} could not be stopped ({Error})", key,
                         ErrorCodeName(stopped.Error()));
        }
    }
}

AssetId AudioInspectorPlaybacksView::SelectedAsset() const noexcept {
    const Array<uint64> keys = SelectedPlaybacks();
    return keys.IsEmpty() ? AssetId{}
                          : session_.Model().Find(keys[keys.Size() - 1])->playback.asset;
}

bool AudioInspectorPlaybacksView::CanOpen(AssetId asset) const noexcept {
    if (asset.IsNull() || assets_ == nullptr || !assets_->IsOpen() || kinds_ == nullptr) {
        return false;
    }

    const AssetIndex* index = assets_->Packages().Index();
    auto entry = index != nullptr ? index->FindById(asset)
                                  : Result<const AssetIndexEntry*>::Failure(ErrorCode::NotFound);
    return entry && kinds_->CanOpen(entry.Value()->type);
}

void AudioInspectorPlaybacksView::OpenAsset(AssetId asset) noexcept {
    if (!CanOpen(asset)) {
        return;
    }

    // 여는 동안 색인이 바뀔 수 있어 종류를 먼저 옮겨 적는다.
    const TypeId type = assets_->Packages().Index()->FindById(asset).Value()->type;
    if (auto opened = kinds_->Open(type, asset); !opened) {
        Log::Error(LogEditorAudio, "Sound {Sound} could not be opened ({Error})", asset,
                   ErrorCodeName(opened.Error()));
    }
}

void AudioInspectorPlaybacksView::ShowSelectedAssets() noexcept {
    Array<AssetId> sounds(allocator_);
    for (const uint64 key : SelectedPlaybacks()) {
        const AssetId sound = session_.Model().Find(key)->playback.asset;
        if (!sound.IsNull() && !sounds.Contains(sound)) {
            (void)sounds.TryPushBack(sound);
        }
    }

    if (auto shown = browsing_->ShowAssets(sounds.View()); !shown) {
        Log::Warning(LogEditorAudio, "The sounds could not be shown in the Asset Browser ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

Result<SharedPtr<ui::Element>> AudioInspectorPlaybacksView::MakeRowMenu() noexcept {
    auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, *rowMenu_);
    if (!context) {
        return Result<SharedPtr<ui::Element>>::Failure(context.Error());
    }

    AudioInspectorPlaybacksView* self = this;
    ui::MenuBuilder menu(context.Value(), rowMenu_.Get());
    const auto audition = [self](Audition what) noexcept -> ui::MenuAction {
        return {.execute = Delegate<void()>::CreateLambda(
                    [self, what]() noexcept { self->ToggleSelected(what); }),
                .canExecute = Delegate<bool()>::CreateLambda([self]() noexcept {
                    return self->session_.IsLive() && !self->SelectedAsset().IsNull();
                }),
                .isChecked = Delegate<bool()>::CreateLambda(
                    [self, what]() noexcept { return self->AreAllSelected(what); }),
                .check = ui::MenuCheckKind::Check};
    };
    menu.AddEntry(Text(MuteText), audition(Audition::Mute));
    menu.AddEntry(Text(SoloText), audition(Audition::Solo));
    menu.AddEntry(Text(StopText), {.execute = Delegate<void()>::CreateLambda(
                                       [self]() noexcept { self->StopSelected(); }),
                                   .canExecute = Delegate<bool()>::CreateLambda(
                                       [self]() noexcept { return self->CanStopSelected(); })});
    menu.AddSeparator();
    menu.AddEntry(Text(EditAssetText),
                  {.execute = Delegate<void()>::CreateLambda(
                       [self]() noexcept { self->OpenAsset(self->SelectedAsset()); }),
                   .canExecute = Delegate<bool()>::CreateLambda(
                       [self]() noexcept { return self->CanOpen(self->SelectedAsset()); })});
    menu.AddEntry(Text(ShowInBrowserText),
                  {.execute = Delegate<void()>::CreateLambda(
                       [self]() noexcept { self->ShowSelectedAssets(); }),
                   .canExecute = Delegate<bool()>::CreateLambda([self]() noexcept {
                       return self->browsing_ != nullptr && !self->SelectedAsset().IsNull();
                   })});
    auto panel = menu.MakePanel();
    return panel ? Result<SharedPtr<ui::Element>>::Success(panel.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(panel.Error());
}

Result<SharedPtr<ui::Element>> AudioInspectorPlaybacksView::MakeStateMenu() noexcept {
    auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, *states_);
    if (!context) {
        return Result<SharedPtr<ui::Element>>::Failure(context.Error());
    }

    AudioInspectorPlaybacksView* self = this;
    ui::MenuBuilder menu(context.Value(), states_.Get());
    const auto state = [self](uint32 bit) noexcept -> ui::MenuAction {
        return {.execute = Delegate<void()>::CreateLambda([self, bit]() noexcept {
                    AudioInspectorModel& model = self->session_.Model();
                    model.SetStates(model.States() ^ bit);
                    self->Refresh(self->live_);
                }),
                .isChecked = Delegate<bool()>::CreateLambda([self, bit]() noexcept {
                    return (self->session_.Model().States() & bit) != 0;
                }),
                .check = ui::MenuCheckKind::Check};
    };
    for (const PlaybackActivity activity : FilterActivities) {
        menu.AddEntry(Text(PlaybackActivityText(activity)),
                      state(AudioInspectorStateBit(activity)));
    }

    menu.AddEntry(Text(AudioInspectorEndedText()), state(AudioInspectorEndedState));
    menu.AddSeparator();
    menu.AddEntry(Text(ShowAllStatesText),
                  {.execute = Delegate<void()>::CreateLambda([self]() noexcept {
                       self->session_.Model().SetStates(AudioInspectorAllStates);
                       self->Refresh(self->live_);
                   }),
                   .canExecute = Delegate<bool()>::CreateLambda([self]() noexcept {
                       return self->session_.Model().States() != AudioInspectorAllStates;
                   })});
    auto panel = menu.MakePanel();
    return panel ? Result<SharedPtr<ui::Element>>::Success(panel.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(panel.Error());
}

AudioInspectorTableRow* AudioInspectorPlaybacksView::FindShownRow(uint64 key) const noexcept {
    for (usize at = 0; at < list_->ChildCount(); ++at) {
        auto* row = ui::ElementCast<AudioInspectorTableRow>(list_->ChildAt(at));
        if (row != nullptr && row->Key() == key) {
            return row;
        }
    }

    return nullptr;
}

bool AudioInspectorPlaybacksView::IsHintShown() const noexcept {
    return hint_->GetVisibility() != ui::Visibility::Collapsed;
}

Vec2 AudioInspectorPlaybacksView::ComputeDesiredSize(float) const noexcept {
    return stack_ ? stack_->GetDesiredSize() : Vec2{};
}

Result<void> AudioInspectorPlaybacksView::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!stack_) {
        return Result<void>::Success();
    }

    auto arranged = stack_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {}, {}, {}));
    return arranged ? rowMenu_->ArrangeIfNeeded(geometry.MakeChild({}, {}, {}, {}))
                    : Move(arranged);
}

ui::KeyReply AudioInspectorPlaybacksView::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    if (key.input.type == input::InputEventType::KeyDown && key.input.key == input::Key::Enter &&
        !key.chord.control && !key.chord.alt && CanOpen(SelectedAsset())) {
        OpenAsset(SelectedAsset());
        return ui::KeyReply::Handled();
    }

    return Element::OnKeyEvent(key);
}

ui::PointerReply
AudioInspectorPlaybacksView::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    // 목록 위에서 오른쪽 단추를 놓으면 줄의 메뉴다. 고르지 않은 줄이면 그것만 고른다.
    if (!list_ || event.button != input::MouseButton::Right ||
        event.type != ui::PointerEventType::Up || !list_->GetGeometry().Contains(event.position)) {
        return Element::OnPointerEvent(event);
    }

    const uint64 key = AudioInspectorKeyAt(*list_, event.position);
    if (key == 0) {
        return Element::OnPointerEvent(event);
    }

    if (!list_->IsSelected(key)) {
        list_->ClearSelection();
        (void)list_->SetItemSelection(key, true);
    }

    ui::AffineTransform2D inverse;
    if (GetGeometry().render.TryInverse(inverse)) {
        auto opened =
            rowMenu_->OpenAt(inverse.Apply(event.position), event.userId, ui::FocusCause::Pointer);
        if (!opened) {
            Log::Warning(LogEditorAudio, "The Audio Inspector menu could not open ({Error})",
                         ErrorCodeName(opened.Error()));
        }
    }

    return {.handled = true};
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
