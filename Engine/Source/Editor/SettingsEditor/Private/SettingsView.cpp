#include "SettingsView.h"

#include "SettingsEditorLog.h"
#include "SettingsNotices.h"
#include "SettingsSession.h"
#include "SettingsTreeRow.h"
#include "SettingsTreeSource.h"

#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <Core/Text/Path.h>
#include <Inspector/InspectorView.h>
#include <Localization/Loc.h>
#include <Platform/RevealInFileManager.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/Hyperlink.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/Splitter.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 안내 글이다(31장 STD131·STD138·세부 13).
constexpr TextLiteral SettingsViewNoProjectText =
    Loc("SettingsEditor.View.NoProject", "Open a project to change settings");
constexpr TextLiteral SettingsViewUnavailableText =
    Loc("SettingsEditor.View.Unavailable", "Settings type is not available");
constexpr TextLiteral SettingsViewOpenFailedText =
    Loc("SettingsEditor.View.OpenFailed", "The settings could not be opened");
constexpr TextLiteral SettingsViewEmptyText =
    Loc("SettingsEditor.View.Empty", "No settings in this container");
// 절 머리 저장 줄·단추 글이다(31장 세부 14 c2 — Path는 저장 파일 경로, Section은 절 표시 이름).
constexpr TextLiteral SettingsViewSavedToText =
    Loc("SettingsEditor.View.SavedTo", "Saved to {Path}",
        {.note = "Path is the settings file the section is written to."});
constexpr TextLiteral SettingsViewSavedToNewText =
    Loc("SettingsEditor.View.SavedToNew", "Saved to {Path} (created on first change)",
        {.note = "Path is the settings file the section is written to; it does not exist yet."});
constexpr TextLiteral SettingsViewRevealText =
    Loc("SettingsEditor.View.Reveal", "Show in Explorer");
constexpr TextLiteral SettingsViewResetText = Loc("SettingsEditor.View.Reset", "Reset to Defaults");
constexpr TextLiteral SettingsViewRestartNowText =
    Loc("SettingsEditor.View.RestartNow", "Restart Now");
constexpr TextLiteral SettingsViewPendingRestartsText =
    Loc("SettingsEditor.View.PendingRestarts",
        "{Count, plural, one {# change needs a restart} other {# changes need a restart}}",
        {.note = "Count is the number of changed settings that take effect after a restart."});
constexpr TextLiteral SettingsViewResetTitleText =
    Loc("SettingsEditor.View.ResetTitle", "Reset to Defaults");
constexpr TextLiteral SettingsViewResetConfirmText =
    Loc("SettingsEditor.View.ResetConfirm", "Reset all settings in {Section} to their defaults?",
        {.note = "Section is the settings section name, such as Physics."});

// 왼쪽 트리 몫과 최소 폭이다(UE 설정 사이드바처럼 좁은 열).
constexpr float SettingsViewTreeShare = 0.2f;
constexpr float SettingsViewTreeMinWidth = 160.0f;
// 되돌리기 열의 최소 폭이다(UE SSettingsEditor RightColumnMinWidth).
constexpr float SettingsRightColumnWidth = 50.0f;
// 오른쪽 머리 여백이다(제목·설명·안내 줄 위아래와 양옆).
constexpr float SettingsViewHeaderMargin = 8.0f;
constexpr float SettingsViewHeaderGap = 4.0f;
// 머리 설명 줄 바꿈 폭이다(넓은 패널에서도 읽기 좋은 길이).
constexpr float SettingsViewDescriptionWrap = 720.0f;

// key가 절 키면 카탈로그 번호다(아니면 거짓).
bool SettingsViewSectionIndex(uint64 key, uint32& index) noexcept {
    if ((key & SettingsTreeCategoryBit) != 0 || key == 0) {
        return false;
    }

    index = static_cast<uint32>(key - 1);
    return true;
}

// 기본 범주 글이다(31.4 세부 1 — 카탈로그가 정한 이름은 번역한다, struct가 정한 범주는 그대로).
constexpr TextLiteral SettingsViewEngineCategoryText =
    Loc("SettingsEditor.Category.Engine", "Engine");
constexpr TextLiteral SettingsViewGameCategoryText = Loc("SettingsEditor.Category.Game", "Game");
constexpr TextLiteral SettingsViewGeneralCategoryText =
    Loc("SettingsEditor.Category.General", "General");

