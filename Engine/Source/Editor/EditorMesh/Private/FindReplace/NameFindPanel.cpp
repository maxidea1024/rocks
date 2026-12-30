#include "NameFindPanel.h"

#include "../EditorMeshLog.h"
#include "../MeshNotice.h"
#include "NameFindList.h"

#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Inspector/InspectorAssetEntryBox.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SuggestionTextBox.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Popups/TextToolTip.h>

namespace rocks::editor {

namespace name_find_panel_file {

namespace {

constexpr TextLiteral KindLabel = Loc("NameFind.Kind", "Find:");
constexpr TextLiteral RefreshText = Loc("NameFind.Refresh", "Refresh");
constexpr TextLiteral RefreshToolTip = Loc("NameFind.RefreshToolTip", "Refresh search results.");
constexpr TextLiteral MatchCaseText = Loc("NameFind.MatchCase", "Match Case");
constexpr TextLiteral MatchCaseToolTip =
    Loc("NameFind.MatchCaseToolTip", "Whether to match case when searching.");
constexpr TextLiteral WholeWordText = Loc("NameFind.WholeWord", "Match Whole Word");
constexpr TextLiteral WholeWordToolTip =
    Loc("NameFind.WholeWordToolTip",
        "Whether to match the whole word or just part of the word when searching.");
constexpr TextLiteral SkeletonText = Loc("NameFind.Skeleton", "Skeleton");
constexpr TextLiteral SkeletonToolTip =
    Loc("NameFind.SkeletonToolTip", "Choose a Skeleton asset to filter results by.");
constexpr TextLiteral MorphsText = Loc("NameFind.MorphTargets", "Morph Targets");
constexpr TextLiteral MorphsToolTip =
    Loc("NameFind.MorphTargetsToolTip",
        "Whether to search morph targets in skeletal meshes while searching for curves.");
constexpr TextLiteral MaterialsText = Loc("NameFind.Materials", "Materials");
constexpr TextLiteral MaterialsToolTip =
    Loc("NameFind.MaterialsToolTip",
        "Whether to search material parameters in skeletal meshes while searching for curves.");
constexpr TextLiteral FindText = Loc("NameFind.Find", "Find");
constexpr TextLiteral ReplaceText = Loc("NameFind.Replace", "Replace With");

// AnimationNameKind의 차례다. options는 콤보가 고른 것을 가리는 값이다.
constexpr TextLiteral KindTexts[] = {
    Loc("NameFind.Kind.Curves", "Curves"),
    Loc("NameFind.Kind.Notifies", "Notifies"),
    Loc("NameFind.Kind.SyncMarkers", "Sync Markers"),
};
constexpr StringView KindOptions[] = {"Curves", "Notifies", "SyncMarkers"};
static_assert(static_cast<usize>(AnimationNameKind::Curve) == 0 &&
              static_cast<usize>(AnimationNameKind::Notify) == 1 &&
              static_cast<usize>(AnimationNameKind::SyncMarker) == 2 &&
              AnimationNameKindCount == 3);

constexpr ui::VectorImageKey MatchCaseIcon = ui::VectorImageKey::FromPath("MeshEditor/MatchCase");
constexpr ui::VectorImageKey WholeWordIcon =
    ui::VectorImageKey::FromPath("MeshEditor/MatchWholeWord");
constexpr ui::VectorImageKey MorphsIcon =
    ui::VectorImageKey::FromPath("MeshEditor/CurveMorphTarget");
constexpr ui::VectorImageKey MaterialsIcon =
    ui::VectorImageKey::FromPath("MeshEditor/CurveMaterial");

// 단추 하나의 글이다.
struct ButtonText {
    TextLiteral label;
    TextLiteral toolTip;
};

// ButtonIndex의 차례이고 화면의 차례다(UE).
constexpr NameFindPanel::Action ButtonActions[] = {
    {.remove = true}, {.remove = true, .all = true}, {}, {.all = true}};
constexpr ButtonText ButtonTexts[] = {
    {Loc("NameFind.Remove", "Remove"), Loc("NameFind.RemoveToolTip", "Remove selected items")},
    {Loc("NameFind.RemoveAll", "Remove All"),
     Loc("NameFind.RemoveAllToolTip", "Remove all matching items")},
    {Loc("NameFind.ReplaceSelected", "Replace"),
     Loc("NameFind.ReplaceSelectedToolTip", "Replace selected items")},
    {Loc("NameFind.ReplaceAll", "Replace All"),
     Loc("NameFind.ReplaceAllToolTip", "Replace all matching items")},
};

constexpr usize ButtonIndex(NameFindPanel::Action action) noexcept {
    return (action.remove ? 0u : 2u) + (action.all ? 1u : 0u);
}

constexpr TextLiteral ReplaceFailedText =
    Loc("NameFind.ReplaceFailed",
        "{Names, plural, one {# name} other {# names}} in {Assets, plural, one {# asset} other {# "
        "assets}} could not be replaced.");
constexpr TextLiteral RemoveFailedText =
    Loc("NameFind.RemoveFailed",
        "{Names, plural, one {# name} other {# names}} in {Assets, plural, one {# asset} other {# "
        "assets}} could not be removed.");
constexpr TextLiteral EditFailedText =
    Loc("NameFind.EditFailed", "The names could not be changed.");

constexpr float BoxGap = 4.0f;
constexpr float SkeletonBoxWidth = 260.0f;

void WarnPanel(const Result<void>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogEditorMesh, "The Find/Replace tab could not {Action}: {Error}", action,
                     ErrorCodeName(result.Error()));
    }
}

} // namespace

} // namespace name_find_panel_file

