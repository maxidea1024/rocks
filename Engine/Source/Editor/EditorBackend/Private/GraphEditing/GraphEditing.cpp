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
      watches_(allocator) {
}

GraphEditing::~GraphEditing() {
    // 세션을 가리키는 기록 단계가 세션보다 오래 남지 않게 기록부를 먼저 비운다(열린 패키지가 있는
    // 종료 — 8.7절).
    if (!sessions_.IsEmpty()) {
        if (auto reset = History().Reset(); !reset) {
            platform::Fatal("Graph editing is destroyed while its transaction history cannot be "
                            "reset (applying or notifying); its graph steps would outlive their "
                            "sessions");
        }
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
    if (auto entered = history.CheckCommandEntry(); !entered) {
        return Result<GraphEditSession*>::Failure(entered.Error());
    }

    if (auto idle = history.CheckIdle(); !idle) {
        return Result<GraphEditSession*>::Failure(idle.Error());
    }

    FlushPendingReset();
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

GraphEditSession* GraphEditing::Find(AssetId package, ObjectHandle object) const noexcept {
    for (const UniquePtr<GraphEditSession>& session : sessions_) {
        if (session->GetAssetId() == package && session->GetObject() == object) {
            return session.Get();
        }
    }

    return nullptr;
}

void GraphEditing::FlushPendingReset() noexcept {
    if (!resetPending_ || !History().CheckIdle()) {
        return;
    }

    if (auto reset = History().Reset(); !reset) {
        Log::Warning(LogEditorBackend,
                     "The transaction history could not be reset after node types changed "
                     "({Error}); stale graph steps stay refused",
                     ErrorCodeName(reset.Error()));
        return;
    }

    resetPending_ = false;
    for (const UniquePtr<GraphEditSession>& session : sessions_) {
        session->historyStale_ = false;
    }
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

        nodegraph::NodeTypeRegistry& registry = *session.Binding().registry;
        (void)sessions_.TryRemoveAt(index - 1, 1);
        Unwatch(registry);
    }

    // 비운 기록부에는 낡은 단계가 없다.
    for (const UniquePtr<GraphEditSession>& session : sessions_) {
        session->historyStale_ = false;
    }

    resetPending_ = false;
}

void GraphEditing::OnNodeTypesChanged(nodegraph::NodeTypeRegistry& registry,
                                      Span<const nodegraph::NodeTypeKey> keys) noexcept {
    bool touched = false;
    for (const UniquePtr<GraphEditSession>& session : sessions_) {
        if (session->Binding().registry != &registry) {
            continue;
        }

        auto held = session->Hold();
        if (!held) {
            Log::Error(LogEditorBackend,
                       "A graph session could not take its object to apply changed node types "
                       "({Error}); it stops editing until the package is reopened",
                       ErrorCodeName(held.Error()));
            session->broken_ = true;
            continue;
        }

        if (!TouchesDomain(keys, session->fields_.document->domain)) {
            continue;
        }

        touched = true;
        session->historyStale_ = true;
        if (auto refreshed = session->Mutator().RefreshNodeTypes(detail::GraphBackendSource, keys);
            !refreshed) {
            Log::Error(LogEditorBackend,
                       "A graph session could not apply changed node types ({Error}); it stops "
                       "editing until the package is reopened",
                       ErrorCodeName(refreshed.Error()));
            session->broken_ = true;
        }
    }

    if (!touched) {
        return;
    }

    // 재등록은 mutator undo 이력을 낡게 한다 — 기록부를 비운다(쉬지 않으면 미룬다).
    resetPending_ = true;
    FlushPendingReset();
    if (resetPending_) {
        Log::Warning(LogEditorBackend,
                     "Node types changed while the transaction history was busy; graph undo "
                     "steps are refused until the history can be reset");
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
