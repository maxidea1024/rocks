#include "AssetBrowserActions.h"

#include "../AssetBrowserGamePath.h"
#include "../AssetBrowserLog.h"
#include "../Model/AssetBrowserModel.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Localization/Loc.h>
#include <UiFramework/Text/CommonText.h>

// Asset Browser 조작 흐름이다(Docs/Design/RocksStrata 22.5절 ST8a5b 1·2·3·4·5).
namespace rocks::editor {

namespace {

constexpr TextLiteral EmptyNameText = Loc("AssetBrowser.Rename.Empty", "The name cannot be empty.");
constexpr TextLiteral SlashNameText =
    Loc("AssetBrowser.Rename.Slash", "The name cannot contain '/'.");
constexpr TextLiteral InvalidNameText =
    Loc("AssetBrowser.Rename.Invalid", "The name is not a valid asset name.");
constexpr TextLiteral TakenNameText =
    Loc("AssetBrowser.Rename.Taken", "An asset or folder with this name already exists here.");

StringView ActionName(AssetBrowserActionKind action) noexcept {
    switch (action) {
    case AssetBrowserActionKind::Rename:
        return "rename";
    case AssetBrowserActionKind::Duplicate:
        return "duplicate";
    case AssetBrowserActionKind::Delete:
        return "delete";
    case AssetBrowserActionKind::Undo:
        return "undo";
    case AssetBrowserActionKind::Redo:
        return "redo";
    case AssetBrowserActionKind::Move:
        return "move";
    case AssetBrowserActionKind::Import:
        return "import";
    case AssetBrowserActionKind::Reimport:
        return "reimport";
    case AssetBrowserActionKind::CreateFolder:
        return "create a folder";
    case AssetBrowserActionKind::DeleteFolder:
        return "delete";
    }

    return "change";
}

constexpr TextLiteral UndoText = ui::CommonText::Undo;
constexpr TextLiteral RedoText = ui::CommonText::Redo;
constexpr TextLiteral UndoOneText = Loc("AssetBrowser.Undo.One", "Undo {Operation} ''{Name}''");
constexpr TextLiteral RedoOneText = Loc("AssetBrowser.Redo.One", "Redo {Operation} ''{Name}''");
constexpr TextLiteral UndoManyText =
    Loc("AssetBrowser.Undo.Many", "Undo {Operation} {Count, plural, one {# Item} other {# Items}}");
constexpr TextLiteral RedoManyText =
    Loc("AssetBrowser.Redo.Many", "Redo {Operation} {Count, plural, one {# Item} other {# Items}}");
// 작업 이름은 "Undo {Operation}" 서식의 인자라(언어에 따라 명사형) 메뉴 동사인 공용 문구와
// 따로 둔다.
constexpr TextLiteral RenameOperationText = Loc("AssetBrowser.Operation.Rename", "Rename");
constexpr TextLiteral MoveOperationText = Loc("AssetBrowser.Operation.Move", "Move");
constexpr TextLiteral DuplicateOperationText = Loc("AssetBrowser.Operation.Duplicate", "Duplicate");
constexpr TextLiteral DeleteOperationText = Loc("AssetBrowser.Operation.Delete", "Delete");
constexpr TextLiteral ImportOperationText = Loc("AssetBrowser.Operation.Import", "Import");
constexpr TextLiteral CreateOperationText = Loc("AssetBrowser.Operation.Create", "Create");
constexpr TextLiteral DeleteFolderOperationText =
    Loc("AssetBrowser.Operation.DeleteFolder", "Delete Folder");

// 같은 부모 폴더 안 이동이면 Rename이다(UE 이름 바꾸기와 같은 동작).
Text OperationText(Allocator& allocator, const AssetOperationStep& step) noexcept {
    switch (step.kind) {
    case AssetOperationKind::Duplicate:
        return DuplicateOperationText;
    case AssetOperationKind::Delete:
        return DeleteOperationText;
    case AssetOperationKind::Import:
        return ImportOperationText;
    case AssetOperationKind::Create:
        return CreateOperationText;
    case AssetOperationKind::RemoveFolder:
        return DeleteFolderOperationText;
    case AssetOperationKind::Move:
        break;
    }

    auto before = ParseLogicalPath(allocator, step.before.View());
    auto after = ParseLogicalPath(allocator, step.after.View());
    const bool rename = before && after && before.Value().Directory() == after.Value().Directory();
    return rename ? Text(RenameOperationText) : Text(MoveOperationText);
}

// path가 folder(논리 경로 또는 비교 키) 아래(자신은 아님)인지다. 대소문자는 가리지 않는다.
bool IsStrictlyBelowFolder(StringView folder, StringView path) noexcept {
    return path.ByteCount() > folder.ByteCount() + 1 &&
           path.StartsWith(folder, StringComparison::IgnoreAsciiCase) &&
           path.Data()[folder.ByteCount()] == '/';
}

// path가 steps의 다른 폴더 지우기 단계 경로 아래인지다(기록 제목이 대상 폴더만 센다).
bool IsUnderRemovedFolder(Span<const AssetOperationStep> steps, StringView path) noexcept {
    for (const AssetOperationStep& step : steps) {
        if (step.kind == AssetOperationKind::RemoveFolder &&
            IsStrictlyBelowFolder(step.before.View(), path)) {
            return true;
        }
    }

    return false;
}

bool ContainsId(Span<const AssetId> ids, AssetId id) noexcept {
    for (const AssetId& candidate : ids) {
        if (candidate == id) {
            return true;
        }
    }

    return false;
}

} // namespace

AssetBrowserActions::AssetBrowserActions(Allocator& allocator, EditorAssetSession& session,
                                         AssetBrowserPrompter& prompter) noexcept
    : allocator_(allocator), session_(session), prompter_(prompter), report_(allocator),
      result_(allocator), paths_(allocator), ids_(allocator), referencers_(allocator),
      folders_(allocator), imports_(allocator), importFailures_(allocator),
      reimportFile_(allocator) {
}

AssetBrowserActions::~AssetBrowserActions() noexcept = default;

namespace {

// 이름 검사 본체다(ValidateName·ValidateNewName 공용). selfKey는 허용할 자기 자신의 비교 키다(새
// 이름이면 빈 값).
bool CheckBrowserName(Allocator& allocator, const AssetBrowserModel& model, StringView directory,
                      StringView selfKey, StringView name, Text& error) noexcept {
    if (name.IsEmpty()) {
        error = EmptyNameText;
        return false;
    }

    if (name.Contains("/")) {
        error = SlashNameText;
        return false;
    }

    String candidate(allocator);
    const bool joined =
        candidate.TryAssign(directory) && candidate.TryAppend("/") && candidate.TryAppend(name);
    auto parsed = joined ? ParseLogicalPath(allocator, candidate.View())
                         : Result<LogicalPath>::Failure(ErrorCode::InvalidArgument);
    if (!parsed) {
        error = InvalidNameText;
        return false;
    }

    // 자기 자신(대소문자만 바꾸기)은 허용한다 — 이동이 이름을 바꾼다.
    const StringView key = parsed.Value().Key();
    if (!selfKey.IsEmpty() && key == selfKey) {
        return true;
    }

    if (model.FindFolderByKey(key) != AssetBrowserNoFolder ||
        model.FindItemByKey(key) != AssetBrowserNoItem) {
        error = TakenNameText;
        return false;
    }

    return true;
}

} // namespace

bool AssetBrowserActions::ValidateName(Allocator& allocator, const AssetBrowserModel& model,
                                       StringView path, StringView name, Text& error) noexcept {
    // 바꿀 항목 경로가 규칙 밖이면(계약 위반) 빈 디렉터리로 합친 후보가 경로 규칙에서 거부된다.
    auto source = ParseLogicalPath(allocator, path);
    return CheckBrowserName(allocator, model, source ? source.Value().Directory() : StringView(),
                            source ? source.Value().Key() : StringView(), name, error);
}

bool AssetBrowserActions::ValidateNewName(Allocator& allocator, const AssetBrowserModel& model,
                                          StringView folder, StringView name,
                                          Text& error) noexcept {
    return CheckBrowserName(allocator, model, folder, {}, name, error);
}

AssetBrowserFailureKind AssetBrowserActions::Classify(AssetBrowserActionKind action,
                                                      ErrorCode error,
                                                      const AssetOperationReport& report) noexcept {
    if (report.droppedStep) {
        return AssetBrowserFailureKind::Stale;
    }

    if (error == ErrorCode::AlreadyExists) {
        return AssetBrowserFailureKind::Occupied;
    }

    if (action == AssetBrowserActionKind::Undo &&
        report.diagnostic.code == AssetDiagnosticCode::ReferencedBy) {
        return AssetBrowserFailureKind::ReferencedSince;
    }

    // 쓰기 잠금(BeginWrite)의 Busy는 진단도 편집 표지도 없다.
    if (error == ErrorCode::Busy && !report.unsavedEdits &&
        report.diagnostic.code == AssetDiagnosticCode::None) {
        return AssetBrowserFailureKind::Locked;
    }

    return AssetBrowserFailureKind::General;
}

Text AssetBrowserActions::HistoryLabel(Allocator& allocator, const AssetOperationRecord* record,
                                       bool undo) noexcept {
    if (record == nullptr || record->steps.IsEmpty()) {
        return undo ? Text(UndoText) : Text(RedoText);
    }

    // 폴더 지우기 단계가 있으면 기록은 "Delete Folder"이고 수는 대상 폴더(다른 폴더 단계 아래가
    // 아닌 것) 수다. 대상이 하나면 그 이름이다(36장 36.3절 11 — 안의 에셋·하위 폴더는 세지 않는다).
    const AssetOperationStep* folder = nullptr;
    usize folderTargets = 0;
    for (const AssetOperationStep& step : record->steps) {
        if (step.kind == AssetOperationKind::RemoveFolder &&
            !IsUnderRemovedFolder(record->steps.View(), step.before.View())) {
            folder = &step;
            ++folderTargets;
        }
    }

    const AssetOperationStep& first = folder != nullptr ? *folder : record->steps[0];
    const usize count = folder != nullptr ? folderTargets : record->steps.Size();
    if (count > 1) {
        return Text::Format(undo ? UndoManyText : RedoManyText,
                            {{"Operation", OperationText(allocator, first)}, {"Count", count}});
    }

    // 이름은 원래 경로의 마지막 마디다(임포트는 before가 OS 경로라 만든 패키지 after — 23.3절 5).
    const StringView named =
        first.kind == AssetOperationKind::Import ? first.after.View() : first.before.View();
    auto before = ParseLogicalPath(allocator, named);
    const StringView name = before ? before.Value().Name() : named;
    return Text::Format(
        undo ? UndoOneText : RedoOneText,
        {{"Operation", OperationText(allocator, first)}, {"Name", Text::FromValue(name)}});
}

Result<void> AssetBrowserActions::Begin(AssetBrowserActionKind action,
                                        DoneCallback&& onDone) noexcept {
    if (busy_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (!token_) {
        auto token = SharedPtr<LifetimeToken>::TryMake(allocator_);
        if (!token) {
            return Result<void>::Failure(token.Error());
        }

        token_ = rocks::Move(token.Value());
    }

    busy_ = true;
    importCancelRequested_ = false;
    importResumePending_ = false;
    importProgressWarned_ = false;
    action_ = action;
    mode_ = AssetDeleteMode::Normal;
    engine_ = false;
    next_ = 0;
    onDone_ = rocks::Move(onDone);
    result_.select.Clear();
    result_.changed = false;
    result_.renameFirst = false;
    paths_.Clear();
    ids_.Clear();
    referencers_.Clear();
    folders_.Clear();
    imports_.Clear();
    importFailures_.Clear();
    reimportFile_.Clear();
    allSet_ = false;
    allOverwrite_ = false;
    discardAsked_ = false;
    report_.Clear();
    return Result<void>::Success();
}

void AssetBrowserActions::Finish() noexcept {
    group_.End();
    busy_ = false;
    // 콜백 안에서 새 동작을 시작해도 되게 상태를 먼저 비운다.
    AssetBrowserActionResult result = rocks::Move(result_);
    result_ = AssetBrowserActionResult(allocator_);
    DoneCallback done = rocks::Move(onDone_);
    (void)done.ExecuteIfBound(result);
}

void AssetBrowserActions::Fail(ErrorCode error, StringView path) noexcept {
    const StringView shown = report_.path.IsEmpty() ? path : report_.path.View();
    Log::Warning(LogAssetBrowser, "The Asset Browser could not {Action} '{Path}' ({Error})",
                 ActionName(action_), shown, ErrorCodeName(error));
    prompter_.ShowFailure({.action = action_,
                           .kind = Classify(action_, error, report_),
                           .path = shown,
                           .error = error,
                           .diagnostic = report_.diagnostic.code});
    Finish();
}

Result<void> AssetBrowserActions::AddSelect(StringView path) noexcept {
    String text(allocator_);
    if (auto assigned = text.TryAssign(path); !assigned) {
        return assigned;
    }

    return result_.select.TryPushBack(rocks::Move(text));
}

Result<void> AssetBrowserActions::CopyPaths(Span<const StringView> paths) noexcept {
    if (auto reserved = paths_.TryReserve(paths.Size()); !reserved) {
        return reserved;
    }

    for (const StringView path : paths) {
        String text(allocator_);
        if (auto assigned = text.TryAssign(path); !assigned) {
            return assigned;
        }

        (void)paths_.TryPushBack(rocks::Move(text));
    }

    return Result<void>::Success();
}

Result<void> AssetBrowserActions::Rename(StringView path, StringView newName,
                                         DoneCallback&& onDone) noexcept {
    if (auto begun = Begin(AssetBrowserActionKind::Rename, rocks::Move(onDone)); !begun) {
        return begun;
    }

    if (auto renamed = session_.Rename(path, newName, report_); !renamed) {
        Fail(renamed.Error(), path);
        return Result<void>::Success();
    }

    result_.changed = true;
    if (!AddSelect(report_.path.View())) {
        Log::Warning(LogAssetBrowser, "The renamed asset '{Path}' could not be selected",
                     report_.path.View());
    }

    Finish();
    return Result<void>::Success();
}

Result<void> AssetBrowserActions::Duplicate(Span<const StringView> paths,
                                            DoneCallback&& onDone) noexcept {
    if (auto begun = Begin(AssetBrowserActionKind::Duplicate, rocks::Move(onDone)); !begun) {
        return begun;
    }

    auto group = session_.BeginGroup();
    if (!group) {
        Fail(group.Error(), paths.IsEmpty() ? StringView() : paths[0]);
        return Result<void>::Success();
    }

    group_ = rocks::Move(group.Value());
    for (const StringView path : paths) {
        if (auto duplicated = session_.Duplicate(path, report_); !duplicated) {
            Fail(duplicated.Error(), path);
            return Result<void>::Success();
        }

        result_.changed = true;
        if (!AddSelect(report_.path.View())) {
            Log::Warning(LogAssetBrowser, "The duplicate '{Path}' could not be selected",
                         report_.path.View());
        }
    }

    result_.renameFirst = paths.Size() == 1 && result_.select.Size() == 1;
    Finish();
    return Result<void>::Success();
}

Result<void> AssetBrowserActions::CreateFolder(StringView path, DoneCallback&& onDone) noexcept {
    if (auto begun = Begin(AssetBrowserActionKind::CreateFolder, rocks::Move(onDone)); !begun) {
        return begun;
    }

    // 쓸 수 있는 곳은 임포트·New Level과 같은 `/Game` 아래다(33.12절 4). 마운트 뿌리 자신은 만들
    // 대상이 아니다.
    if (!IsAssetBrowserGamePath(path) || path == GameMount) {
        Fail(ErrorCode::InvalidArgument, path);
        return Result<void>::Success();
    }

    if (auto added = session_.AddFolder(path); !added) {
        Fail(added.Error(), path);
        return Result<void>::Success();
    }

    result_.changed = true;
    if (!AddSelect(path)) {
        Log::Warning(LogAssetBrowser, "The new folder '{Path}' could not be selected", path);
    }

    Finish();
    return Result<void>::Success();
}

bool AssetBrowserActions::CanMoveTo(const AssetBrowserModel& model, Span<const StringView> paths,
                                    uint32 targetFolder) noexcept {
    const AssetBrowserFolder* target = model.Folder(targetFolder);
    if (target == nullptr || paths.IsEmpty()) {
        return false;
    }

    const StringView targetKey = target->key.View();
    for (const StringView path : paths) {
        const AssetBrowserViewEntry entry = model.FindEntryByViewKey(model.FindViewKeyByPath(path));
        if (!entry.IsValid()) {
            return false;
        }

        StringView key;
        uint32 parent = AssetBrowserNoFolder;
        if (entry.folder) {
            const AssetBrowserFolder& folder = *model.Folder(entry.index);
            key = folder.key.View();
            parent = folder.parent;
            // 마운트 뿌리는 옮기지 않는다.
            if (parent == AssetBrowserNoFolder) {
                return false;
            }
        } else {
            const AssetBrowserItem& item = model.ItemAt(entry.index);
            key = item.key.View();
            parent = item.folder;
        }

        // 다른 마운트·제자리·자기 자신은 거부한다.
        if (model.Folder(parent)->mount != target->mount || parent == targetFolder ||
            key == targetKey) {
            return false;
        }

        // 폴더를 자기 아래로 옮기지 않는다.
        const usize length = key.ByteCount();
        if (entry.folder && targetKey.ByteCount() > length &&
            targetKey.SliceBytes(0, length) == key && targetKey.Data()[length] == '/') {
            return false;
        }
    }

    return true;
}

Result<void> AssetBrowserActions::MoveTo(Span<const StringView> paths, StringView targetFolder,
                                         DoneCallback&& onDone) noexcept {
    if (auto begun = Begin(AssetBrowserActionKind::Move, rocks::Move(onDone)); !begun) {
        return begun;
    }

    auto group = session_.BeginGroup();
    if (!group) {
        Fail(group.Error(), paths.IsEmpty() ? StringView() : paths[0]);
        return Result<void>::Success();
    }

    group_ = rocks::Move(group.Value());
    String target(allocator_);
    for (const StringView path : paths) {
        // 같은 이름으로 대상 폴더 안에 둔다(경로 마지막 구성 요소).
        usize slash = path.ByteCount();
        while (slash > 0 && path.Data()[slash - 1] != '/') {
            --slash;
        }

        const StringView name = path.SliceBytes(slash, path.ByteCount() - slash);
        if (!target.TryAssign(targetFolder) || !target.TryAppend("/") || !target.TryAppend(name)) {
            Fail(ErrorCode::OutOfMemory, path);
            return Result<void>::Success();
        }

        if (auto moved = session_.Move(path, target.View(), report_); !moved) {
            Fail(moved.Error(), path);
            return Result<void>::Success();
        }

        result_.changed = true;
        if (!AddSelect(report_.path.View())) {
            Log::Warning(LogAssetBrowser, "The moved asset '{Path}' could not be selected",
                         report_.path.View());
        }
    }

    Finish();
    return Result<void>::Success();
}

Result<usize> AssetBrowserActions::PrepareDelete() noexcept {
    const usize count = paths_.Size();
    if (auto reserved = ids_.TryReserve(count); !reserved) {
        return Result<usize>::Failure(reserved.Error());
    }

    usize dirty = 0;
    for (const String& path : paths_) {
        AssetId id{};
        if (auto parsed = ParseLogicalPath(allocator_, path.View()); parsed) {
            engine_ = engine_ || parsed.Value().GetMount() == AssetMount::Engine;
            if (auto entry = session_.Service().Index().FindByPath(parsed.Value()); entry) {
                id = entry.Value()->id;
            } else if (auto owner = session_.Packages().FindPathOwner(parsed.Value(), AssetId{});
                       owner) {
                id = owner.Value();
            }
        }

        (void)ids_.TryPushBack(id);
        const EditorPackageInfo* info = id.IsNull() ? nullptr : session_.Packages().Find(id);
        dirty += info != nullptr && info->dirty ? 1 : 0;
    }

    // 고른 것끼리 참조(j가 i를 참조 — j를 먼저 지운다)와 고른 것 밖 참조자를 모은다.
    Array<uint32> pending(allocator_);
    Array<uint64> edges(allocator_);
    if (auto sized = pending.TryResize(count); !sized) {
        return Result<usize>::Failure(sized.Error());
    }

    Array<const AssetIndexEntry*> referencers(allocator_);
    for (usize target = 0; target < count; ++target) {
        if (ids_[target].IsNull()) {
            continue;
        }

        referencers.Clear();
        if (auto listed = session_.Service().Index().Referencers(ids_[target], AllDependencyKinds,
                                                                 referencers);
            !listed) {
            return Result<usize>::Failure(listed.Error());
        }

        for (const AssetIndexEntry* referencer : referencers) {
            usize source = count;
            for (usize at = 0; at < count; ++at) {
                if (at != target && ids_[at] == referencer->id) {
                    source = at;
                    break;
                }
            }

            if (source != count) {
                if (auto pushed = edges.TryPushBack((uint64{source} << 32) | target); !pushed) {
                    return Result<usize>::Failure(pushed.Error());
                }

                ++pending[target];
                continue;
            }

            if (ContainsId(ids_.View(), referencer->id)) {
                continue;
            }

            bool listedAlready = false;
            for (const String& known : referencers_) {
                listedAlready = listedAlready || known.View() == referencer->path.View();
            }

            if (!listedAlready) {
                String text(allocator_);
                if (!text.TryAssign(referencer->path.View()) ||
                    !referencers_.TryPushBack(rocks::Move(text))) {
                    return Result<usize>::Failure(ErrorCode::OutOfMemory);
                }
            }
        }
    }

    // 참조자 먼저 순서다(다른 대상이 참조하지 않는 것부터 — 순환이 남으면 고른 순서, 22.5절 ST8a5b
    // 4·ST8a5a 리뷰 권장 2).
    Array<uint32> order(allocator_);
    Array<bool> placed(allocator_);
    if (!order.TryReserve(count) || !placed.TryResize(count)) {
        return Result<usize>::Failure(ErrorCode::OutOfMemory);
    }

    while (order.Size() < count) {
        usize pick = count;
        for (usize at = 0; at < count && pick == count; ++at) {
            if (!placed[at] && pending[at] == 0) {
                pick = at;
            }
        }

        for (usize at = 0; at < count && pick == count; ++at) {
            if (!placed[at]) {
                pick = at;
            }
        }

        placed[pick] = true;
        (void)order.TryPushBack(static_cast<uint32>(pick));
        for (const uint64 edge : edges) {
            const usize to = static_cast<usize>(edge & 0xFFFFFFFFu);
            if ((edge >> 32) == pick && pending[to] != 0) {
                --pending[to];
            }
        }
    }

    Array<String> paths(allocator_);
    Array<AssetId> ids(allocator_);
    if (!paths.TryReserve(count) || !ids.TryReserve(count)) {
        return Result<usize>::Failure(ErrorCode::OutOfMemory);
    }

    for (const uint32 at : order) {
        (void)paths.TryPushBack(rocks::Move(paths_[at]));
        (void)ids.TryPushBack(ids_[at]);
    }

    paths_ = rocks::Move(paths);
    ids_ = rocks::Move(ids);
    return Result<usize>::Success(dirty);
}

Result<void> AssetBrowserActions::Delete(Span<const StringView> paths,
                                         DoneCallback&& onDone) noexcept {
    if (auto begun = Begin(AssetBrowserActionKind::Delete, rocks::Move(onDone)); !begun) {
        return begun;
    }

    if (auto copied = CopyPaths(paths); !copied) {
        Fail(copied.Error(), paths.IsEmpty() ? StringView() : paths[0]);
        return Result<void>::Success();
    }

    StartDelete();
    return Result<void>::Success();
}

void AssetBrowserActions::StartDelete() noexcept {
    auto dirty = PrepareDelete();
    if (!dirty) {
        Fail(dirty.Error(), paths_.IsEmpty() ? StringView() : paths_[0].View());
        return;
    }

    if (dirty.Value() == 0) {
        AskDelete();
        return;
    }

    // 저장하지 않은 편집은 항목마다 묻지 않고 한 번 묻는다(22.5절 ST8a5b 4).
    prompter_.ConfirmDiscard(dirty.Value(), AssetBrowserPrompter::ConfirmCallback::CreateWeakLambda(
                                                token_, [this](bool discard) noexcept {
                                                    if (!discard) {
                                                        Finish();
                                                        return;
                                                    }

                                                    mode_ = AssetDeleteMode::DiscardChanges;
                                                    AskDelete();
                                                }));
}

Result<void> AssetBrowserActions::CollectFolderDelete(Span<const StringView> folders,
                                                      Array<StringView>& targets) noexcept {
    // 비교 키로 조상 대상만 남긴다(같은 폴더가 두 번이면 앞의 것).
    Array<String> keys(allocator_);
    if (auto reserved = keys.TryReserve(folders.Size()); !reserved) {
        return reserved;
    }

    for (const StringView folder : folders) {
        auto parsed = ParseLogicalPath(allocator_, folder);
        if (!parsed || !IsAssetBrowserGamePath(folder) || folder == GameMount) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        String key(allocator_);
        if (auto assigned = key.TryAssign(parsed.Value().Key()); !assigned) {
            return assigned;
        }

        (void)keys.TryPushBack(rocks::Move(key));
    }

    Array<StringView> targetKeys(allocator_);
    for (usize at = 0; at < folders.Size(); ++at) {
        bool covered = false;
        for (usize other = 0; other < folders.Size() && !covered; ++other) {
            const StringView otherKey = keys[other].View();
            covered = other != at && (IsStrictlyBelowFolder(otherKey, keys[at].View()) ||
                                      (other < at && otherKey == keys[at].View()));
        }

        if (!covered &&
            (!targets.TryPushBack(folders[at]) || !targetKeys.TryPushBack(keys[at].View()))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    const AssetIndex& index = session_.Service().Index();
    Array<const AssetIndexEntry*> entries(allocator_);
    for (const StringView target : targets) {
        if (auto listed = index.ListUnder(target, true, entries); !listed) {
            return listed;
        }
    }

    for (const AssetIndexEntry* entry : entries) {
        String path(allocator_);
        if (!path.TryAssign(entry->path.View()) || !paths_.TryPushBack(rocks::Move(path))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    // 대상과 그 아래 폴더 기록을 깊은 것(긴 경로)부터 둔다 — 자손 경로는 늘 조상보다 길다.
    Array<const AssetIndexFolder*> records(allocator_);
    if (auto listed = index.Folders(AssetMount::Game, records); !listed) {
        return listed;
    }

    for (const AssetIndexFolder* record : records) {
        bool under = false;
        for (const StringView key : targetKeys) {
            under = under || record->key.View() == key ||
                    IsStrictlyBelowFolder(key, record->key.View());
        }

        if (!under) {
            continue;
        }

        usize at = 0;
        while (at < folders_.Size() &&
               folders_[at].View().ByteCount() >= record->path.View().ByteCount()) {
            ++at;
        }

        String path(allocator_);
        if (!path.TryAssign(record->path.View()) || !folders_.TryInsert(rocks::Move(path), at)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    // 대상마다 폴더 기록이 있어야 한다(없으면 지울 것이 없는 것처럼 조용히 끝내지 않는다).
    for (usize at = 0; at < targets.Size(); ++at) {
        bool recorded = false;
        for (const String& folder : folders_) {
            recorded = recorded ||
                       (folder.View().ByteCount() == targets[at].ByteCount() &&
                        folder.View().StartsWith(targets[at], StringComparison::IgnoreAsciiCase));
        }

        if (!recorded) {
            Log::Warning(LogAssetBrowser, "The folder '{Path}' is not in the asset index",
                         targets[at]);
            return Result<void>::Failure(ErrorCode::NotFound);
        }
    }

    return Result<void>::Success();
}

Result<void> AssetBrowserActions::DeleteFolders(Span<const StringView> folders,
                                                DoneCallback&& onDone) noexcept {
    if (auto begun = Begin(AssetBrowserActionKind::DeleteFolder, rocks::Move(onDone)); !begun) {
        return begun;
    }

    const StringView first = folders.IsEmpty() ? StringView() : folders[0];
    Array<StringView> targets(allocator_);
    auto collected = folders.IsEmpty() ? Result<void>::Failure(ErrorCode::InvalidArgument)
                                       : CollectFolderDelete(folders, targets);
    if (!collected) {
        Fail(collected.Error(), first);
        return Result<void>::Success();
    }

    // 빈 폴더만이면 묻지 않는다(UE와 같다).
    if (paths_.IsEmpty()) {
        RunFolderRemoval();
        return Result<void>::Success();
    }

    prompter_.ConfirmDeleteFolders({.count = targets.Size(), .path = targets[0]},
                                   AssetBrowserPrompter::ConfirmCallback::CreateWeakLambda(
                                       token_, [this](bool confirmed) noexcept {
                                           if (!confirmed) {
                                               Finish();
                                               return;
                                           }

                                           StartDelete();
                                       }));
    return Result<void>::Success();
}

void AssetBrowserActions::RunFolderRemoval() noexcept {
    if (!group_.IsActive()) {
        auto group = session_.BeginGroup();
        if (!group) {
            Fail(group.Error(), folders_.IsEmpty() ? StringView() : folders_[0].View());
            return;
        }

        group_ = rocks::Move(group.Value());
    }

    // 남긴 폴더의 조상은 비어 있지 않으므로 건너뛴다(깊은 것부터라 자손이 먼저 온다).
    Array<StringView> kept(allocator_);
    for (const String& folder : folders_) {
        bool keep = false;
        for (const StringView child : kept) {
            keep = keep || IsStrictlyBelowFolder(folder.View(), child);
        }

        if (keep) {
            continue;
        }

        report_.Clear();
        auto removed = session_.RemoveFolder(folder.View(), report_);
        if (removed) {
            result_.changed = true;
            continue;
        }

        if (removed.Error() != ErrorCode::AlreadyExists) {
            Fail(removed.Error(), folder.View());
            return;
        }

        if (report_.id.IsNull()) {
            Log::Warning(LogAssetBrowser,
                         "The folder '{Path}' still has files that are not assets; it was kept",
                         folder.View());
        } else {
            Log::Warning(LogAssetBrowser,
                         "The folder '{Path}' holds an unsaved new asset; it was kept",
                         folder.View());
        }

        if (auto pushed = kept.TryPushBack(folder.View()); !pushed) {
            Fail(pushed.Error(), folder.View());
            return;
        }
    }

    Finish();
}

void AssetBrowserActions::AskDelete() noexcept {
    const usize shown = referencers_.Size() < AssetBrowserReferencerListLimit
                            ? referencers_.Size()
                            : AssetBrowserReferencerListLimit;
    const AssetBrowserDeletePrompt prompt{.count = paths_.Size(),
                                          .referencers =
                                              Span<const String>(referencers_.Data(), shown),
                                          .hiddenReferencers = referencers_.Size() - shown,
                                          .engine = engine_};
    prompter_.ConfirmDelete(prompt, AssetBrowserPrompter::DeleteCallback::CreateWeakLambda(
                                        token_, [this](AssetBrowserDeleteChoice choice) noexcept {
                                            if (choice == AssetBrowserDeleteChoice::Cancel) {
                                                Finish();
                                                return;
                                            }

                                            if (choice == AssetBrowserDeleteChoice::ForceDelete) {
                                                mode_ = DiscardsChanges(mode_)
                                                            ? AssetDeleteMode::ForceDiscardChanges
                                                            : AssetDeleteMode::Force;
                                            }

                                            RunDelete();
                                        }));
}

void AssetBrowserActions::RunDelete() noexcept {
    if (!group_.IsActive()) {
        auto group = session_.BeginGroup();
        if (!group) {
            Fail(group.Error(), paths_.IsEmpty() ? StringView() : paths_[0].View());
            return;
        }

        group_ = rocks::Move(group.Value());
    }

    while (next_ < paths_.Size()) {
        const StringView path = paths_[next_].View();
        auto deleted = session_.Delete(path, mode_, report_, ids_.View());
        if (deleted) {
            result_.changed = true;
            if (!report_.recorded) {
                Log::Warning(LogAssetBrowser,
                             "The delete of '{Path}' was not recorded for undo; it cannot be "
                             "undone",
                             path);
            }

            ++next_;
            continue;
        }

        // 확인한 뒤 dirty가 된 패키지는 그 항목에 한 번 더 묻는다.
        if (report_.unsavedEdits && !DiscardsChanges(mode_)) {
            prompter_.ConfirmDiscard(1, AssetBrowserPrompter::ConfirmCallback::CreateWeakLambda(
                                            token_, [this](bool discard) noexcept {
                                                if (!discard) {
                                                    Finish();
                                                    return;
                                                }

                                                mode_ = ForcesDelete(mode_)
                                                            ? AssetDeleteMode::ForceDiscardChanges
                                                            : AssetDeleteMode::DiscardChanges;
                                                RunDelete();
                                            }));
            return;
        }

        Fail(deleted.Error(), path);
        return;
    }

    // 폴더 삭제는 에셋을 모두 지운 뒤에만 폴더로 간다(36.3절 12 — UE와 같다).
    if (action_ == AssetBrowserActionKind::DeleteFolder) {
        RunFolderRemoval();
        return;
    }

    Finish();
}

Result<void> AssetBrowserActions::CollectReplaySelect(bool undo) noexcept {
    const AssetOperationHistory& history = session_.History();
    const AssetOperationRecord* record = undo ? history.PeekUndo() : history.PeekRedo();
    if (record == nullptr) {
        return Result<void>::Success();
    }

    for (const AssetOperationStep& step : record->steps) {
        StringView path;
        // 되돌린 복제·임포트·만들기는 고를 것이 없다(만든 패키지가 휴지통으로 갔다).
        if (undo && !CreatesPackage(step.kind)) {
            path = step.before.View();
        } else if (!undo && step.kind != AssetOperationKind::Delete) {
            path = step.after.View();
        }

        if (!path.IsEmpty()) {
            if (auto added = AddSelect(path); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> AssetBrowserActions::Undo(DoneCallback&& onDone) noexcept {
    if (auto begun = Begin(AssetBrowserActionKind::Undo, rocks::Move(onDone)); !begun) {
        return begun;
    }

    // 할 것이 없으면 조용히 끝난다(단축키를 눌렀을 뿐이다).
    if (!session_.History().CanUndo()) {
        Finish();
        return Result<void>::Success();
    }

    if (!CollectReplaySelect(true)) {
        Log::Warning(LogAssetBrowser, "The undone assets could not be selected");
        result_.select.Clear();
    }

    RunReplay();
    return Result<void>::Success();
}

Result<void> AssetBrowserActions::Redo(DoneCallback&& onDone) noexcept {
    if (auto begun = Begin(AssetBrowserActionKind::Redo, rocks::Move(onDone)); !begun) {
        return begun;
    }

    if (!session_.History().CanRedo()) {
        Finish();
        return Result<void>::Success();
    }

    if (!CollectReplaySelect(false)) {
        Log::Warning(LogAssetBrowser, "The redone assets could not be selected");
        result_.select.Clear();
    }

    RunReplay();
    return Result<void>::Success();
}

void AssetBrowserActions::RunReplay() noexcept {
    const bool undo = action_ == AssetBrowserActionKind::Undo;
    auto replayed = undo ? session_.Undo(report_, mode_) : session_.Redo(report_, mode_);
    if (replayed) {
        result_.changed = true;
        Finish();
        return;
    }

    // 중간에 멈췄어도 앞 단계는 바뀌었을 수 있다 — 모델을 다시 만든다.
    result_.changed = true;
    if (report_.unsavedEdits && !DiscardsChanges(mode_)) {
        prompter_.ConfirmDiscard(1, AssetBrowserPrompter::ConfirmCallback::CreateWeakLambda(
                                        token_, [this](bool discard) noexcept {
                                            if (!discard) {
                                                Finish();
                                                return;
                                            }

                                            mode_ = AssetDeleteMode::DiscardChanges;
                                            RunReplay();
                                        }));
        return;
    }

    Fail(replayed.Error(), StringView());
}

} // namespace rocks::editor