using namespace name_find_panel_file;

NameFindPanel::NameFindPanel(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator) {
}

NameFindPanel::~NameFindPanel() noexcept = default;

Result<void> NameFindPanel::Initialize(Args&& args) noexcept {
    if (column_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.state || !args.ui.shaper || !args.replacer) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    args_ = Move(args);
    connected_ = true;
    auto list = SharedPtr<NameFindList>::TryMake(allocator_, allocator_,
                                                 NameFindList::Args{.state = args_.state,
                                                                    .kinds = args_.ui.assets.kinds,
                                                                    .shaper = args_.ui.shaper});
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    list_ = Move(list.Value());
    auto ready = list_->Initialize();
    if (ready) {
        ready = BuildTools();
    }

    if (ready) {
        auto find = MakeTextBox(Field::Find);
        auto replace = MakeTextBox(Field::Replace);
        if (!find || !replace) {
            return Result<void>::Failure(!find ? find.Error() : replace.Error());
        }

        findBox_ = Move(find.Value());
        replaceBox_ = Move(replace.Value());
        ready = BuildButtons();
    }

    if (ready) {
        ready = BuildColumn();
    }

    if (ready) {
        // 보이는 동안 프레임마다 묻는다. 다시 찾는 것은 배치가 한다.
        ready = BindEnabled(Delegate<bool()>::CreateLambda([this]() noexcept {
            if (connected_ && !running_) {
                ReadTextBoxes();
                if (args_.state->IsStale()) {
                    InvalidateArrangement();
                }
            }

            return true;
        }));
    }

    return ready;
}

void NameFindPanel::Disconnect() noexcept {
    connected_ = false;
    if (list_) {
        list_->Disconnect();
    }
}