Text SettingsCategoryLabel(StringView category) noexcept {
    if (category == SettingsCatalog::EngineCategory) {
        return Text(SettingsViewEngineCategoryText);
    }

    if (category == SettingsCatalog::GameCategory) {
        return Text(SettingsViewGameCategoryText);
    }

    if (category == SettingsCatalog::GeneralCategory) {
        return Text(SettingsViewGeneralCategoryText);
    }

    return Text::FromValue(category);
}

} // namespace

SettingsView::SettingsView(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                           ui::Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform),
      categoryLabels_(allocator), categoryFirst_(allocator), categoryCount_(allocator),
      categorySections_(allocator), sectionLabels_(allocator), savePath_(allocator) {
}

SettingsView::~SettingsView() noexcept {
    Release();
}

Result<void> SettingsView::Initialize(const SettingsViewArgs& args) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (args.session == nullptr || args.editors == nullptr || !shaper_ ||
        !args.session->IsStarted()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    args_ = args;
    if (auto built = BuildModel(); !built) {
        return built;
    }

    if (auto built = BuildParts(); !built) {
        return built;
    }

    initialized_ = true;
    if (categorySections_.IsEmpty()) {
        (void)inspector_->ShowMessage(Text(SettingsViewEmptyText));
        return Result<void>::Success();
    }

    const Span<const SettingsCatalogSection> sections = args_.session->Catalog().Sections();
    return Select(sections[categorySections_[0]].type);
}

