#include "ShellAssetEditing.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/EditableContent.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Documents/AutosaveService.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>

namespace rocks::editor {

ShellAssetEditing::ShellAssetEditing(Allocator& allocator, EditorAssetSession& assets,
                                     EditorLevelSession& levels,
                                     const AssetPreSaveHooks* preSave) noexcept
    : assets_(assets), levels_(levels), allocator_(allocator),
      editing_(allocator, assets.Packages(), levels.Documents(), {}, preSave) {
}

ShellAssetEditing::~ShellAssetEditing() noexcept {
    (void)SetAutosave(nullptr);
    // 멤버 소멸 순서(GraphCommands → GraphEditing → AssetEditing)를 그대로 따른다 — 여기서
    // 명시한다.
    graphCommands_ = UniquePtr<GraphCommands>();
    graphs_ = UniquePtr<GraphEditing>();
}

Result<void> ShellAssetEditing::Start() noexcept {
    if (auto started = editing_.Start(); !started) {
        return started;
    }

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

    // 열기 전에 열린 id(id 순)를 적어 둔다 — 문서가 실패하면 이 호출이 연 패키지(에셋과 그 의존
    // 닫힘)만 닫는다(EditorPackageSet::CloseOpened).
    EditorPackageSet& set = assets_.Packages();
    const bool wasOpen = set.Find(id) != nullptr;
    Array<AssetId> before(allocator_);
    if (auto reserved = before.TryReserve(set.Count()); !reserved) {
        return Result<AssetDocument*>::Failure(reserved.Error());
    }

    for (usize at = 0; at < set.Count(); ++at) {
        (void)before.TryPushBack(set.At(at).id);
    }

    if (!wasOpen) {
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

    if (!document && !wasOpen) {
        // 이 호출이 연 패키지만 닫는다(깨끗하다 — 닫기 실패는 열린 채 남을 뿐이다).
        if (auto closed = set.CloseOpened(before.View()); !closed) {
            Log::Warning(LogEditorFramework,
                         "The packages opened for an asset window ({Id}) could not be closed after "
                         "the document failed ({Error})",
                         id, ErrorCodeName(closed.Error()));
        }
    }

    return document;
}

Result<void> ShellAssetEditing::Save(AssetId id, AssetDiagnostic* failure) noexcept {
    if (!editing_.IsStarted()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto scope = assets_.BeginWrite();
    if (!scope) {
        return Result<void>::Failure(scope.Error());
    }

    auto saved = editing_.Save(id, scope.Value().Lock(), {}, nullptr, failure);
    if (saved && autosave_ != nullptr && autosave_->IsStarted()) {
        if (auto forgot = autosave_->ForgetPackage(id); !forgot) {
            Log::Warning(LogEditorFramework,
                         "The autosave entry of a saved asset could not be removed ({Error}); the "
                         "next autosave tick removes it",
                         ErrorCodeName(forgot.Error()));
        }
    }

    return saved;
}

Result<void> ShellAssetEditing::CloseDocument(AssetDocument& document) noexcept {
    if (graphCommands_) {
        // 열린 bracket(노드 끌기 등)이 남은 문서를 닫으면 GraphCommands를 부술 때 Fatal이다.
        if (auto canceled = graphCommands_->CancelDocumentInteractions(document.Id()); !canceled) {
            return Result<void>::Failure(canceled.Error());
        }
    }

    return editing_.CloseDocument(document);
}

Result<void> ShellAssetEditing::DirtyPackages(Array<AssetId>& out) const noexcept {
    const EditorPackageSet& set = assets_.Packages();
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
