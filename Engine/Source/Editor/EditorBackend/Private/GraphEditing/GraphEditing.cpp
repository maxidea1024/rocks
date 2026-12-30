#include <EditorBackend/GraphEditing/GraphEditing.h>

#include "GraphPatchStep.h"
#include "GraphRegistryWatch.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/EditorBackendLog.h>
#include <Platform/Fatal.h>

namespace rocks::editor {

namespace {

// 객체 조회 오류를 Open의 오류로 바꾼다(타입이 다르면 결합이 맞지 않는 것 — InvalidArgument).
ErrorCode GraphFieldsError(ErrorCode error) noexcept {
    return error == ErrorCode::TypeMismatch ? ErrorCode::InvalidArgument : error;
}

// keys에 domain 종류가 있는지다(등록표 변경이 이 문서에 닿는지).
bool TouchesDomain(Span<const nodegraph::NodeTypeKey> keys, Name domain) noexcept {
    for (const nodegraph::NodeTypeKey& key : keys) {
        if (key.domain == domain) {
            return true;
        }
    }

    return false;
}

} // namespace

GraphEditing::GraphEditing(Allocator& allocator, AssetEditing& assets,
                           EditDocuments& documents) noexcept
    : allocator_(allocator), assets_(assets), documents_(documents), sessions_(allocator),
      watches_(allocator), listeners_(allocator) {
}

GraphEditing::~GraphEditing() {
    // 세션을 가리키는 기록 단계가 세션보다 오래 남지 않게 기록부를 먼저 비운다(열린 패키지가 있는
    // 종료 — 8.7절).
    if (!sessions_.IsEmpty()) {
        if (auto reset = History().Reset(); !reset) {
            platform::Fatal("Graph editing is destroyed while its transaction history cannot be "
                            "reset (an open transaction, applying or notifying); its graph steps "
                            "would outlive their "
                            "sessions");
        }
    }

    // 화면 모델이 세션에서 손을 떼게 알린다(소멸 — 남은 세션 모두).
    for (usize index = sessions_.Size(); index > 0; --index) {
        NotifySessionClosing(*sessions_[index - 1]);
    }

    sessions_.Clear();
    for (const UniquePtr<detail::GraphRegistryWatch>& watch : watches_) {
        watch->Registry().RemoveListener(*watch);
    }

    watches_.Clear();
    if (started_) {
        assets_.RemoveListener(*this);
    }
}

Result<void> GraphEditing::Start() noexcept {
    if (started_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto added = assets_.AddListener(*this); !added) {
        return added;
    }

    started_ = true;
    return Result<void>::Success();
}

Result<GraphEditSession*> GraphEditing::Open(DocumentId id, ObjectHandle object,
                                             const GraphBinding& binding) noexcept {
    if (!started_) {
        return Result<GraphEditSession*>::Failure(ErrorCode::NotReady);
    }

    EditDocument* document = documents_.Find(id);
    if (document == nullptr) {
        return Result<GraphEditSession*>::Failure(ErrorCode::NotFound);
    }

    AssetDocument* asset = document->AsAssetDocument();
    if (asset == nullptr) {
        return Result<GraphEditSession*>::Failure(ErrorCode::Unsupported);
    }

    TransactionHistory& history = document->History();
    if (&history != &History()) {
        return Result<GraphEditSession*>::Failure(ErrorCode::Unsupported);
    }

    if (auto entered = history.CheckCommandEntry(); !entered) {
        return Result<GraphEditSession*>::Failure(entered.Error());
    }

    if (auto idle = history.CheckIdle(); !idle) {
        return Result<GraphEditSession*>::Failure(idle.Error());
    }

    // 등록표 변경 반영·세션 닫힘 통지 중에는 세션 표를 바꾸지 않는다(그 반복이 표를 돈다).
    if (dispatching_ > 0) {
        return Result<GraphEditSession*>::Failure(ErrorCode::Busy);
    }

    if (GraphEditSession* existing = Find(asset->GetAssetId(), object); existing != nullptr) {
        if (!(existing->Binding() == binding)) {
            return Result<GraphEditSession*>::Failure(ErrorCode::InvalidArgument);
        }

        return Result<GraphEditSession*>::Success(existing);
    }

    if (!binding.IsValid() || !document->Contains(object)) {
        return Result<GraphEditSession*>::Failure(ErrorCode::InvalidArgument);
    }

    // 읽은 문서의 Name은 에셋 Registry pool의 것이다 — 등록표가 다른 pool이면 조회가 맞지 않는다.
    NamePool* objectNames = history.Registry().Names();
    if (objectNames != nullptr && objectNames != &binding.registry->Names()) {
        return Result<GraphEditSession*>::Failure(ErrorCode::InvalidArgument);
    }

    auto fields = binding.fields(history.Registry(), history.Access(), object);
    if (!fields) {
        return Result<GraphEditSession*>::Failure(GraphFieldsError(fields.Error()));
    }

    if (auto reserved = sessions_.TryReserve(sessions_.Size() + 1); !reserved) {
        return Result<GraphEditSession*>::Failure(reserved.Error());
    }

    if (auto watched = Watch(*binding.registry); !watched) {
        return Result<GraphEditSession*>::Failure(watched.Error());
    }

    auto made =
        UniquePtr<GraphEditSession>::TryMake(allocator_, allocator_, history, assets_.Set(),
                                             asset->GetAssetId(), object, binding, fields.Value());
    if (!made) {
        Unwatch(*binding.registry);
        return Result<GraphEditSession*>::Failure(made.Error());
    }

    if (auto started = made.Value()->Start(); !started) {
        Log::Warning(LogEditorBackend,
                     "A graph edit session could not start ({Error}); the graph stays closed",
                     ErrorCodeName(started.Error()));
        made.Value() = UniquePtr<GraphEditSession>();
        Unwatch(*binding.registry);
        return Result<GraphEditSession*>::Failure(started.Error());
    }

    GraphEditSession* session = made.Value().Get();
    // 위에서 자리를 잡았으므로 실패하지 않는다.
    (void)sessions_.TryPushBack(Move(made.Value()));
    return Result<GraphEditSession*>::Success(session);
}

Result<void> GraphEditing::AddListener(GraphEditingListener& listener) noexcept {
    for (GraphEditingListener* existing : listeners_) {
        if (existing == &listener) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    return listeners_.TryPushBack(&listener);
}

void GraphEditing::RemoveListener(GraphEditingListener& listener) noexcept {
    for (usize index = 0; index < listeners_.Size(); ++index) {
        if (listeners_[index] != &listener) {
            continue;
        }

        if (notifyingListeners_ > 0) {
            listeners_[index] = nullptr;
            removedWhileNotifying_ = true;
        } else {
            (void)listeners_.TryRemoveAt(index, 1);
        }

        return;
    }
}

void GraphEditing::NotifySessionClosing(GraphEditSession& session) noexcept {
    ++dispatching_;
    ++notifyingListeners_;
    // 발행 중 추가된 구독자는 다음 발행부터다(지금 수까지만 돈다).
    const usize count = listeners_.Size();
    for (usize index = 0; index < count; ++index) {
        if (listeners_[index] != nullptr) {
            listeners_[index]->OnSessionClosing(session);
        }
    }

    --notifyingListeners_;
    --dispatching_;
    if (notifyingListeners_ > 0 || !removedWhileNotifying_) {
        return;
    }

    removedWhileNotifying_ = false;
    for (usize index = listeners_.Size(); index > 0; --index) {
        if (listeners_[index - 1] == nullptr) {
            (void)listeners_.TryRemoveAt(index - 1, 1);
        }
    }
}

GraphEditSession* GraphEditing::Find(AssetId package, ObjectHandle object) const noexcept {
    for (const UniquePtr<GraphEditSession>& session : sessions_) {
        if (session->GetAssetId() == package && session->GetObject() == object) {
            return session.Get();
        }
    }

    return nullptr;
}

void GraphEditing::OnDocumentClosing(AssetDocument& document) noexcept {
    // 문서 창만 닫으면 세션은 남는다(기록부에 세션 단계가 남는다 — 패키지 닫기에서 지운다).
    (void)document;
}

void GraphEditing::OnPackagesClosed(Span<const AssetId> ids) noexcept {
    // 기록부는 이미 비었다(AssetEditing::OnClosed — STD27).
    for (usize index = sessions_.Size(); index > 0; --index) {
        GraphEditSession& session = *sessions_[index - 1];
        bool closed = false;
        for (const AssetId id : ids) {
            closed = closed || session.GetAssetId() == id;
        }

        if (!closed) {
            continue;
        }

        if (dispatching_ > 0 || session.notifying_ > 0) {
            platform::Fatal("A graph package was closed from inside a graph edit notification; "
                            "its session is still dispatching");
        }

        NotifySessionClosing(session);
        nodegraph::NodeTypeRegistry& registry = *session.Binding().registry;
        (void)sessions_.TryRemoveAt(index - 1, 1);
        Unwatch(registry);
    }
}

Result<usize> GraphEditing::CloseSessions(const nodegraph::NodeTypeRegistry& registry) noexcept {
    // 세션 통지·등록표 변경 반영 중에는 세션 표를 바꾸지 않는다.
    if (dispatching_ > 0) {
        return Result<usize>::Failure(ErrorCode::Busy);
    }

    bool any = false;
    for (const UniquePtr<GraphEditSession>& session : sessions_) {
        if (session->Binding().registry != &registry) {
            continue;
        }

        if (session->notifying_ > 0) {
            return Result<usize>::Failure(ErrorCode::Busy);
        }

        any = true;
    }

    if (!any) {
        return Result<usize>::Success(0);
    }

    // 세션 이력 단계가 그 등록표를 가리킨다 — 기록부를 먼저 비운다(등록표 변경과 같은 정책).
    // 비우지 못하면(열린 Transaction·적용·통지 중) 아무것도 닫지 않는다.
    if (auto reset = History().Reset(); !reset) {
        return Result<usize>::Failure(reset.Error());
    }

    usize closed = 0;
    for (usize index = sessions_.Size(); index > 0; --index) {
        GraphEditSession& session = *sessions_[index - 1];
        if (session.Binding().registry != &registry) {
            continue;
        }

        NotifySessionClosing(session);
        (void)sessions_.TryRemoveAt(index - 1, 1);
        ++closed;
    }

    for (usize index = 0; index < watches_.Size(); ++index) {
        if (&watches_[index]->Registry() == &registry) {
            watches_[index]->Registry().RemoveListener(*watches_[index]);
            (void)watches_.TryRemoveAt(index, 1);
            break;
        }
    }

    return Result<usize>::Success(closed);
}

void GraphEditing::OnNodeTypesChanged(nodegraph::NodeTypeRegistry& registry,
                                      Span<const nodegraph::NodeTypeKey> keys) noexcept {
    // 반영 중 통지 콜백이 Open을 부르지 못하게 막고(Busy), 표는 번호로 돈다.
    ++dispatching_;
    bool touched = false;
    for (usize index = 0; index < sessions_.Size(); ++index) {
        GraphEditSession& session = *sessions_[index];
        if (session.Binding().registry != &registry || !TouchesDomain(keys, session.domain_)) {
            continue;
        }

        // 재등록은 mutator undo 이력을 낡게 한다 — 그 전 단계를 거부하고 기록부를 비운다.
        touched = true;
        ++session.epoch_;
        // 반영은 문서 바이트를 바꾸지 않으므로 읽기로 잡는다(인코딩 고정과 겹쳐도 된다).
        auto read = session.Read();
        if (!read) {
            session.MarkBroken("its object could not be read to apply changed node types",
                               read.Error());
            continue;
        }

        if (auto refreshed = session.Mutator().RefreshNodeTypes(detail::GraphBackendSource, keys);
            !refreshed) {
            session.MarkBroken("changed node types could not be applied to its document",
                               refreshed.Error());
        }
    }

    --dispatching_;
    if (!touched) {
        return;
    }

    TransactionHistory& history = History();
    history.RequestReset();
    if (history.ResetRequested()) {
        Log::Warning(LogEditorBackend,
                     "Node types changed while the transaction history was busy; earlier graph "
                     "undo steps are refused until the history is reset when it becomes idle");
    }
}

Result<void> GraphEditing::Watch(nodegraph::NodeTypeRegistry& registry) noexcept {
    for (const UniquePtr<detail::GraphRegistryWatch>& watch : watches_) {
        if (&watch->Registry() == &registry) {
            return Result<void>::Success();
        }
    }

    if (auto reserved = watches_.TryReserve(watches_.Size() + 1); !reserved) {
        return reserved;
    }

    auto made = UniquePtr<detail::GraphRegistryWatch>::TryMake(allocator_, *this, registry);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto added = registry.AddListener(*made.Value()); !added) {
        return added;
    }

    (void)watches_.TryPushBack(Move(made.Value()));
    return Result<void>::Success();
}

void GraphEditing::Unwatch(nodegraph::NodeTypeRegistry& registry) noexcept {
    for (const UniquePtr<GraphEditSession>& session : sessions_) {
        if (session->Binding().registry == &registry) {
            return;
        }
    }

    for (usize index = 0; index < watches_.Size(); ++index) {
        if (&watches_[index]->Registry() == &registry) {
            registry.RemoveListener(*watches_[index]);
            (void)watches_.TryRemoveAt(index, 1);
            return;
        }
    }
}

} // namespace rocks::editor
