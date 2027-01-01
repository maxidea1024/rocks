#include "ShellAssetEditing.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Notifications/EditorNotifications.h>

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/OpenedPackages.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/EditableContent.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Documents/AutosaveService.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <Localization/Loc.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::editor {

namespace {

// 함께 저장 알림 글자다(Docs/Design/MeshEditor 10.11절 4).
constexpr TextLiteral AlsoSavedOneText =
    Loc("Shell.AssetSave.AlsoSavedOne", "Saved {Name} and {Other}");
constexpr TextLiteral AlsoSavedManyText =
    Loc("Shell.AssetSave.AlsoSavedMany", "Saved {Name} and {Count} other assets");

// 논리 경로의 마지막 이름이다.
StringView AssetNameOf(StringView path) noexcept {
    usize start = path.ByteCount();
    while (start > 0 && path.Data()[start - 1] != '/') {
        --start;
    }

    return path.SliceBytes(start, path.ByteCount() - start);
}

} // namespace

ShellAssetEditing::ShellAssetEditing(Allocator& allocator, EditorAssetSession& assets,
                                     EditorLevelSession& levels,
                                     const AssetPreSaveHooks* preSave) noexcept
    : assets_(assets), levels_(levels), allocator_(allocator),
      editing_(allocator, assets.Packages(), levels.Documents(), {}, preSave) {
}

ShellAssetEditing::~ShellAssetEditing() noexcept {
    (void)SetAutosave(nullptr);
    if (assets_.ReimportEditing() == &editing_) {
        assets_.SetReimportEditing(nullptr);
    }

    // 멤버 소멸 순서(GraphCommands → GraphEditing → AssetEditing)를 그대로 따른다 — 여기서
    // 명시한다.
    graphCommands_ = UniquePtr<GraphCommands>();
    graphs_ = UniquePtr<GraphEditing>();
}

Result<void> ShellAssetEditing::Start() noexcept {
    if (auto started = editing_.Start(); !started) {
        return started;
    }

    // 열린 다른 에셋이 가리키는 에셋도 콘텐츠 브라우저가 재임포트할 수 있게 한다(Docs/Design/Font
    // 14.6절 4).
    assets_.SetReimportEditing(&editing_);
    if (auto graphs = StartGraphs(); !graphs) {
        Log::Error(LogEditorFramework,
                   "Graph editing could not start ({Error}); graph editors cannot open",
                   ErrorCodeName(graphs.Error()));
    }

    return Result<void>::Success();
}

Result<void> ShellAssetEditing::StartGraphs() noexcept {
    auto graphs =
        UniquePtr<GraphEditing>::TryMake(allocator_, allocator_, editing_, levels_.Documents());
    if (!graphs) {
        return Result<void>::Failure(graphs.Error());
    }

    if (auto started = graphs.Value()->Start(); !started) {
        return started;
    }

    auto commands = UniquePtr<GraphCommands>::TryMake(allocator_, *graphs.Value());
    if (!commands) {
        return Result<void>::Failure(commands.Error());
    }

    graphs_ = Move(graphs.Value());
    graphCommands_ = Move(commands.Value());
    return Result<void>::Success();
}

Result<AssetDocument*> ShellAssetEditing::Open(AssetId id, AssetDiagnostic* failure) noexcept {
    if (!editing_.IsStarted()) {
        return Result<AssetDocument*>::Failure(ErrorCode::NotReady);
    }

    if (AssetDocument* existing = editing_.FindDocument(id)) {
        if (auto marked = MarkReadOnlyContent(assets_.Packages(), id); !marked) {
            return Result<AssetDocument*>::Failure(marked.Error());
        }

        return Result<AssetDocument*>::Success(existing);
    }

    // 문서가 실패하면 이 호출이 연 패키지(에셋과 그 의존 닫힘)만 닫는다.
    EditorPackageSet& set = assets_.Packages();
    OpenedPackages opening(allocator_, set);
    if (auto begun = opening.Begin(); !begun) {
        return Result<AssetDocument*>::Failure(begun.Error());
    }

    if (set.Find(id) == nullptr) {
        if (auto opened = set.Open(id, nullptr, failure); !opened) {
            return Result<AssetDocument*>::Failure(opened.Error());
        }
    }

    // 쓸 수 없는 콘텐츠(`/Engine`)는 읽기 전용으로 연다(MaterialEditor 5.7절 ME1b4 세부 2 — 문서·
    // 그래프 모델·Save·편집 명령이 IsReadOnly(패키지 readOnly·writeProtected)를 따른다). 편집기
    // 집합(protectEngineContent)은 열 때 이미 보호한다 — 이 표시는 설정이 꺼진 집합에서도 창이
    // 같게 동작하게 한다. 문서를 만들기 전에 표시한다.
    const Result<bool> marked = MarkReadOnlyContent(set, id);
    auto document =
        marked ? editing_.OpenDocument(id) : Result<AssetDocument*>::Failure(marked.Error());

    if (document) {
        opening.Keep();
    }

    return document;
}

Result<void> ShellAssetEditing::Save(AssetId id, AssetDiagnostic* failure,
                                     Array<AssetId>* alsoSaved,
                                     Span<const EditorApprovedDrop> approvedDrops) noexcept {
    if (alsoSaved != nullptr) {
        alsoSaved->Clear();
    }

    if (!editing_.IsStarted()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto scope = assets_.BeginWrite();
    if (!scope) {
        return Result<void>::Failure(scope.Error());
    }

    Array<AssetId> own(allocator_);
    Array<AssetId>& also = alsoSaved != nullptr ? *alsoSaved : own;
    EditorSaveOptions options;
    options.approvedDrops = approvedDrops;
    auto saved = editing_.Save(id, scope.Value().Lock(), options, nullptr, failure, &also);
    // 앞서 저장한 것은 id가 실패해도 저장됐다.
    for (const AssetId each : also) {
        ForgetAutosave(each);
    }

    if (saved) {
        ForgetAutosave(id);
    }

    return saved;
}

void ShellAssetEditing::ForgetAutosave(AssetId id) noexcept {
    if (autosave_ == nullptr || !autosave_->IsStarted()) {
        return;
    }

    if (auto forgot = autosave_->ForgetPackage(id); !forgot) {
        Log::Warning(LogEditorFramework,
                     "The autosave entry of a saved asset could not be removed ({Error}); the next "
                     "autosave tick removes it",
                     ErrorCodeName(forgot.Error()));
    }
}

StringView ShellAssetEditing::PathOf(AssetId id) const noexcept {
    if (auto indexed = assets_.Service().Index().FindById(id); indexed) {
        return indexed.Value()->path.View();
    }

    const EditorPackageInfo* info = assets_.Packages().Find(id);
    return info != nullptr ? info->logicalPath.View() : StringView();
}

StringView ShellAssetEditing::FailedFirstPath(AssetId id,
                                              const AssetDiagnostic& failure) const noexcept {
    return failure.asset.IsNull() || failure.asset == id ? StringView() : PathOf(failure.asset);
}

void ShellAssetEditing::ReportAlsoSaved(AssetId id, Span<const AssetId> also, bool saved) noexcept {
    if (also.IsEmpty()) {
        return;
    }

    for (const AssetId each : also) {
        Log::Info(LogEditorFramework,
                  "'{Other}' was saved before '{Path}' because the two belong together",
                  PathOf(each), PathOf(id));
    }

    // id가 실패했으면 실패 창이 뜬다 — 저장됐다는 알림을 함께 띄우지 않는다.
    if (!saved || notifications_ == nullptr) {
        return;
    }

    ui::NotificationInfo info(allocator_);
    const Text name = Text::FromValue(AssetNameOf(PathOf(id)));
    info.text =
        also.Size() == 1
            ? Text::Format(AlsoSavedOneText,
                           {{"Name", name.Clone()},
                            {"Other", Text::FromValue(AssetNameOf(PathOf(also[0])))}})
            : Text::Format(AlsoSavedManyText,
                           {{"Name", name.Clone()}, {"Count", static_cast<uint64>(also.Size())}});
    info.defaultState = ui::NotificationCompletionState::Success;
    // 원인은 Add가 Warning으로 남긴다(STD93).
    (void)notifications_->Add(Move(info));
}

Result<void> ShellAssetEditing::CancelInteractions(const AssetDocument& document) noexcept {
    if (graphCommands_) {
        // 열린 bracket(노드 끌기 등)이 남은 문서를 닫으면 GraphCommands를 부술 때 Fatal이다.
        if (auto canceled = graphCommands_->CancelDocumentInteractions(document.Id()); !canceled) {
            return Result<void>::Failure(canceled.Error());
        }
    }

    // 슬라이더 등을 끄는 도중 화면이 없어지면 끌기를 끝낼 곳이 없다. 시작 값으로 되돌린다.
    if (auto canceled = Commands().CancelDocumentDrags(document.Id()); !canceled) {
        return Result<void>::Failure(canceled.Error());
    }

    return Result<void>::Success();
}

Result<void> ShellAssetEditing::CloseDocument(AssetDocument& document) noexcept {
    if (auto canceled = CancelInteractions(document); !canceled) {
        return canceled;
    }

    return editing_.CloseDocument(document);
}

Result<void> ShellAssetEditing::DirtyPackages(Array<AssetId>& out) const noexcept {
    EditorPackageSet& set = assets_.Packages();
    // 되돌린 재임포트의 출력을 지금 문서가 다시 가리킬 수 있다. 세지 못하면 저장할 것을 빠뜨릴 수
    // 있으므로 실패한다.
    if (auto synced = set.SyncReferences(); !synced) {
        return synced;
    }

    const AssetId level = levels_.LevelId();
    for (usize at = 0; at < set.Count(); ++at) {
        const EditorPackageInfo& info = set.At(at);
        // 저장할 수 없는 패키지(readOnly·writeProtected — `/Engine`)는 묻지 않는다: 저장이 언제나
        // 거부되고 첫 실패가 나머지 저장을 멈춘다. dirty는 열 때 원본 재구성 hook이 만든 것이라
        // 버려도 파일은 그대로다.
        if (info.dirty && info.id != level && !info.readOnly && !info.writeProtected) {
            if (auto pushed = out.TryPushBack(info.id); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> ShellAssetEditing::SetAutosave(AutosaveService* autosave) noexcept {
    if (autosave == autosave_) {
        return Result<void>::Success();
    }

    if (autosave_ != nullptr) {
        autosave_->RemoveParticipant(editing_.Autosave());
        autosave_ = nullptr;
    }

    if (autosave != nullptr) {
        if (auto added = autosave->AddParticipant(editing_.Autosave()); !added) {
            return added;
        }

        autosave_ = autosave;
    }

    return Result<void>::Success();
}

EditCommands& ShellAssetEditing::Commands() noexcept {
    return levels_.Commands();
}

} // namespace rocks::editor