Result<void> SettingsView::BuildModel() noexcept {
    const Span<const SettingsCatalogSection> sections = args_.session->Catalog().Sections();
    if (auto sized = sectionLabels_.TryResize(sections.Size()); !sized) {
        return sized;
    }

    // 카탈로그는 컨테이너 → 범주 → 표시 이름 순이라 같은 범주가 이어진다.
    StringView category{};
    for (usize index = 0; index < sections.Size(); ++index) {
        const SettingsCatalogSection& section = sections[index];
        if (section.container != args_.container) {
            continue;
        }

        if (categoryLabels_.IsEmpty() || section.category.View() != category) {
            category = section.category.View();
            if (!categoryLabels_.TryPushBack(SettingsCategoryLabel(category)) ||
                !categoryFirst_.TryPushBack(static_cast<uint32>(categorySections_.Size())) ||
                !categoryCount_.TryPushBack(0)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        if (!categorySections_.TryPushBack(static_cast<uint32>(index))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        ++categoryCount_[categoryCount_.Size() - 1];
        sectionLabels_[index] = section.displayName.Clone();
    }

    return Result<void>::Success();
}

Result<void> SettingsView::BuildParts() noexcept {
    auto source = SharedPtr<SettingsTreeSource>::TryMake(allocator_, *this);
    auto splitter = SharedPtr<ui::Splitter>::TryMake(allocator_, allocator_);
    auto details = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto title = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    auto description = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    auto notice = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    auto inspector = SharedPtr<InspectorView>::TryMake(allocator_, allocator_, shaper_, platform_);
    if (!source || !splitter || !details || !title || !description || !notice || !inspector) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    source_ = source.Value();
    auto tree = SharedPtr<ui::TreeView>::TryMake(allocator_, allocator_, *source_);
    if (!tree) {
        return Result<void>::Failure(tree.Error());
    }

    startupLayout_.Initialize(allocator_, args_.startupProject, args_.notifications);
    instanceLayouts_[0] = startupLayout_.MakeLayout();
    tree.Value()->SetClearsSelectionOnEmptyPress(false);
    auto ready = tree.Value()->SetRowHeight(SettingsTreeRowHeight);
    if (ready) {
        ready = inspector.Value()->Initialize({.editors = args_.editors,
                                               .viewId = args_.viewId,
                                               .layouts = args_.layouts,
                                               .defaults = args_.session,
                                               .editGate = args_.session,
                                               .notifications = args_.notifications,
                                               .rightColumnWidth = SettingsRightColumnWidth,
                                               .instanceLayouts = instanceLayouts_});
    }

    if (ready) {
        ready = description.Value()->SetWrapping(SettingsViewDescriptionWrap,
                                                 text::TextAlignment::Left);
    }

    description.Value()->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    notice.Value()->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::Warning));
    notice.Value()->SetVisibility(ui::Visibility::Collapsed);
    const ui::StackSlot header{.before = SettingsViewHeaderMargin,
                               .crossBefore = SettingsViewHeaderMargin,
                               .crossAfter = SettingsViewHeaderMargin};
    const ui::StackSlot line{.before = SettingsViewHeaderGap,
                             .crossBefore = SettingsViewHeaderMargin,
                             .crossAfter = SettingsViewHeaderMargin};
    if (ready) {
        ready = details.Value()->TryAddSlot(title.Value(), header);
    }

    if (ready) {
        ready = details.Value()->TryAddSlot(description.Value(), line);
    }

    if (ready) {
        ready = details.Value()->TryAddSlot(notice.Value(), line);
    }

    if (ready) {
        ready = BuildHeaderRows(*details.Value());
    }

    if (ready) {
        ui::StackSlot fill = ui::Fill(1);
        fill.before = SettingsViewHeaderMargin;
        ready = details.Value()->TryAddSlot(inspector.Value(), fill);
    }

    splitter.Value()->SetOrientation(ui::StackDirection::Horizontal);
    if (ready) {
        ready = splitter.Value()->AddSlot(
            tree.Value(), {.value = SettingsViewTreeShare, .minSize = SettingsViewTreeMinWidth});
    }

    if (ready) {
        ready = splitter.Value()->AddSlot(details.Value(), {.value = 1 - SettingsViewTreeShare});
    }

    if (ready) {
        ready = TryAddChild(splitter.Value());
    }

    if (!ready) {
        return ready;
    }

    tree_ = tree.Value();
    splitter_ = splitter.Value();
    details_ = details.Value();
    title_ = title.Value();
    description_ = description.Value();
    noticeLabel_ = notice.Value();
    inspector_ = inspector.Value();
    if (auto expanded = tree_->ExpandAll(); !expanded) {
        return expanded;
    }

    SettingsView* self = this;
    tree_->SetOnSelectionChanged(Delegate<void(ui::SelectionCause)>::CreateLambda(
        [self](ui::SelectionCause) noexcept { self->OnTreeSelection(); }));
    return Result<void>::Success();
}

Result<void> SettingsView::BuildHeaderRows(ui::VerticalStack& details) noexcept {
    auto saveRow = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto saveLabel = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    auto reveal = SharedPtr<ui::Hyperlink>::TryMake(allocator_, allocator_, shaper_);
    auto actionRow = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto reset = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    auto resetLabel =
        ui::MakePlainLabel(allocator_, shaper_, Text(SettingsViewResetText), ui::NormalFontSize);
    if (!saveRow || !saveLabel || !reveal || !actionRow || !reset) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (!resetLabel) {
        return Result<void>::Failure(resetLabel.Error());
    }

    SettingsView* self = this;
    auto ready =
        reveal.Value()->Initialize({.text = Text(SettingsViewRevealText),
                                    .onNavigate = Delegate<void()>::CreateLambda(
                                        [self]() noexcept { (void)self->RevealSaveFile(); })});
    if (ready) {
        ready = reset.Value()->Construct({.content = resetLabel.Value(),
                                          .horizontalAlignment = ui::StackAlignment::Center,
                                          .verticalAlignment = ui::StackAlignment::Center});
    }

    reset.Value()->SetOnClicked(Delegate<void()>::CreateLambda([self]() noexcept {
        if (auto asked = self->RequestReset(); !asked) {
            Log::Warning(LogSettingsEditor, "The reset confirmation could not be shown ({Error})",
                         ErrorCodeName(asked.Error()));
        }
    }));
    saveLabel.Value()->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    const ui::StackSlot centered{.alignment = ui::StackAlignment::Center};
    const ui::StackSlot after{.before = SettingsViewHeaderGap * 2,
                              .alignment = ui::StackAlignment::Center};
    if (ready) {
        ready = saveRow.Value()->TryAddSlot(saveLabel.Value(), centered);
    }

    if (ready) {
        ready = saveRow.Value()->TryAddSlot(reveal.Value(), after);
    }

    if (ready) {
        ready = actionRow.Value()->TryAddSlot(reset.Value(), centered);
    }

    // 재시작 대기 글과 링크(31장 세부 14 c3 — 대기가 있을 때만 보인다).
    auto restartLabel = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    auto restartLink = SharedPtr<ui::Hyperlink>::TryMake(allocator_, allocator_, shaper_);
    if (ready && (!restartLabel || !restartLink)) {
        ready = Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (ready) {
        ready = restartLink.Value()->Initialize(
            {.text = Text(SettingsViewRestartNowText),
             .onNavigate = Delegate<void()>::CreateLambda([self]() noexcept {
                 if (self->args_.notices != nullptr) {
                     (void)self->args_.notices->RequestRestart();
                 }
             })});
    }

    if (ready) {
        restartLabel.Value()->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::Warning));
        ready = actionRow.Value()->TryAddSlot(restartLabel.Value(), after);
    }

    if (ready) {
        ready = actionRow.Value()->TryAddSlot(restartLink.Value(), after);
    }

    const ui::StackSlot line{.before = SettingsViewHeaderGap,
                             .crossBefore = SettingsViewHeaderMargin,
                             .crossAfter = SettingsViewHeaderMargin};
    if (ready) {
        ready = details.TryAddSlot(saveRow.Value(), line);
    }

    if (ready) {
        // 단추는 위 글(알림·저장 경로)과 한 단계 더 띄운다(글줄처럼 붙으면 눌린 듯 보인다).
        ui::StackSlot actions = line;
        actions.before = SettingsViewHeaderGap * 2;
        ready = details.TryAddSlot(actionRow.Value(), actions);
    }

    if (!ready) {
        return ready;
    }

    saveRow.Value()->SetVisibility(ui::Visibility::Collapsed);
    reset.Value()->SetEnabled(false);
    restartLabel.Value()->SetVisibility(ui::Visibility::Collapsed);
    restartLink.Value()->SetVisibility(ui::Visibility::Collapsed);
    restartLabel_ = restartLabel.Value();
    restartLink_ = restartLink.Value();
    saveRow_ = saveRow.Value();
    saveLabel_ = saveLabel.Value();
    reveal_ = reveal.Value();
    actionRow_ = actionRow.Value();
    reset_ = reset.Value();
    return Result<void>::Success();
}

