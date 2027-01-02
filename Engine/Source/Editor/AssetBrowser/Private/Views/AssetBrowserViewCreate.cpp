#include "AssetBrowserView.h"

#include "../Actions/AssetBrowserActions.h"
#include "../AssetBrowserLog.h"
#include "AssetBrowserAssetRow.h"
#include "AssetBrowserCreateMenu.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <AssetDatabase/DuplicateNameSequence.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Menus/MenuBuilder.h>

// Asset Browser 본체의 새 에셋 부분이다(Docs/Design/RocksStrata 33.12절 5 — UE
// SAssetView::CreateNewAsset·OnBeginCreateAsset): Add 메뉴의 종류 항목이 지금 폴더에 임시 항목을
// 넣고 이름 편집을 연다. Enter면 종류의 만드는 함수를 부르고, Esc·초점 잃음이면 버린다.
namespace rocks::editor {

namespace {

// 새 에셋 기본 이름 앞붙이다(UE UFactory::GetDefaultNewAssetName "New" + 클래스 이름).
constexpr StringView NewAssetNamePrefix = "New";
// self-test가 새 레벨에 붙이는 이름이다(이름 편집 확정 검사).
constexpr StringView SelfTestLevelName = "SelfTestLevel";
// self-test가 만드는 함수와 함께 준 이름이다.
constexpr StringView SelfTestInlineName = "SelfTestInline";

} // namespace

bool AssetBrowserView::CanCreateAssets() const noexcept {
    return kinds_ != nullptr && createKey_ == 0 && folderCreateKey_ == 0 && CanCreateFolderAt(0);
}

bool AssetBrowserView::IsPendingCreate(uint64 key) const noexcept {
    return key != 0 && key == createKey_;
}

void AssetBrowserView::ClearCreate() noexcept {
    createType_ = TypeId{};
    createWith_.Unbind();
    createKey_ = 0;
    createUser_ = 0;
    createFolderKey_.Clear();
    createName_.Clear();
}

void AssetBrowserView::BeginCreateAsset(TypeId type, uint32 user) noexcept {
    RebuildIfStale();
    if (!CanCreateAssets() || !kinds_->CanCreate(type)) {
        return;
    }

    const uint32 cell = model_.FindTypeIndex(type);
    // 기본 이름은 "New" + 도구 이름이다.
    String base(allocator_);
    if (cell == AssetBrowserNoType || !base.TryAssign(NewAssetNamePrefix) ||
        !base.TryAppend(model_.Type(cell).name.View())) {
        Log::Warning(LogAssetBrowser, "The Asset Browser could not name the new asset");
        return;
    }

    // 실패한 까닭은 AddCreateItem이 남긴다.
    (void)AddCreateItem(type, base.View(), {}, user);
}

void AssetBrowserView::BeginCreateWith(uint64 creation, uint32 user) noexcept {
    RebuildIfStale();
    const AssetKindRegistry::Creation* found =
        kinds_ != nullptr ? kinds_->FindCreation(creation) : nullptr;
    if (found == nullptr || !CanCreateAssets()) {
        return;
    }

    if (found->desc.begin.IsBound()) {
        // 받은 쪽이 물은 뒤 BeginCreate로 돌아온다. 경로는 모델이 바뀌어도 남게 떠 둔다.
        String folder(allocator_);
        const Result<void> kept =
            browsing_ != nullptr ? folder.TryAssign(model_.Folder(CurrentFolder())->path.View())
                                 : Result<void>::Failure(ErrorCode::NotReady);
        if (!kept) {
            Log::Warning(LogAssetBrowser,
                         "The Asset Browser could not start the new asset '{Name}' ({Error})",
                         found->desc.defaultName, ErrorCodeName(kept.Error()));
            return;
        }

        found->desc.begin.Execute(
            {.owner = *this, .browsing = *browsing_, .folder = folder.View()});
        return;
    }

    // 이름을 짓는 사이에 방법이 놓일 수 있어 만들 때 다시 찾는다.
    AssetKindRegistry* kinds = kinds_;
    auto create =
        AssetCreator::CreateLambda([kinds, creation](const AssetCreateArgs& args) noexcept {
            const AssetKindRegistry::Creation* current = kinds->FindCreation(creation);
            return current != nullptr ? current->desc.create.Execute(args)
                                      : Result<AssetId>::Failure(ErrorCode::NotFound);
        });
    // 실패한 까닭은 AddCreateItem이 남긴다.
    (void)AddCreateItem(found->desc.type, found->desc.defaultName, Move(create), user);
}

Result<void> AssetBrowserView::BeginCreate(AssetInlineCreateArgs&& args) noexcept {
    RebuildIfStale();
    const uint32 folder = model_.FindFolderByPath(args.folder);
    const AssetBrowserFolder* found = model_.Folder(folder);
    if (found == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (found->pending || args.name.IsEmpty() || !found->IsWritable()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 이름을 짓는 중이거나 에셋 작업이 도는 중이다.
    if (createKey_ != 0 || folderCreateKey_ != 0 || !CanImportInto(found->path.View())) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    ShowUnfiltered(folder);
    return AddCreateItem(args.type, args.name, Move(args.create), menuUser_);
}

Result<void> AssetBrowserView::AddCreateItem(TypeId type, StringView baseName,
                                             AssetCreator&& create, uint32 user) noexcept {
    const uint32 folder = CurrentFolder();
    const uint32 cell = model_.FindTypeIndex(type);
    if (cell == AssetBrowserNoType) {
        Log::Warning(LogAssetBrowser,
                     "The Asset Browser has no type cell for the new asset kind; nothing is made");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 차 있으면 복제 이름 규칙의 다음 후보다(UE CreateUniqueAssetName).
    DuplicateNameSequence names(baseName);
    String name(allocator_);
    Result<uint64> added = Result<uint64>::Failure(ErrorCode::AlreadyExists);
    for (uint32 attempt = 0;
         attempt < MaxDuplicateNameAttempts && !added && added.Error() == ErrorCode::AlreadyExists;
         ++attempt) {
        if (auto next = names.Next(name); !next) {
            added = Result<uint64>::Failure(next.Error());
            break;
        }

        added = model_.AddPendingItem(folder, name.View(), cell);
    }

    if (!added || !createFolderKey_.TryAssign(model_.Folder(folder)->key.View()) ||
        !createName_.TryAssign(name.View())) {
        const ErrorCode error = added ? ErrorCode::OutOfMemory : added.Error();
        Log::Warning(LogAssetBrowser,
                     "The Asset Browser could not add the new asset item ({Error})",
                     ErrorCodeName(error));
        ClearCreate();
        Rebuild();
        return Result<void>::Failure(error);
    }

    createType_ = type;
    createWith_ = Move(create);
    createKey_ = added.Value();
    createUser_ = user;
    RefreshAssets(true);
    ui::ListView* view = AssetView();
    view->ClearSelection();
    if (auto selected = view->SetItemSelection(createKey_, true); !selected) {
        Log::Warning(LogAssetBrowser, "The Asset Browser could not select the new asset ({Error})",
                     ErrorCodeName(selected.Error()));
    }

    UpdateFooter();
    RequestReveal(createKey_, true, user);
    return Result<void>::Success();
}

void AssetBrowserView::FinishCreateAsset(StringView name, bool create) noexcept {
    const TypeId type = createType_;
    const AssetCreator createWith = Move(createWith_);
    const uint32 user = createUser_;
    const uint32 folder = model_.FindFolderByKey(createFolderKey_.View());
    String path(allocator_);
    const bool built = folder != AssetBrowserNoFolder &&
                       path.TryAssign(model_.Folder(folder)->path.View()).IsOk() &&
                       path.TryAppend("/").IsOk() && path.TryAppend(name).IsOk();
    // 임시 항목은 다시 만든 모델에서 빠진다.
    ClearCreate();
    if (!create) {
        Rebuild();
        return;
    }

    if (!built || kinds_ == nullptr) {
        Log::Warning(LogAssetBrowser, "The Asset Browser could not create the new asset '{Name}'",
                     name);
        Rebuild();
        return;
    }

    const AssetCreateArgs args{.path = path.View(), .type = type};
    auto made = createWith.IsBound() ? createWith.Execute(args) : kinds_->Create(args);
    Rebuild();
    if (!made) {
        // 실패 알림은 만드는 쪽이 했다.
        Log::Info(LogAssetBrowser, "The new asset '{Path}' was not created ({Error})", path.View(),
                  ErrorCodeName(made.Error()));
        return;
    }

    // 만든 에셋을 고르고 보이게 한다(경로는 색인에서 — 만드는 쪽이 다른 빈 경로를 골랐을 수 있다).
    auto found = session_.Service().Index().FindById(made.Value());
    const uint64 key = found ? model_.FindViewKeyByPath(found.Value()->path.View()) : 0;
    ui::ListView* view = AssetView();
    if (key == 0 || !view || !view->FindIndex(key)) {
        Log::Warning(LogAssetBrowser, "The new asset '{Path}' is not listed in the Asset Browser",
                     path.View());
        return;
    }

    view->ClearSelection();
    if (auto selected = view->SetItemSelection(key, true); !selected) {
        Log::Warning(LogAssetBrowser, "The Asset Browser could not select '{Path}' ({Error})",
                     path.View(), ErrorCodeName(selected.Error()));
    }

    UpdateFooter();
    RequestReveal(key, false, user);
}

void AssetBrowserView::RestorePendingCreate() noexcept {
    if (createKey_ == 0) {
        return;
    }

    // 다시 만든 모델에 같은 폴더·이름으로 다시 넣는다(목록 부품 키는 비교 키 해시라 같다).
    const uint32 folder = model_.FindFolderByKey(createFolderKey_.View());
    const uint32 cell = model_.FindTypeIndex(createType_);
    auto added = folder != AssetBrowserNoFolder && cell != AssetBrowserNoType
                     ? model_.AddPendingItem(folder, createName_.View(), cell)
                     : Result<uint64>::Failure(ErrorCode::NotFound);
    if (!added) {
        Log::Warning(LogAssetBrowser,
                     "The new asset item '{Name}' could not be kept after the Asset Browser was "
                     "rebuilt; it is discarded ({Error})",
                     createName_.View(), ErrorCodeName(added.Error()));
        ClearCreate();
        return;
    }

    createKey_ = added.Value();
}

void AssetBrowserView::KeepCreateEditing() noexcept {
    if (createKey_ == 0 || pendingKey_ == createKey_) {
        return;
    }

    AssetBrowserAssetRow* row = AssetRowFor(createKey_);
    const ui::InlineEditableText* editor = row ? row->NameEditor() : nullptr;
    if (editor != nullptr && editor->IsInEditMode()) {
        return;
    }

    // 보기에 없으면(다른 폴더로 갔다) 버린다. 있으면 이름 편집을 다시 연다.
    ui::ListView* view = AssetView();
    if (!view || !view->FindIndex(createKey_)) {
        Log::Info(LogAssetBrowser, "The new asset item '{Name}' left the view and is discarded",
                  createName_.View());
        ClearCreate();
        Rebuild();
        return;
    }

    RequestReveal(createKey_, true, createUser_);
}

void AssetBrowserView::FillNewAssetEntries(ui::MenuBuilder& menu, bool basic,
                                           uint64 folderKey) noexcept {
    if (kinds_ == nullptr) {
        return;
    }

    AssetBrowserView* self = this;
    const uint32 user = menuUser_;
    // 다른 폴더 대상이면(폴더 메뉴 Add/Import) 그 폴더로 간 뒤 만든다(UE도 그 경로로 맞춘 뒤
    // 임시 항목을 넣는다).
    const bool enabled = kinds_ != nullptr && createKey_ == 0 && CanCreateFolderAt(folderKey);
    const auto entry = [self, user, enabled, folderKey](
                           ui::MenuBuilder& target, const AssetBrowserCreateItem& item) noexcept {
        Delegate<void()> execute;
        if (item.creation != 0) {
            const uint64 creation = item.creation;
            execute = Delegate<void()>::CreateLambda([self, creation, user, folderKey]() noexcept {
                if (self->EnterMenuFolder(folderKey)) {
                    self->BeginCreateWith(creation, user);
                }
            });
        } else {
            const TypeId type = item.type;
            execute = Delegate<void()>::CreateLambda([self, type, user, folderKey]() noexcept {
                if (self->EnterMenuFolder(folderKey)) {
                    self->BeginCreateAsset(type, user);
                }
            });
        }

        target.AddEntry(*item.name, {.execute = Move(execute),
                                     .canExecute = Delegate<bool()>::CreateLambda(
                                         [enabled]() noexcept { return enabled; }),
                                     .icon = item.icon});
    };
    const uint32 basicBit = AssetCategoryBit(AssetCategory::Basic);
    if (basic) {
        // Basic 범주 종류다(UE "Create Basic Asset").
        Array<AssetBrowserCreateItem> items(allocator_);
        if (auto listed = ListCreateItems(*kinds_, basicBit, items); !listed) {
            Log::Warning(LogAssetBrowser,
                         "The Asset Browser could not list the basic asset kinds ({Error})",
                         ErrorCodeName(listed.Error()));
            return;
        }

        // 이 묶음은 머리글이 하나라 종류의 묶음을 보지 않고 이름 차례로 넣는다.
        for (const AssetBrowserCreateItem& item : items) {
            entry(menu, item);
        }

        return;
    }

    // Basic 밖 범주마다 하위 메뉴다(UE "Create Advanced Asset" — 만들 수 있는 종류가 있는 범주만).
    for (uint32 at = 0; at < AssetCategoryCount; ++at) {
        const AssetCategory category = AssetCategoryAt(at);
        const uint32 bit = AssetCategoryBit(category);
        if (bit == basicBit) {
            continue;
        }

        if (!HasCreatableKinds(*kinds_, bit)) {
            continue;
        }

        auto fill = ui::MenuFill::TryCreateLambda(
            allocator_, [self, bit, entry](ui::MenuBuilder& sub) noexcept -> Result<void> {
                return FillCreatableKinds(self->allocator_, sub, *self->kinds_, bit, entry);
            });
        if (!fill) {
            Log::Warning(LogAssetBrowser,
                         "The Asset Browser could not add an asset category submenu ({Error})",
                         ErrorCodeName(fill.Error()));
            continue;
        }

        menu.AddSubMenu(AssetCategoryText(category), Move(fill.Value()));
    }
}

bool AssetBrowserView::CheckNewAsset() noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogAssetBrowser, "Shell self-test check failed: {Check}", check);
            passed = false;
        }

        return condition;
    };