Result<void> NameFindPanel::Find(AnimationNameKind kind, StringView text) noexcept {
    if (!connected_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    ReadTextBoxes();
    args_.state->SetKind(kind);
    auto set = args_.state->SetFind(text);
    ShowSettings();
    return set;
}

Result<void> NameFindPanel::FindUses(const NameUse& use) noexcept {
    auto found = Find(use.kind, use.name);
    if (found) {
        args_.state->SetWholeWord(true);
        if (use.kind == AnimationNameKind::Curve) {
            args_.state->SetMorphTargets(use.morphTargets);
            args_.state->SetMaterials(use.materials);
        }
    }

    return found;
}

void NameFindPanel::ShowKind(AnimationNameKind kind) noexcept {
    if (connected_) {
        SetKind(kind);
    }
}

// ---- 도구 줄 ----

Result<void> NameFindPanel::BuildTools() noexcept {
    ui::ToolBarBuilder bar(allocator_, args_.ui.shaper, {}, ui::ToolBarKind::Slim);
    bar.SetLabelVisibility(true);
    bar.AddWidget(Text(KindLabel), ui::ToolBarWidgetFactory::CreateLambda(
                                       [this](Allocator&) noexcept { return MakeKindCombo(); }));
    bar.AddSeparator();
    bar.AddButton(Text(RefreshText), ui::icons::Search,
                  {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
                       if (connected_) {
                           ReadTextBoxes();
                           args_.state->Refresh();
                       }
                   })},
                  Text(RefreshToolTip));
    bar.AddSeparator();
    const auto toggle = [this, &bar](const TextLiteral& label, const TextLiteral& toolTip,
                                     ui::VectorImageKey icon, bool NameFindSettings::* field,
                                     void (NameFindState::*set)(bool) noexcept,
                                     bool curvesOnly) noexcept {
        Delegate<bool()> isVisible;
        if (curvesOnly) {
            isVisible = Delegate<bool()>::CreateLambda(
                [this]() noexcept { return args_.state->Kind() == AnimationNameKind::Curve; });
        }

        bar.AddToggle(Text(label), icon, Delegate<bool()>::CreateLambda([this, field]() noexcept {
                          return args_.state->Settings().*field;
                      }),
                      Delegate<void(bool)>::CreateLambda([this, set](bool on) noexcept {
                          ReadTextBoxes();
                          (args_.state.Get()->*set)(on);
                          ShowReplaceProblem();
                      }),
                      Text(toolTip), Move(isVisible));
    };
    toggle(MatchCaseText, MatchCaseToolTip, MatchCaseIcon, &NameFindSettings::matchCase,
           &NameFindState::SetMatchCase, false);
    toggle(WholeWordText, WholeWordToolTip, WholeWordIcon, &NameFindSettings::wholeWord,
           &NameFindState::SetWholeWord, false);
    bar.AddWidget(Text(SkeletonText),
                  ui::ToolBarWidgetFactory::CreateLambda(
                      [this](Allocator&) noexcept { return MakeSkeletonBox(); }));
    toggle(MorphsText, MorphsToolTip, MorphsIcon, &NameFindSettings::morphTargets,
           &NameFindState::SetMorphTargets, true);
    toggle(MaterialsText, MaterialsToolTip, MaterialsIcon, &NameFindSettings::materials,
           &NameFindState::SetMaterials, true);
    auto made = bar.MakeToolBar();
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    tools_ = Move(made.Value());
    return Result<void>::Success();
}

Result<SharedPtr<ui::Element>> NameFindPanel::MakeKindCombo() noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    auto combo = SharedPtr<ui::TextComboBox>::TryMake(allocator_, allocator_, args_.ui.shaper);
    if (!combo) {
        return ElementResult::Failure(combo.Error());
    }

    auto ready = combo.Value()->Initialize(
        {.options = Span<const StringView>(KindOptions),
         .selected = static_cast<int32>(args_.state->Kind()),
         .onSelectionChanged = ui::TextComboBox::SelectionHandler::CreateLambda(
             [this](int32 index, StringView, ui::SelectionCause) noexcept {
                 if (index >= 0) {
                     SetKind(static_cast<AnimationNameKind>(index));
                 }
             }),
         .labelFor = ui::TextComboBox::LabelFactory::CreateLambda(
             [](usize index) noexcept { return Text(KindTexts[index]); })});
    if (!ready) {
        return ElementResult::Failure(ready.Error());
    }

    if (!kindCombo_) {
        kindCombo_ = combo.Value();
    }

    return ElementResult::Success(combo.Value());
}

