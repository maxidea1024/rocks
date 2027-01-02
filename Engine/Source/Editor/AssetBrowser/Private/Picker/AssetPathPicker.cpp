#include "AssetPathPicker.h"

#include "../Actions/AssetBrowserActions.h"
#include "../AssetBrowserLog.h"
#include "../Views/AssetBrowserClipboard.h"
#include "../Views/AssetBrowserFolderRow.h"
#include "../Views/AssetBrowserTexts.h"
#include "AssetPathFolderSource.h"

#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// UE SDlgPickAssetPath 이름 칸 머리글이다.
constexpr TextLiteral PathPickerNameText = Loc("AssetBrowser.PathPicker.Name", "Name");
// 줄 여백·머리글과 상자 사이 간격이다(Asset Browser 막대와 같은 값).
constexpr float PathPickerPadding = 4.0f;
constexpr float PathPickerLabelGap = 8.0f;
// 처음 고르는 폴더다(선택기는 쓸 수 있는 마운트를 모두 보인다 — 38장 세부 5).
constexpr StringView PathPickerGameRoot = "/Game";

ui::StackSlot PathPickerPaddedSlot() noexcept {
    return {.before = PathPickerPadding,
            .after = PathPickerPadding,
            .crossBefore = PathPickerPadding,
            .crossAfter = PathPickerPadding};
}

void WarnPathPicker(const Result<void>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogAssetBrowser, "The path picker could not {Action} ({Error})", action,
                     ErrorCodeName(result.Error()));
    }
}

// path의 마지막 구성 요소를 떼어 부모 경로로 줄인다(뿌리면 거짓).
bool TrimPathPickerComponent(StringView& path) noexcept {
    usize slash = path.ByteCount();
    while (slash > 0 && path.SliceBytes(slash - 1, 1) != "/") {
        --slash;
    }

    if (slash <= 1) {
        return false;
    }

    path = path.SliceBytes(0, slash - 1);
    return true;
}

} // namespace

AssetPathPicker::AssetPathPicker(Allocator& allocator, EditorAssetSession& session,
                                 TypeRegistry* types, const AssetKindRegistry* kinds,
                                 SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), session_(session), types_(types), kinds_(kinds),
      shaper_(Move(shaper)), model_(allocator), folder_(allocator), name_(allocator),
      chosen_(allocator), rootLabel_(allocator) {
}

AssetPathPicker::~AssetPathPicker() noexcept = default;

Result<void> AssetPathPicker::Initialize(PathPickerConfig&& config) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    mode_ = config.mode;
    onChanged_ = Move(config.onChanged);
    onConfirmed_ = Move(config.onConfirmed);
    if (mode_ == PathPickerMode::AssetName) {
        if (auto named = name_.TryAssign(config.initialName); !named) {
            return named;
        }
    }

    (void)ResolveRootLabel();
    if (auto built = BuildParts(); !built) {
        return built;
    }

    initialized_ = true;
    if (auto rebuilt = model_.Rebuild(session_, types_, kinds_); !rebuilt) {
        Log::Warning(LogAssetBrowser, "The path picker could not read the asset index ({Error})",
                     ErrorCodeName(rebuilt.Error()));
    }

    tree_->Refresh();
    const StringView initial =
        config.initialFolder.IsEmpty() ? PathPickerGameRoot : config.initialFolder;
    // 처음 고름은 알리지 않는다(아래에서 처음 값으로 한 번 알린다).
    const uint32 folder = FindNearestFolder(initial);
    WarnPathPicker(SelectFolderIndex(folder), "select the folder");
    if (folder == AssetBrowserNoFolder || folder != model_.FindFolderByPath(initial)) {
        // 없는 폴더면 가장 가까운 조상을 고른다(UE SPathPicker도 없는 경로는 고르지 못한다).
        Log::Info(
            LogAssetBrowser,
            "The path picker folder '{Path}' is not indexed; the nearest folder '{Folder}' is "
            "chosen",
            initial, folder_.View());
    }

    // 처음 값은 바뀜 여부와 상관없이 한 번 알린다.
    Evaluate(false);
    if (onChanged_.IsBound()) {
        onChanged_.Execute(chosen_.View(), ready_);
    }

    return Result<void>::Success();
}