    // 만들 수 있는 Basic 종류(셸 LevelAsset)다.
    TypeId type{};
    const uint32 basicBit = AssetCategoryBit(AssetCategory::Basic);
    for (usize at = 0; kinds_ != nullptr && type == TypeId{} && at < kinds_->Count(); ++at) {
        const AssetKindDesc& kind = kinds_->At(at);
        if (kind.create.IsBound() && (kind.categories & basicBit) != 0) {
            type = kind.type;
        }
    }

    const uint32 game = model_.FindFolderByPath(GameMount);
    const uint32 engine = model_.FindFolderByPath(EngineMount);
    if (!expect(type != TypeId{} && game != AssetBrowserNoFolder &&
                    engine != AssetBrowserNoFolder && actions_,
                "a creatable basic asset kind and the /Game and /Engine folders are there")) {
        return passed;
    }

    expect(kinds_->CanOpen(type), "the created asset kind opens on double-click");
    // 켜짐은 New Folder와 같다(/Game에서만).
    Navigate(engine, true);
    expect(!CanCreateAssets(), "new assets are disabled in /Engine");
    Navigate(game, true);
    expect(CanCreateAssets(), "new assets are enabled in /Game");

    // Esc: 임시 항목이 생기고(고름·이름 편집) 버리면 아무것도 남지 않는다.
    const AssetOperationHistory& history = session_.History();
    const usize undoCount = history.UndoCount();
    BeginCreateAsset(type, 0);
    const uint64 first = createKey_;
    const AssetBrowserViewEntry entry = model_.FindEntryByViewKey(first);
    String firstPath(allocator_);
    const bool listed = entry.IsValid() && !entry.folder && model_.ItemAt(entry.index).pending &&
                        firstPath.TryAssign(model_.ItemAt(entry.index).path.View()).IsOk();
    expect(first != 0 && listed && AssetView()->IsSelected(first) && pendingKey_ == first &&
               pendingRename_,
           "a new asset adds a selected temporary item and starts naming it");
    ArrangePendingForSelfTest();
    AssetBrowserAssetRow* row = AssetRowFor(first);
    ui::InlineEditableText* editor = row ? row->NameEditor() : nullptr;
    if (expect(editor != nullptr && editor->IsInEditMode(),
               "the temporary item is in name editing")) {
        editor->ExitEditingMode();
        CommitRename(first, model_.ItemAt(entry.index).Name(), ui::TextCommitReason::Cleared);
    }