Result<SharedPtr<ui::Element>> NameFindPanel::MakeSkeletonBox() noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    auto box = InspectorAssetEntryBox::Make(
        allocator_, args_.ui,
        {.allowedType = ObjectTypeIdOf<Skeleton>(),
         .current = Delegate<AssetId()>::CreateLambda(
             [this]() noexcept { return args_.state->Settings().skeleton; }),
         .onChanged = Delegate<void(AssetId)>::CreateLambda([this](AssetId skeleton) noexcept {
             args_.state->SetSkeleton(skeleton);
             ShowSkeleton();
         }),
         .enabled = Delegate<bool()>::CreateLambda([this]() noexcept { return connected_; })});
    auto sized = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    if (!box || !sized) {
        return ElementResult::Failure(!box ? box.Error() : sized.Error());
    }

    // 고른 이름의 길이에 따라 도구 줄이 움직이지 않게 폭을 정한다.
    auto ready = sized.Value()->SetWidthOverride(SkeletonBoxWidth);
    if (ready) {
        ready = sized.Value()->TryAddChild(box.Value());
    }

    if (ready) {
        ready =
            ui::SetTextToolTip(*sized.Value(), allocator_, args_.ui.shaper, Text(SkeletonToolTip));
    }

    if (!ready) {
        return ElementResult::Failure(ready.Error());
    }

    if (!skeletonBox_) {
        skeletonBox_ = box.Value();
    } else {
        menuSkeletonBox_ = WeakPtr<InspectorAssetEntryBox>(box.Value());
    }

    return ElementResult::Success(sized.Value());
}

void NameFindPanel::SetKind(AnimationNameKind kind) noexcept {
    if (args_.state->Kind() != kind) {
        ReadTextBoxes();
        args_.state->SetKind(kind);
        ShowSettings();
    }
}

void NameFindPanel::ShowSettings() noexcept {
    const NameFindSettings& settings = args_.state->Settings();
    WarnPanel(kindCombo_->Select(static_cast<int32>(args_.state->Kind())), "show its kind");
    ShowSkeleton();
    WarnPanel(findBox_->SetText(settings.find.View()), "show the text to find");
    WarnPanel(replaceBox_->SetText(settings.replace.View()), "show the text to replace with");
    ShowReplaceProblem();
}

void NameFindPanel::ShowSkeleton() noexcept {
    WarnPanel(skeletonBox_->Refresh(), "show its skeleton");
    if (const SharedPtr<InspectorAssetEntryBox> box = menuSkeletonBox_.Lock()) {
        WarnPanel(box->Refresh(), "show its skeleton in the menu");
    }
}

// ---- 글 칸 ----

Result<SharedPtr<ui::SuggestionTextBox>> NameFindPanel::MakeTextBox(Field field) noexcept {
    using BoxResult = Result<SharedPtr<ui::SuggestionTextBox>>;
    auto box = SharedPtr<ui::SuggestionTextBox>::TryMake(allocator_, allocator_, args_.ui.shaper,
                                                         args_.ui.platform);
    if (!box) {
        return BoxResult::Failure(box.Error());
    }

    const NameFindSettings& settings = args_.state->Settings();
    auto ready = box.Value()->Initialize(
        {.text = field == Field::Find ? settings.find.View() : settings.replace.View(),
         .commitOnSuggestionSelected = true,
         .onShowingSuggestions = ui::SuggestionTextBox::SuggestionFactory::CreateLambda(
             [this](StringView text, Array<String>& out) noexcept { Suggest(text, out); }),
         .onShowingHistory = ui::SuggestionTextBox::HistoryFactory::CreateLambda(
             [this](Array<String>& out) noexcept { Suggest({}, out); }),
         .onTextChanged = Delegate<void(StringView)>::CreateLambda([this](StringView) noexcept {
             ReadTextBoxes();
             ShowReplaceProblem();
         }),
         .onTextCommitted = ui::SuggestionTextBox::CommitHandler::CreateLambda(
             [this](StringView, ui::TextCommitReason) noexcept {
                 ReadTextBoxes();
                 ShowReplaceProblem();
             })});
    const TextLiteral& label = field == Field::Find ? FindText : ReplaceText;
    if (ready) {
        ready = box.Value()->Box()->Editor().SetHintText(Text(label));
    }

    if (ready) {
        ready = ui::SetTextToolTip(*box.Value(), allocator_, args_.ui.shaper, Text(label));
    }

    return ready ? BoxResult::Success(Move(box.Value())) : BoxResult::Failure(ready.Error());
}

void NameFindPanel::ReadTextBoxes() noexcept {
    // 짓는 동안에는 칸이 하나뿐일 수 있다.
    if (findBox_ && replaceBox_) {
        WarnPanel(args_.state->SetFind(findBox_->GetText()), "keep the text to find");
        WarnPanel(args_.state->SetReplace(replaceBox_->GetText()), "keep the text to replace with");
    }
}