Result<void> AssetPathPicker::BuildParts() noexcept {
    auto source = SharedPtr<AssetPathFolderSource>::TryMake(allocator_, *this);
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto error = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!source || !stack || !error) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    source_ = source.Value();
    auto tree = SharedPtr<ui::TreeView>::TryMake(allocator_, allocator_, *source_);
    if (!tree) {
        return Result<void>::Failure(tree.Error());
    }

    tree.Value()->SetClearsSelectionOnEmptyPress(false);
    tree.Value()->SetHighlightsSelectionAncestors(true);
    auto ready = tree.Value()->SetRowHeight(AssetBrowserFolderRowHeight);
    if (ready) {
        ready = stack.Value()->TryAddSlot(tree.Value(), ui::Fill(1));
    }

    AssetPathPicker* self = this;
    if (ready && mode_ == PathPickerMode::AssetName) {
        auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
        auto box = SharedPtr<ui::EditableTextBox>::TryMake(allocator_, allocator_, shaper_,
                                                           AssetBrowserClipboard(), false);
        auto label =
            ui::MakePlainLabel(allocator_, shaper_, PathPickerNameText, ui::NormalFontSize);
        if (!row || !box || !label) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        ready = box.Value()->Initialize(name_.View(), ui::NormalFontSize);
        if (ready) {
            ready =
                row.Value()->TryAddSlot(label.Value(), {.after = PathPickerLabelGap,
                                                        .alignment = ui::StackAlignment::Center});
        }

        if (ready) {
            ready = row.Value()->TryAddSlot(box.Value(), ui::Fill(1));
        }

        if (ready) {
            ready = stack.Value()->TryAddSlot(row.Value(), PathPickerPaddedSlot());
        }

        if (!ready) {
            return ready;
        }

        box.Value()->Editor().SetOnTextChanged(
            Delegate<void(StringView)>::CreateLambda([self](StringView text) noexcept {
                if (auto named = self->name_.TryAssign(text); !named) {
                    WarnPathPicker(named, "keep the name");
                    self->name_.Clear();
                }

                self->Evaluate(true);
            }));
        box.Value()->Editor().SetOnTextCommitted(
            Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
                [self](StringView, ui::TextCommitReason reason) noexcept {
                    if (reason == ui::TextCommitReason::Enter) {
                        self->Confirm();
                    }
                }));
        nameBox_ = box.Value();
    }

    // 오류 글 줄은 이름 방식에만 있다(폴더 방식은 고를 수 없는 폴더가 트리에 없다).
    if (ready && mode_ == PathPickerMode::AssetName) {
        ready = stack.Value()->TryAddSlot(error.Value(), PathPickerPaddedSlot());
    }

    if (ready) {
        ready = TryAddChild(stack.Value());
    }

    if (!ready) {
        return ready;
    }

    tree.Value()->SetSelectionMode(ui::ListSelectionMode::Single);
    tree.Value()->SetOnSelectionChanged(
        Delegate<void(ui::SelectionCause)>::CreateLambda([self](ui::SelectionCause) noexcept {
            if (!self->selecting_) {
                self->HandleFolderSelected();
            }
        }));
    // 폴더 두 번 누르기는 펼치기·접기다(UE STableRow 기본 ToggleExpansion — SPathView·
    // SDlgPickPath는 두 번 누르기를 따로 받지 않는다). 확정은 OK·이름 상자 Enter다.
    tree.Value()->SetOnItemDoubleClicked(
        Delegate<void(uint64)>::CreateLambda([self](uint64 key) noexcept {
            WarnPathPicker(self->tree_->SetExpanded(key, !self->tree_->IsExpanded(key)),
                           "toggle the folder");
        }));
    error.Value()->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::Error));
    stack_ = stack.Value();
    tree_ = tree.Value();
    if (mode_ == PathPickerMode::AssetName) {
        errorLabel_ = error.Value();
    }
    return Result<void>::Success();
}

StringView AssetPathPicker::SelectedFolder() const noexcept {
    return folder_.View();
}