Result<void> SettingsView::Select(TypeId type) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const Span<const SettingsCatalogSection> sections = args_.session->Catalog().Sections();
    for (const uint32 index : categorySections_) {
        if (sections[index].type != type) {
            continue;
        }

        syncingTree_ = true;
        tree_->ClearSelection();
        auto selected = tree_->SetItemSelection(uint64{index} + 1, true);
        syncingTree_ = false;
        if (!selected) {
            Log::Warning(LogSettingsEditor,
                         "The settings tree could not select {Section} ({Error})",
                         sections[index].section, ErrorCodeName(selected.Error()));
        }

        ShowSection(index);
        return Result<void>::Success();
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

void SettingsView::OnTreeSelection() noexcept {
    if (syncingTree_) {
        return;
    }

    const Optional<uint64> key = tree_->SelectedKey();
    if (!key) {
        return;
    }

    uint32 index = 0;
    if (SettingsViewSectionIndex(*key, index)) {
        if (index < sectionLabels_.Size()) {
            ShowSection(index);
        }

        return;
    }

    // 범주를 고르면 그 범주의 첫 절을 보인다.
    if (CategorySectionCount(*key) != 0) {
        const uint64 first = CategorySectionKey(*key, 0);
        const Span<const SettingsCatalogSection> sections = args_.session->Catalog().Sections();
        (void)Select(sections[static_cast<uint32>(first - 1)].type);
    }
}

void SettingsView::ShowSection(uint32 index) noexcept {
    SettingsSession& session = *args_.session;
    const SettingsCatalogSection& section = session.Catalog().Sections()[index];
    selected_ = section.type;
    selectedIndex_ = index;
    editable_ = false;
    shown_ = ObjectHandle{};
    ShowSectionBody(section);
    RefreshSaveLine();
}

void SettingsView::ShowSectionBody(const SettingsCatalogSection& section) noexcept {
    SettingsSession& session = *args_.session;
    const uint32 index = selectedIndex_;
    BindLabel(*title_, sectionLabels_[index], ui::LargeFontSize);
    if (section.description.IsEmpty()) {
        description_->SetVisibility(ui::Visibility::Collapsed);
    } else {
        description_->SetVisibility(ui::Visibility::Visible);
        BindLabel(*description_, section.description.Clone(), ui::NormalFontSize);
    }

    if (!section.available) {
        SetNotice(Text{});
        (void)inspector_->ShowMessage(Text(SettingsViewUnavailableText));
        return;
    }

    auto opened = session.Open(section.type);
    if (!opened) {
        SetNotice(Text{});
        (void)inspector_->ShowMessage(Text(SettingsViewOpenFailedText));
        return;
    }

    shown_ = opened.Value();
    startupLayout_.SetSection(section.type);
    const SettingsDocument::Proxy* proxy = session.Document().Find(shown_);
    editable_ = proxy != nullptr && proxy->writable;
    SetNotice(editable_ ? Text{} : Text(SettingsViewNoProjectText));
    // 쓸 수 없는 절은 명령 없이 보인다(모든 행이 읽기 전용 — 31장 세부 13).
    auto shown = inspector_->SetTargets({.document = &session.Document(),
                                         .commands = editable_ ? &session.Commands() : nullptr,
                                         .objects = Span<const ObjectHandle>(&shown_, 1)});
    if (!shown) {
        Log::Warning(LogSettingsEditor, "Settings {Branch}.{Section} could not be shown ({Error})",
                     section.branch, section.section, ErrorCodeName(shown.Error()));
    }
}

void SettingsView::SetNotice(const Text& text) noexcept {
    notice_ = text.IsValid() ? text.Clone() : Text{};
    if (!notice_.IsValid() || notice_.IsEmpty()) {
        noticeLabel_->SetVisibility(ui::Visibility::Collapsed);
        return;
    }

    noticeLabel_->SetVisibility(ui::Visibility::Visible);
    BindLabel(*noticeLabel_, notice_, ui::NormalFontSize);
}

void SettingsView::BindLabel(ui::TextLabel& label, const Text& text, float fontSize) noexcept {
    if (auto bound = ui::BindPlainLabel(label, shaper_, text, fontSize); !bound) {
        Log::Warning(LogSettingsEditor, "A settings view label could not be shaped ({Error})",
                     ErrorCodeName(bound.Error()));
    }
}

void SettingsView::Release() noexcept {
    // 열린 확인 대화상자는 취소로 닫는다(답 콜백이 사라진 보기를 부르지 않게 — 취소는 무동작).
    if (dialog_ && dialog_->IsOpen()) {
        (void)dialog_->Close();
    }

    dialog_.Reset();
    if (inspector_) {
        (void)inspector_->SetTargets({});
    }

    shown_ = ObjectHandle{};
    editable_ = false;
}

void SettingsView::Refresh() noexcept {
    if (initialized_ && args_.session->LastWrite().writes != seenWrites_) {
        RefreshSaveLine();
    }
}

void SettingsView::RefreshRestartLine() noexcept {
    pendingRestarts_ = args_.notices != nullptr ? args_.session->CountPendingRestarts() : 0;
    if (pendingRestarts_ == 0) {
        restartLabel_->SetVisibility(ui::Visibility::Collapsed);
        restartLink_->SetVisibility(ui::Visibility::Collapsed);
        return;
    }

    restartLabel_->SetVisibility(ui::Visibility::Visible);
    restartLink_->SetVisibility(ui::Visibility::Visible);
    BindLabel(*restartLabel_,
              Text::Format(SettingsViewPendingRestartsText, {{"Count", pendingRestarts_}}),
              ui::NormalFontSize);
}

void SettingsView::RefreshSaveLine() noexcept {
    SettingsSession& session = *args_.session;
    seenWrites_ = session.LastWrite().writes;
    RefreshRestartLine();
    savePath_.Clear();
    saveLine_ = Text{};
    reset_->SetEnabled(editable_);
    const Span<const SettingsCatalogSection> sections = session.Catalog().Sections();
    // 쓸 수 없는 절(프로젝트·사용자 층 없음, 형식 없음, 열기 실패)은 저장 줄을 숨긴다.
    if (!editable_ || selectedIndex_ >= sections.Size()) {
        saveRow_->SetVisibility(ui::Visibility::Collapsed);
        return;
    }

    const SettingsCatalogSection& section = sections[selectedIndex_];
    if (auto path = session.Target().FilePath(section.container, section.branch, savePath_);
        !path) {
        Log::Warning(LogSettingsEditor,
                     "The settings file of {Branch} could not be named ({Error})", section.branch,
                     ErrorCodeName(path.Error()));
        savePath_.Clear();
        saveRow_->SetVisibility(ui::Visibility::Collapsed);
        return;
    }

    bool exists = false;
    if (const platform::FileStatus status = session.Target().Files().FileExists(
            savePath_.View().Data(), savePath_.View().ByteCount(), exists);
        !status) {
        Log::Warning(LogSettingsEditor, "The settings file {Path} could not be checked ({Error})",
                     savePath_.View(), ErrorCodeName(FileErrorCode(status)));
        exists = false;
    }

    saveLine_ = Text::Format(exists ? SettingsViewSavedToText : SettingsViewSavedToNewText,
                             {{"Path", Text::FromValue(savePath_.View())}});
    saveRow_->SetVisibility(ui::Visibility::Visible);
    BindLabel(*saveLabel_, saveLine_, ui::NormalFontSize);
}

Result<void> SettingsView::RevealSaveFile() noexcept {
    if (savePath_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 파일이 아직 없으면 그 폴더를 보인다(31장 세부 14 c2).
    StringView target = savePath_.View();
    bool exists = false;
    const platform::FileStatus checked =
        args_.session->Target().Files().FileExists(target.Data(), target.ByteCount(), exists);
    if (!checked || !exists) {
        auto directory = Path::Directory(target);
        if (!directory) {
            Log::Warning(LogSettingsEditor, "The folder of {Path} could not be named ({Error})",
                         target, ErrorCodeName(directory.Error()));
            return Result<void>::Failure(directory.Error());
        }

        target = directory.Value();
    }

    const platform::FileStatus revealed =
        platform::RevealInFileManager(target.Data(), target.ByteCount());
    if (!revealed) {
        const ErrorCode error = FileErrorCode(revealed);
        Log::Warning(LogSettingsEditor, "{Path} could not be shown in the file manager ({Error})",
                     target, ErrorCodeName(error));
        return Result<void>::Failure(error);
    }

    return Result<void>::Success();
}

Result<void> SettingsView::RequestReset() noexcept {
    if (!editable_ || selectedIndex_ >= sectionLabels_.Size()) {
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    if (dialog_ && dialog_->IsOpen()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto dialog = SharedPtr<ui::MessageDialog>::TryMake(allocator_, allocator_, shaper_, platform_);
    if (!dialog) {
        return Result<void>::Failure(dialog.Error());
    }

    if (auto ready = dialog.Value()->Initialize(
            {.category = ui::AppMessageCategory::Warning,
             .type = ui::AppMessageType::YesNo,
             .message = Text::Format(SettingsViewResetConfirmText,
                                     {{"Section", sectionLabels_[selectedIndex_]}}),
             .title = Text(SettingsViewResetTitleText)});
        !ready) {
        return ready;
    }

    // 답할 때 다른 절을 보고 있으면 적용하지 않는다(물은 절만 되돌린다).
    SettingsView* self = this;
    const TypeId asked = selected_;
    auto shown = dialog.Value()->Show(
        *reset_, ui::MessageDialog::ResultCallback::CreateLambda(
                     [self, asked](ui::AppReturnType result) noexcept {
                         if (result == ui::AppReturnType::Yes && self->selected_ == asked) {
                             (void)self->ApplyReset();
                         }
                     }));
    if (!shown) {
        return shown;
    }

    dialog_ = dialog.Value();
    return Result<void>::Success();
}

Result<void> SettingsView::ApplyReset() noexcept {
    if (!editable_) {
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    auto reset = args_.session->ResetSection(selected_);
    if (!reset) {
        Log::Warning(LogSettingsEditor, "The settings section could not be reset ({Error})",
                     ErrorCodeName(reset.Error()));
    }

    RefreshSaveLine();
    return reset;
}

uint32 SettingsView::CategorySectionCount(uint64 key) const noexcept {
    if ((key & SettingsTreeCategoryBit) == 0) {
        return 0;
    }

    const uint64 category = key & ~SettingsTreeCategoryBit;
    return category < categoryCount_.Size() ? categoryCount_[static_cast<usize>(category)] : 0;
}

uint64 SettingsView::CategorySectionKey(uint64 key, uint32 index) const noexcept {
    if (index >= CategorySectionCount(key)) {
        return 0;
    }

    const usize category = static_cast<usize>(key & ~SettingsTreeCategoryBit);
    return uint64{categorySections_[categoryFirst_[category] + index]} + 1;
}

const Text* SettingsView::TreeLabel(uint64 key) const noexcept {
    if ((key & SettingsTreeCategoryBit) != 0) {
        const uint64 category = key & ~SettingsTreeCategoryBit;
        return category < categoryLabels_.Size() ? &categoryLabels_[static_cast<usize>(category)]
                                                 : nullptr;
    }

    uint32 index = 0;
    return SettingsViewSectionIndex(key, index) && index < sectionLabels_.Size() &&
                   sectionLabels_[index].IsValid()
               ? &sectionLabels_[index]
               : nullptr;
}

Vec2 SettingsView::ComputeDesiredSize(float) const noexcept {
    return splitter_ ? splitter_->GetDesiredSize() : Vec2{};
}

Result<void> SettingsView::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!splitter_) {
        return Result<void>::Success();
    }

    return splitter_->ArrangeIfNeeded(
        geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
}

} // namespace rocks::editor