void NameFindPanel::Suggest(StringView text, Array<String>& out) noexcept {
    if (connected_) {
        WarnPanel(args_.state->Suggest(text, out), "suggest names");
    }
}

void NameFindPanel::ShowReplaceProblem() noexcept {
    ui::EditableTextBox& box = *replaceBox_->Box();
    const Text problem = args_.state->ReplaceProblem();
    if (box.HasError() || !problem.IsEmpty()) {
        WarnPanel(box.SetError(problem), "show why a name cannot be used");
    }
}

// ---- 바꾸기와 지우기 ----

Result<void> NameFindPanel::BuildButtons() noexcept {
    auto row =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    if (!row) {
        return Result<void>::Failure(row.Error());
    }

    for (usize index = 0; index < sizeof(ButtonActions) / sizeof(ButtonActions[0]); ++index) {
        const Action action = ButtonActions[index];
        auto button = SharedPtr<ui::ActionButton>::TryMake(allocator_, allocator_, args_.ui.shaper);
        if (!button) {
            return Result<void>::Failure(button.Error());
        }

        auto ready = button.Value()->Initialize({.text = Text(ButtonTexts[index].label),
                                                 .onClicked = Delegate<void()>::CreateLambda(
                                                     [this, action]() noexcept { Run(action); })});
        if (ready) {
            ready = ui::SetTextToolTip(*button.Value(), allocator_, args_.ui.shaper,
                                       Text(ButtonTexts[index].toolTip));
        }

        if (ready) {
            ready = button.Value()->BindEnabled(Delegate<bool()>::CreateLambda(
                [this, action]() noexcept { return CanRun(action); }));
        }

        if (ready) {
            ready = row.Value()->TryAddSlot(button.Value(), {.after = BoxGap});
        }

        if (!ready) {
            return ready;
        }

        buttons_[index] = Move(button.Value());
    }

    buttonRow_ = Move(row.Value());
    return Result<void>::Success();
}

bool NameFindPanel::CanRun(Action action) const noexcept {
    if (!connected_ || running_) {
        return false;
    }

    const NameFindState& state = *args_.state;
    const bool found = action.all ? !state.Results().IsEmpty() : list_->HasSelection();
    return found && (action.remove ||
                     (!state.Settings().replace.IsEmpty() && state.ReplaceProblem().IsEmpty()));
}