uint32 AssetPathPicker::FindNearestFolder(StringView path) const noexcept {
    StringView current = path;
    for (;;) {
        const uint32 folder = model_.FindFolderByPath(current);
        const AssetBrowserFolder* found = model_.Folder(folder);
        if (found != nullptr && found->IsWritable() && !found->pending) {
            return folder;
        }

        if (!TrimPathPickerComponent(current)) {
            break;
        }
    }

    const uint32 root = model_.FindFolderByPath(PathPickerGameRoot);
    return model_.Folder(root) != nullptr ? root : AssetBrowserNoFolder;
}

Result<void> AssetPathPicker::SelectFolder(StringView path) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const uint32 folder = FindNearestFolder(path);
    const uint32 exact = model_.FindFolderByPath(path);
    WarnPathPicker(SelectFolderIndex(folder), "select the folder");
    Evaluate(true);
    return folder != AssetBrowserNoFolder && folder == exact
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> AssetPathPicker::SelectFolderIndex(uint32 folder) noexcept {
    const AssetBrowserFolder* found = model_.Folder(folder);
    selecting_ = true;
    tree_->ClearSelection();
    if (found == nullptr) {
        selecting_ = false;
        folder_.Clear();
        return Result<void>::Success();
    }

    Array<uint32> chain(allocator_);
    auto selected = model_.PathTo(folder, chain);
    // 조상을 펼쳐 행이 보이게 한다(고른 폴더 자신은 펼치지 않는다).
    for (usize at = 0; selected && at + 1 < chain.Size(); ++at) {
        selected = tree_->SetExpanded(model_.Folder(chain[at])->viewKey, true);
    }

    if (selected) {
        selected = tree_->SetItemSelection(found->viewKey, true);
    }

    selecting_ = false;
    if (auto kept = folder_.TryAssign(found->path.View()); !kept) {
        folder_.Clear();
        return kept;
    }

    if (selected) {
        if (auto index = tree_->FindIndex(found->viewKey)) {
            selected = tree_->ScrollIndexIntoView(index.Value());
        }
    }

    return selected;
}