    expect(createKey_ == 0 && model_.FindViewKeyByPath(firstPath.View()) == 0 &&
               history.UndoCount() == undoCount,
           "Escape discards the temporary item and makes nothing");

    // 다른 모듈이 준 이름과 만드는 함수다(33.12절 10). 다른 폴더에서 불러도 그 폴더로 간다.
    Navigate(engine, true);
    uint32 calls = 0;
    const auto begin = [this, type, &calls](StringView folder) noexcept {
        return BeginCreate(
            {.folder = folder,
             .name = SelfTestInlineName,
             .type = type,
             .create = AssetCreator::CreateLambda([&calls](const AssetCreateArgs& args) noexcept {
                 calls += args.path.EndsWith(SelfTestInlineName) ? 1u : 0u;
                 return Result<AssetId>::Failure(ErrorCode::Unsupported);
             })});
    };
    expect(begin(EngineMount).Error() == ErrorCode::InvalidArgument && createKey_ == 0,
           "a new asset cannot be named in /Engine");
    if (expect(begin(GameMount).IsOk() && createKey_ != 0 && CurrentFolder() == game,
               "a requested new asset is named in its folder")) {
        expect(begin(GameMount).Error() == ErrorCode::Busy, "only one new asset is named at once");
        ArrangePendingForSelfTest();
        const uint64 third = createKey_;
        row = AssetRowFor(third);
        editor = row ? row->NameEditor() : nullptr;
        if (expect(editor != nullptr && editor->IsInEditMode(),
                   "the requested item is in name editing")) {
            editor->ExitEditingMode();
            CommitRename(third, SelfTestInlineName, ui::TextCommitReason::Enter);
        }

        expect(calls == 1 && createKey_ == 0 && history.UndoCount() == undoCount,
               "Enter calls the given creator once");
    }