Result<void> NameFindPanel::CollectAssets(Action action, Array<AssetId>& out) const noexcept {
    if (!action.all) {
        return list_->CollectSelected(out);
    }

    for (const NameFindResult& result : args_.state->Results()) {
        if (auto added = out.TryPushBack(result.id); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

void NameFindPanel::Run(Action action) noexcept {
    if (!connected_ || running_) {
        return;
    }

    // 누르기 직전에 친 글도 쓴다.
    ReadTextBoxes();
    UpdateResults();
    if (!CanRun(action)) {
        return;
    }

    // 도는 동안 진행 창이 화면을 그린다. 그 사이 창이 닫혀도 쓰는 것은 남는다.
    const SharedPtr<NameFindState> state = args_.state;
    const SharedPtr<NameReplacer> replacer = args_.replacer;
    const SharedPtr<NameFindPanel> self = SharedFromThis();
    Array<AssetId> assets(allocator_);
    if (auto collected = CollectAssets(action, assets); !collected) {
        Notify(Result<NameReplaceOutcome>::Failure(collected.Error()), action.remove);
        return;
    }

    running_ = true;
    const auto done = replacer->Run({.kind = state->Kind(),
                                     .settings = state->Settings(),
                                     .results = state->Results(),
                                     .assets = assets.View(),
                                     .remove = action.remove});
    running_ = false;
    Notify(done, action.remove);
}

void NameFindPanel::Notify(const Result<NameReplaceOutcome>& done, bool remove) noexcept {
    AssetEditorWindow* const window = connected_ ? args_.window : nullptr;
    if (!done) {
        Log::Warning(LogEditorMesh, "The names could not be {Action}: {Error}",
                     remove ? StringView("removed") : StringView("replaced"),
                     ErrorCodeName(done.Error()));
        ShowMeshNotice(allocator_, window, Text(EditFailedText));
        return;
    }

    const NameReplaceOutcome& outcome = done.Value();
    if (outcome.failedNames != 0) {
        ShowMeshNotice(
            allocator_, window,
            (remove ? RemoveFailedText : ReplaceFailedText)
                .Format({{"Names", outcome.failedNames}, {"Assets", outcome.failedAssets}}));
    }
}

// ---- 배치 ----

Result<void> NameFindPanel::BuildColumn() noexcept {
    auto column =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    if (!column) {
        return Result<void>::Failure(column.Error());
    }

    auto ready = column.Value()->TryAddSlot(tools_, {.after = BoxGap});
    const SharedPtr<ui::SuggestionTextBox> boxes[] = {findBox_, replaceBox_};
    for (const SharedPtr<ui::SuggestionTextBox>& box : boxes) {
        if (ready) {
            ready = column.Value()->TryAddSlot(
                box, {.after = BoxGap, .crossBefore = BoxGap, .crossAfter = BoxGap});
        }
    }

    if (ready) {
        ready = column.Value()->TryAddSlot(list_, {.rule = ui::StackSizeRule::Fill});
    }

    if (ready) {
        ready = column.Value()->TryAddSlot(
            buttonRow_, {.before = BoxGap, .after = BoxGap, .alignment = ui::StackAlignment::End});
    }

    if (ready) {
        ready = TryAddChild(column.Value());
    }

    if (ready) {
        column_ = Move(column.Value());
    }

    return ready;
}

void NameFindPanel::OnUiHostServicesChanged() noexcept {
    Element::OnUiHostServicesChanged();
    focusRequested_ = false;
}

void NameFindPanel::RequestFocus() noexcept {
    ui::Application* const app = ui::Application::Find(*this);
    if (focusRequested_ || app == nullptr) {
        return;
    }

    // 배치하는 동안에는 초점을 옮길 수 없으므로 다음 프레임에 옮긴다.
    focusRequested_ = true;
    auto timer = app->StartFrameTimer(
        findBox_, Delegate<void(double)>::CreateLambda([this](double) noexcept {
            // 한 번만 돈다(Application이 실행 중인 타이머를 쥔다).
            focusTimer_.Reset();
            if (ui::Application* const host = ui::Application::Find(*this); host != nullptr) {
                WarnPanel(host->SetFocus(host->LastInputUser(), *findBox_->Box()),
                          "move the focus to the text to find");
            }
        }));
    if (!timer) {
        WarnPanel(Result<void>::Failure(timer.Error()), "move the focus to the text to find");
        return;
    }

    focusTimer_ = Move(timer.Value());
}

void NameFindPanel::UpdateResults() noexcept {
    if (args_.state->IsStale()) {
        WarnPanel(args_.state->Update(), "find names");
        list_->Sync();
        // 고른 스켈레톤의 이름도 바뀌었을 수 있다.
        ShowSkeleton();
    }
}

Vec2 NameFindPanel::ComputeDesiredSize(float) const noexcept {
    return column_ ? column_->GetDesiredSize() : Vec2{};
}

Result<void> NameFindPanel::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!column_) {
        return Result<void>::Success();
    }

    if (connected_ && !running_) {
        UpdateResults();
    }

    RequestFocus();
    return column_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
}

ui::ToolBar* NameFindPanel::Tools() const noexcept {
    return tools_.Get();
}

ui::TextComboBox* NameFindPanel::KindCombo() const noexcept {
    return kindCombo_.Get();
}

InspectorAssetEntryBox* NameFindPanel::SkeletonBox() const noexcept {
    return skeletonBox_.Get();
}

ui::SuggestionTextBox* NameFindPanel::FindBox() const noexcept {
    return findBox_.Get();
}

ui::SuggestionTextBox* NameFindPanel::ReplaceBox() const noexcept {
    return replaceBox_.Get();
}

NameFindList* NameFindPanel::List() const noexcept {
    return list_.Get();
}

ui::ActionButton* NameFindPanel::Button(Action action) const noexcept {
    return buttons_[ButtonIndex(action)].Get();
}

} // namespace rocks::editor