Result<void> AssetPathPicker::SetName(StringView name) noexcept {
    if (mode_ != PathPickerMode::AssetName || !nameBox_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 상자 SetText는 바뀜 알림을 보내지 않는다 — 같은 길을 직접 탄다.
    if (auto set = nameBox_->Editor().SetText(name); !set) {
        return set;
    }

    if (auto named = name_.TryAssign(name); !named) {
        return named;
    }

    Evaluate(true);
    return Result<void>::Success();
}

void AssetPathPicker::Confirm() noexcept {
    if (onConfirmed_.IsBound()) {
        onConfirmed_.Execute();
    }
}

uint32 AssetPathPicker::VisibleRootCount() const noexcept {
    return source_ ? source_->RootCount() : 0;
}

void AssetPathPicker::HandleFolderSelected() noexcept {
    const Optional<uint64> key = tree_->SelectedKey();
    const AssetBrowserFolder* found =
        key ? model_.Folder(model_.FindFolderByViewKey(*key)) : nullptr;
    if (found == nullptr) {
        folder_.Clear();
    } else if (auto kept = folder_.TryAssign(found->path.View()); !kept) {
        WarnPathPicker(kept, "keep the folder");
        folder_.Clear();
    }

    Evaluate(true);
}

void AssetPathPicker::Evaluate(bool notify) noexcept {
    String chosen(allocator_);
    Text error;
    bool ready = !folder_.IsEmpty();
    Result<void> built = chosen.TryAssign(folder_.View());
    if (built && mode_ == PathPickerMode::AssetName) {
        ready = ready && AssetBrowserActions::ValidateNewName(allocator_, model_, folder_.View(),
                                                              name_.View(), error);
        // 빈 이름은 OK만 끈다(처음 칸을 비운 채 여는 쓰임새에 오류를 먼저 보이지 않는다).
        if (name_.IsEmpty()) {
            error = Text();
        }

        if (!folder_.IsEmpty()) {
            built = chosen.TryAppend("/");
            if (built) {
                built = chosen.TryAppend(name_.View());
            }
        }
    }

    if (!built) {
        WarnPathPicker(built, "build the chosen path");
        chosen.Clear();
        ready = false;
    }

    const bool changed = ready != ready_ || chosen.View() != chosen_.View();
    chosen_ = Move(chosen);
    ready_ = ready;
    error_ = Move(error);
    if (errorLabel_) {
        WarnPathPicker(
            ui::BindPlainLabel(*errorLabel_, shaper_, ui::BlankIfEmpty(error_), ui::NormalFontSize),
            "show the name error");
    }

    if (notify && changed && onChanged_.IsBound()) {
        onChanged_.Execute(chosen_.View(), ready_);
    }
}

void AssetPathPicker::Rebuild() noexcept {
    // 다시 짓기 전 고른 경로를 쥔다(번호는 Rebuild 사이에서만 유효하다).
    String previous(allocator_);
    if (auto kept = previous.TryAssign(folder_.View()); !kept) {
        WarnPathPicker(kept, "keep the folder");
    }

    if (auto rebuilt = model_.Rebuild(session_, types_, kinds_); !rebuilt) {
        Log::Warning(LogAssetBrowser, "The path picker could not read the asset index ({Error})",
                     ErrorCodeName(rebuilt.Error()));
    }

    tree_->Refresh();
    WarnPathPicker(SelectFolderIndex(FindNearestFolder(previous.View())), "select the folder");
    // 색인이 바뀌면 이름 겹침도 바뀐다.
    Evaluate(true);
}

void AssetPathPicker::RebuildIfStale() noexcept {
    if (initialized_ && model_.Revision() != session_.Revision()) {
        Rebuild();
    }
}

bool AssetPathPicker::ResolveRootLabel() noexcept {
    String shown(allocator_);
    if (auto resolved = ResolveDisplayText(AssetBrowserGameRootText, shown);
        !resolved && (resolved.Error() == ErrorCode::OutOfMemory ||
                      resolved.Error() == ErrorCode::InvalidArgument)) {
        WarnPathPicker(resolved, "resolve the root label");
        return false;
    }

    if (shown.View() == rootLabel_.View()) {
        return false;
    }

    rootLabel_ = Move(shown);
    return true;
}

void AssetPathPicker::ApplyTextContext(const ui::UiHostServices& host) noexcept {
    Element::ApplyTextContext(host);
    // 트리 행 이름은 푼 글자를 받는다 — 뿌리 이름이 바뀌면 트리를 다시 묶는다.
    if (initialized_ && ResolveRootLabel()) {
        tree_->Refresh();
    }
}

SharedPtr<ui::Element> AssetPathPicker::FocusDelegate() const noexcept {
    if (nameBox_) {
        return nameBox_;
    }

    return tree_;
}

StringView AssetPathPicker::FolderLabel(uint32 folder) const noexcept {
    const AssetBrowserFolder* found = model_.Folder(folder);
    if (found == nullptr) {
        return {};
    }

    // `/Game` 뿌리만 현지화 이름이다(플러그인 뿌리는 이름 값).
    if (found->parent == AssetBrowserNoFolder && !found->plugin) {
        return rootLabel_.View();
    }

    return found->Name();
}

StringView AssetPathPicker::FolderTypeName() const noexcept {
    return {};
}

Text AssetPathPicker::TypeText(const AssetBrowserType&) const noexcept {
    return Text();
}

StringView AssetPathPicker::TypeLabel(const AssetBrowserType&) const noexcept {
    return {};
}

ui::ListView* AssetPathPicker::AssetView() const noexcept {
    return nullptr;
}

ui::HeaderRow* AssetPathPicker::Header() const noexcept {
    return nullptr;
}

bool AssetPathPicker::ValidateName(uint64, StringView, Text&) const noexcept {
    return false;
}

void AssetPathPicker::CommitRename(uint64, StringView, ui::TextCommitReason) noexcept {
}

ui::DragOverReply AssetPathPicker::DragOverFolder(uint64, const ui::DragEvent&) noexcept {
    return ui::DragOverReply::Unhandled;
}

void AssetPathPicker::LeaveFolder(const ui::DragEvent&) noexcept {
}

bool AssetPathPicker::DropOnFolder(uint64, const ui::DragEvent&) noexcept {
    return false;
}

Vec2 AssetPathPicker::ComputeDesiredSize(float) const noexcept {
    return stack_ ? stack_->GetDesiredSize() : Vec2{};
}

Result<void> AssetPathPicker::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    RebuildIfStale();
    if (!stack_) {
        return Result<void>::Success();
    }

    return stack_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
}

} // namespace rocks::editor