    // 먼저 묻는 방법(AssetCreationDesc::begin)은 지금 폴더를 받고, 임시 항목은 아직 없다.
    uint32 asked = 0;
    auto question = kinds_->RegisterCreation(
        {.type = type,
         .displayName = Text(Invariant("Self Test Question")),
         .defaultName = SelfTestInlineName,
         .begin = AssetCreationStarter::CreateLambda(
             [this, &asked](const AssetCreationStart& start) noexcept {
                 asked += start.folder == GameMount && &start.browsing == browsing_ ? 1u : 0u;
             })});
    if (expect(question.IsOk(), "a new asset with a question is registered")) {
        const Span<const AssetKindRegistry::Creation> creations = kinds_->Creations();
        BeginCreateWith(creations[creations.Size() - 1].id, 0);
        expect(asked == 1 && createKey_ == 0,
               "a new asset with a question asks before it is named");
        question.Value().Reset();
    }

    // Enter: 그 이름으로 만들고 고르며, 되돌리기는 지운다.
    String created(allocator_);
    if (!expect(created.TryAppend(GameMount).IsOk() && created.TryAppend("/").IsOk() &&
                    created.TryAppend(SelfTestLevelName).IsOk(),
                "the new asset path is built")) {
        return passed;
    }

    BeginCreateAsset(type, 0);
    const uint64 second = createKey_;
    ArrangePendingForSelfTest();
    row = AssetRowFor(second);
    editor = row ? row->NameEditor() : nullptr;
    if (expect(second != 0 && editor != nullptr && editor->IsInEditMode(),
               "the second temporary item is in name editing")) {
        editor->ExitEditingMode();
        CommitRename(second, SelfTestLevelName, ui::TextCommitReason::Enter);
    }

    const uint64 made = model_.FindViewKeyByPath(created.View());
    const AssetBrowserViewEntry madeEntry = model_.FindEntryByViewKey(made);
    expect(createKey_ == 0 && made != 0 && madeEntry.IsValid() && !madeEntry.folder &&
               !model_.ItemAt(madeEntry.index).pending && AssetView()->IsSelected(made) &&
               history.UndoCount() == undoCount + 1,
           "Enter creates the asset with the typed name and selects it");
    uint32 finished = 0;
    expect(
        actions_->Undo(AssetBrowserActions::DoneCallback::CreateLambda(
                           [&finished](const AssetBrowserActionResult&) noexcept { ++finished; }))
                .IsOk() &&
            finished == 1 && !actions_->IsBusy(),
        "Undo removes the created asset");
    RebuildIfStale();
    expect(model_.FindViewKeyByPath(created.View()) == 0, "the undone asset is no longer listed");
    return passed;
}

} // namespace rocks::editor
