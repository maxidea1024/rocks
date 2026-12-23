#include <EditorBackend/GraphEditing/GraphNodeEditing.h>

#include "GraphNodeDocument.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <NodeGraph/GraphClone.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks::editor {

namespace {

// 노드 대리 Registry의 문맥 ID다(다른 Registry와 겹치지 않는 고정 값 — "GRNDPRXY").
constexpr ContextId GraphNodeProxyContext{0x47524e4450525859, 1};

// graph의 node 배치다(없으면 null).
const nodegraph::NodeLayout* FindGraphNodeLayout(const nodegraph::GraphDocumentLayout& layout,
                                                 Guid graph, Guid node) noexcept {
    for (const nodegraph::GraphLayout& candidate : layout.graphs) {
        if (candidate.graph != graph) {
            continue;
        }

        for (const nodegraph::NodeLayout& entry : candidate.nodes) {
            if (entry.node == node) {
                return &entry;
            }
        }

        return nullptr;
    }

    return nullptr;
}

// 문서에서 node의 보일 값을 읽는다(out은 read 동안 유효하다). 없는 노드면 거짓이다.
bool ReadGraphNodeValue(const GraphSessionRead& read, Guid graph, Guid node,
                        detail::GraphNodeValue& out) noexcept {
    const nodegraph::GraphReadView view = read.View();
    const nodegraph::Graph* owner = view.FindGraph(graph);
    const nodegraph::GraphNode* found = owner != nullptr ? view.FindNode(*owner, node) : nullptr;
    if (found == nullptr) {
        return false;
    }

    const nodegraph::RegisteredNodeType* type =
        view.Registry().FindNodeType(read.Document().domain, found->type);
    const nodegraph::NodeLayout* layout = FindGraphNodeLayout(read.Layout(), graph, node);
    out = detail::GraphNodeValue{
        .node = node,
        .nodeType = found->type,
        .type = type != nullptr ? type->descriptor.propertiesStruct : TypeId{},
        .properties = found->properties.bytes.View(),
        .description = layout != nullptr ? layout->bubble.View() : StringView()};
    return true;
}

// 기준값 되돌리기의 undo 이름이다(다른 객체의 되돌리기와 같다).
constexpr StringView GraphNodeResetTitle = "Reset to Default";

// 새 nodeType 노드의 속성 바이트를 out에 쓰고(노드 안 식별자는 빈 값이다) 노드마다 따로 정하는 필드
// 이름을 identity에 둔다. 오류: 종류나 schema가 없음 NotFound, schema의 오류.
Result<void> WriteGraphNodeDefaults(const GraphSessionRead& read, Name nodeType,
                                    Allocator& allocator, Array<uint8>& out,
                                    Span<const StringView>& identity) noexcept {
    const nodegraph::GraphReadView view = read.View();
    const Name domain = read.Document().domain;
    const nodegraph::RegisteredNodeType* type = view.Registry().FindNodeType(domain, nodeType);
    const nodegraph::GraphSchema* schema = view.Registry().FindSchema(domain);
    if (type == nullptr || schema == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    identity = schema->NodeIdentityFields(type->descriptor);
    return schema->WriteNewNodeProperties(view, type->descriptor, nullptr, allocator, out);
}

// 문서에 쓸 노드 하나다.
struct GraphNodeWrite {
    explicit GraphNodeWrite(Allocator& allocator) noexcept
        : properties(allocator), description(allocator) {
    }

    usize entry = 0;
    Array<uint8> properties;
    String description;
    bool propertiesChanged = false;
};

// 설명을 바꾼 배치를 list에 넣는다. 빈 설명을 채우면 말풍선을 켜고 비우면 끈다(말풍선을 켜고 끄는
// 단추가 따로 없으므로 쓴 글이 보여야 한다 — MED26). 그 밖은 켜진 상태를 그대로 둔다.
Result<void> AppendGraphNodeDescription(Allocator& allocator, nodegraph::GraphCommandList& list,
                                        const nodegraph::NodeLayout& current, Guid graph,
                                        StringView description) noexcept {
    nodegraph::NodeLayout layout(allocator);
    if (auto cloned = nodegraph::CloneNodeLayout(current, layout); !cloned) {
        return cloned;
    }

    if (layout.bubble.IsEmpty() || description.IsEmpty()) {
        layout.bubbleVisible = !description.IsEmpty();
    }

    if (auto copied = layout.bubble.TryAssign(description); !copied) {
        return copied;
    }

    return list.SetLayout(graph, current.node, layout);
}

} // namespace

GraphNodeEditing::GraphNodeEditing(Allocator& allocator, GraphEditing& graphs,
                                   GraphCommands& commands) noexcept
    : allocator_(allocator), graphs_(graphs), commands_(commands), nodes_(allocator) {
}

GraphNodeEditing::~GraphNodeEditing() noexcept {
    Stop();
}

Result<void> GraphNodeEditing::Start(DocumentId document, ObjectHandle object) noexcept {
    if (document_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    EditDocument* owner = graphs_.Documents().Find(document);
    AssetDocument* asset = owner != nullptr ? owner->AsAssetDocument() : nullptr;
    GraphEditSession* session =
        asset != nullptr ? graphs_.Find(asset->GetAssetId(), object) : nullptr;
    if (session == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 값 안의 Name이 에셋과 같은 pool이어야 Record가 같은 이름을 쓴다.
    ObjectRegistry& assets = owner->History().Registry();
    if (assets.Names() == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto started = [&]() noexcept -> Result<void> {
        RegistryOptions options;
        options.names = assets.Names();
        auto objects = UniquePtr<ObjectRegistry>::TryMake(allocator_, allocator_, assets.Types(),
                                                          GraphNodeProxyContext, options);
        if (!objects) {
            return Result<void>::Failure(objects.Error());
        }

        objects_ = Move(objects.Value());
        auto made = UniquePtr<detail::GraphNodeDocument>::TryMake(allocator_, allocator_, *objects_,
                                                                  graphs_.Documents(), document);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        document_ = Move(made.Value());
        if (auto begun = document_->Start(); !begun) {
            return begun;
        }

        auto documents = UniquePtr<EditDocuments>::TryMake(allocator_, allocator_);
        if (!documents) {
            return Result<void>::Failure(documents.Error());
        }

        documents_ = Move(documents.Value());
        if (auto registered = documents_->Register(*document_); !registered) {
            return Result<void>::Failure(registered.Error());
        }

        auto commands = UniquePtr<EditCommands>::TryMake(allocator_, allocator_, *documents_);
        if (!commands) {
            return Result<void>::Failure(commands.Error());
        }

        editCommands_ = Move(commands.Value());
        if (auto added = document_->History().AddListener(*this); !added) {
            return added;
        }

        if (auto added = session->AddListener(*this); !added) {
            return added;
        }

        if (auto added = graphs_.AddListener(*this); !added) {
            session->RemoveListener(*this);
            return added;
        }

        return Result<void>::Success();
    }();
    if (!started) {
        Stop();
        return started;
    }

    session_ = session;
    owner_ = document;
    object_ = object;
    return Result<void>::Success();
}

void GraphNodeEditing::Detach() noexcept {
    if (session_ != nullptr) {
        session_->RemoveListener(*this);
        graphs_.RemoveListener(*this);
        session_ = nullptr;
    }
}

void GraphNodeEditing::Stop() noexcept {
    Detach();
    if (document_ != nullptr) {
        document_->History().RemoveListener(*this);
    }

    // 명령(열린 끌기를 되돌린다) → 문서 등록 해제 → 문서(대리 root를 놓는다) → Registry 순이다.
    editCommands_ = nullptr;
    if (documents_ != nullptr && document_ != nullptr) {
        documents_->Unregister(*document_);
    }

    documents_ = nullptr;
    document_ = nullptr;
    if (objects_ != nullptr) {
        if (auto shut = objects_->Shutdown(objects_->OwnerAccess()); !shut) {
            Log::Error(LogEditorBackend, "The graph node registry did not shut down ({Error})",
                       ErrorCodeName(shut.Error()));
        }

        objects_ = nullptr;
    }

    nodes_.Clear();
    pending_ = false;
}

Span<const ObjectHandle> GraphNodeEditing::Targets() const noexcept {
    return document_ != nullptr ? document_->Objects() : Span<const ObjectHandle>();
}

EditDocument& GraphNodeEditing::Document() const noexcept {
    return *document_;
}

bool GraphNodeEditing::IsShowing(Guid graph, Span<const Guid> nodes) const noexcept {
    if (nodes_.Size() != nodes.Size() || (graph_ != graph && !nodes.IsEmpty())) {
        return false;
    }

    for (usize index = 0; index < nodes.Size(); ++index) {
        if (nodes_[index] != nodes[index]) {
            return false;
        }
    }

    return true;
}

Result<void> GraphNodeEditing::Show(Guid graph, Span<const Guid> nodes) noexcept {
    if (!IsOpen()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (IsShowing(graph, nodes)) {
        return Result<void>::Success();
    }

    Array<Guid> shown(allocator_);
    if (auto copied = shown.TryAppend(nodes); !copied) {
        return copied;
    }

    Array<detail::GraphNodeValue> values(allocator_);
    if (auto reserved = values.TryReserve(nodes.Size()); !reserved) {
        return reserved;
    }

    auto read = session_->Read();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    for (const Guid node : nodes) {
        detail::GraphNodeValue value;
        if (ReadGraphNodeValue(read.Value(), graph, node, value)) {
            (void)values.TryPushBack(value);
        }
    }

    if (auto replaced = document_->Replace(values.View()); !replaced) {
        return replaced;
    }

    ReadBaselines(read.Value());
    graph_ = graph;
    nodes_ = Move(shown);
    // 모두 방금 읽은 값이다.
    pending_ = false;
    return Result<void>::Success();
}

void GraphNodeEditing::ReadBaselines(const GraphSessionRead& read) noexcept {
    const Span<detail::GraphNodeDocument::Entry> entries = document_->Entries();
    for (usize index = 0; index < entries.Size(); ++index) {
        detail::GraphNodeDocument::Entry& entry = entries[index];
        // 보일 속성이 없으면 기준도 없다.
        if (entry.baselineReady || entry.canonical.IsEmpty()) {
            continue;
        }

        // 같은 종류의 앞 노드가 이미 정했으면 그대로 쓴다(여러 노드를 골라도 종류마다 한 번이다).
        const detail::GraphNodeDocument::Entry* same = nullptr;
        for (usize before = 0; before < entries.Size() && same == nullptr; ++before) {
            const detail::GraphNodeDocument::Entry& candidate = entries[before];
            if (candidate.baselineReady && candidate.nodeType == entry.nodeType &&
                candidate.type == entry.type) {
                same = &candidate;
            }
        }

        Result<void> made = Result<void>::Success();
        if (same != nullptr) {
            entry.baselineReady = true;
            made = nodegraph::CloneBytes(same->baseline, entry.baseline);
            if (made) {
                made = entry.identity.TryAppend(same->identity.View());
            }
        } else {
            Array<uint8> defaults(allocator_);
            entry.baselineReady = true;
            Span<const StringView> identity;
            made = WriteGraphNodeDefaults(read, entry.nodeType, allocator_, defaults, identity);
            if (made) {
                made = document_->SetBaseline(entry, defaults.View());
            }

            if (made) {
                made = document_->SetIdentity(entry, identity);
            }
        }

        if (!made) {
            // 반만 정한 기준은 쓰지 않는다.
            entry.baseline.Clear();
            const auto name = objects_->Names()->Acquire(entry.nodeType);
            Log::Warning(LogEditorBackend,
                         "The default properties of a {NodeType} node could not be read ({Error}); "
                         "its rows show no reset",
                         name ? name.Value().View() : StringView("unnamed"),
                         ErrorCodeName(made.Error()));
        }
    }
}

bool GraphNodeEditing::Differs(ObjectHandle target, const PropertyPath& path) noexcept {
    const detail::GraphNodeDocument::Entry* entry =
        document_ != nullptr ? document_->Find(target) : nullptr;
    if (entry == nullptr) {
        return false;
    }

    auto differs = document_->Differs(*entry, path);
    if (!differs) {
        Log::Warning(LogEditorBackend,
                     "A graph node value could not be compared with its default ({Error})",
                     ErrorCodeName(differs.Error()));
        return false;
    }

    return differs.Value();
}

Result<void> GraphNodeEditing::Reset(Span<const ObjectHandle> targets,
                                     const PropertyPath& path) noexcept {
    if (!IsOpen()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (document_->IsReadOnly()) {
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    // 문서 값에서 시작한다. 끌기 중이면 대리 값이 문서보다 앞서 있어 되돌릴 수 없다.
    Flush();
    if (pending_ || !document_->History().CheckIdle() || document_->OpenDrags() != 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    nodegraph::GraphCommandList list(allocator_);
    usize changed = 0;
    {
        auto read = session_->Read();
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        for (const ObjectHandle target : targets) {
            const detail::GraphNodeDocument::Entry* entry = document_->Find(target);
            if (entry == nullptr) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            auto differs = document_->Differs(*entry, path);
            if (!differs) {
                return Result<void>::Failure(differs.Error());
            }

            if (!differs.Value()) {
                continue;
            }

            Result<void> appended = Result<void>::Success();
            if (detail::GraphNodeDocument::IsDescription(path)) {
                const nodegraph::NodeLayout* layout =
                    FindGraphNodeLayout(read.Value().Layout(), graph_, entry->node);
                appended = layout != nullptr ? AppendGraphNodeDescription(allocator_, list, *layout,
                                                                          graph_, StringView())
                                             : Result<void>::Failure(ErrorCode::NotFound);
            } else {
                Array<uint8> properties(allocator_);
                appended = document_->MakeReset(*entry, path, properties);
                if (appended) {
                    appended = list.SetNodeProperties(graph_, entry->node, properties.View());
                }
            }

            if (!appended) {
                return appended;
            }

            ++changed;
        }
    }

    if (changed == 0) {
        return Result<void>::Success();
    }

    CommandHeader header;
    header.document = owner_;
    header.expectedRevision = AnyRevision;
    const CommandResult result = commands_.Execute(header, object_, list, GraphNodeResetTitle);
    if (!result.IsSuccess()) {
        Reject(GraphNodeResetTitle, result);
        return Result<void>::Failure(result.error != ErrorCode::None ? result.error
                                                                     : ErrorCode::PermissionDenied);
    }

    // 그래프 통지가 다시 읽기를 걸었다. 부른 쪽이 바로 값을 읽으므로 지금 맞춘다.
    Flush();
    return Result<void>::Success();
}

void GraphNodeEditing::OnTransactionEvent(const TransactionEvent& event) noexcept {
    switch (event.kind) {
    case TransactionEventKind::Finalized:
    case TransactionEventKind::UndoApplied:
    case TransactionEventKind::RedoApplied:
        break;
    case TransactionEventKind::Canceled:
        if (!event.contentChanged) {
            return;
        }

        break;
    default:
        return;
    }

    WriteChanged(event.title);
}

void GraphNodeEditing::WriteChanged(StringView title) noexcept {
    if (!IsOpen()) {
        return;
    }

    Array<GraphNodeWrite> writes(allocator_);
    nodegraph::GraphCommandList list(allocator_);
    // 명령을 만들지 못한 노드는 다시 읽어 되돌린다. 원인은 노드마다 남긴다.
    const auto abandon = [&](detail::GraphNodeDocument::Entry& entry, ErrorCode error) noexcept {
        Log::Error(LogEditorBackend, "A graph node edit ({Title}) could not be prepared ({Error})",
                   title, ErrorCodeName(error));
        entry.stale = true;
        MarkPending();
    };
    {
        // 명령이 문서 객체를 잡으므로 읽기 잡기는 실행 전에 놓는다.
        auto read = session_->Read();
        const Span<detail::GraphNodeDocument::Entry> entries = document_->Entries();
        for (usize index = 0; index < entries.Size(); ++index) {
            detail::GraphNodeDocument::Entry& entry = entries[index];
            if (!read) {
                abandon(entry, read.Error());
                continue;
            }

            GraphNodeWrite write(allocator_);
            write.entry = index;
            if (auto saved = document_->Save(entry, write.properties, write.description); !saved) {
                abandon(entry, saved.Error());
                continue;
            }

            write.propertiesChanged =
                !detail::SameGraphNodeBytes(write.properties.View(), entry.canonical.View());
            const bool descriptionChanged = !(write.description.View() == entry.description.View());
            if (!write.propertiesChanged && !descriptionChanged) {
                continue;
            }

            detail::GraphNodeValue current;
            if (!ReadGraphNodeValue(read.Value(), graph_, entry.node, current) ||
                !detail::GraphNodeDocument::Matches(entry, current)) {
                // 문서가 이미 다른 값이다. 문서가 이긴다.
                Log::Warning(LogEditorBackend,
                             "A graph node edit ({Title}) was discarded because the node changed "
                             "in the graph",
                             title);
                entry.stale = true;
                MarkPending();
                continue;
            }

            const nodegraph::NodeLayout* layout =
                descriptionChanged ? FindGraphNodeLayout(read.Value().Layout(), graph_, entry.node)
                                   : nullptr;
            if (descriptionChanged && layout == nullptr) {
                abandon(entry, ErrorCode::NotFound);
                continue;
            }

            // 자리를 먼저 잡아 명령에 든 노드는 늘 writes에 있다.
            if (auto reserved = writes.TryReserve(writes.Size() + 1); !reserved) {
                abandon(entry, reserved.Error());
                continue;
            }

            Result<void> appended = Result<void>::Success();
            if (write.propertiesChanged) {
                appended = list.SetNodeProperties(graph_, entry.node, write.properties.View());
            }

            if (appended && descriptionChanged) {
                appended = AppendGraphNodeDescription(allocator_, list, *layout, graph_,
                                                      write.description.View());
            }

            // 속성만 들어가고 설명이 실패해도 writes에 넣는다: 실행되면 속성은 문서와 같다.
            if (!appended) {
                abandon(entry, appended.Error());
            }

            (void)writes.TryPushBack(Move(write));
        }
    }

    if (writes.IsEmpty()) {
        return;
    }

    CommandHeader header;
    header.document = owner_;
    header.expectedRevision = AnyRevision;
    writing_ = true;
    const CommandResult result = commands_.Execute(header, object_, list, title);
    writing_ = false;
    if (!result.IsSuccess()) {
        for (const GraphNodeWrite& write : writes) {
            document_->Entries()[write.entry].stale = true;
        }

        MarkPending();
        Reject(title, result);
        return;
    }

    for (GraphNodeWrite& write : writes) {
        detail::GraphNodeDocument::Entry& entry = document_->Entries()[write.entry];
        if (write.propertiesChanged) {
            if (auto copied = nodegraph::CloneBytes(write.properties, entry.stored); !copied) {
                // 문서는 이미 새 값이다. 다시 읽어 맞춘다.
                abandon(entry, copied.Error());
                continue;
            }

            entry.canonical = Move(write.properties);
        }

        entry.description = Move(write.description);
    }
}

void GraphNodeEditing::Reject(StringView title, const CommandResult& result) noexcept {
    Log::Error(LogEditorBackend,
               "A graph node edit ({Title}) was not written: {Status}, {Issue} ({Error})", title,
               CommandStatusName(result.status), CommandIssueName(result.issue),
               ErrorCodeName(result.error));
    (void)onRejected_.ExecuteIfBound(title, result);
}

void GraphNodeEditing::MarkPending() noexcept {
    // 이미 미뤘어도 알린다(앞 예약이 실패했을 수 있다 — 겹친 예약은 부른 쪽이 거른다).
    pending_ = true;
    (void)onPending_.ExecuteIfBound();
}

bool GraphNodeEditing::Concerns(const nodegraph::GraphChangeBatch& batch) const noexcept {
    for (const nodegraph::GraphChange& change : batch.changes) {
        switch (change.kind) {
        case nodegraph::GraphChangeKind::DocumentReloaded:
        case nodegraph::GraphChangeKind::NodeTypesChanged:
            return true;
        case nodegraph::GraphChangeKind::NodeAdded:
        case nodegraph::GraphChangeKind::NodePropertiesChanged:
        case nodegraph::GraphChangeKind::NodeLayoutChanged:
            if (change.graph == graph_ && nodes_.Contains(change.node)) {
                return true;
            }

            break;
        default:
            break;
        }
    }

    return false;
}

void GraphNodeEditing::OnGraphEdited(const GraphEditSession& session,
                                     const nodegraph::GraphChangeBatch& batch) noexcept {
    (void)session;
    if (!writing_ && Concerns(batch)) {
        MarkPending();
    }
}

void GraphNodeEditing::Flush() noexcept {
    if (!pending_) {
        return;
    }

    if (!IsOpen()) {
        pending_ = false;
        return;
    }

    if (!document_->History().CheckIdle() || document_->OpenDrags() != 0) {
        return;
    }

    auto read = session_->Read();
    if (!read) {
        // 문서 객체를 다른 쪽이 잡고 있으면 다음에 다시 한다.
        if (read.Error() != ErrorCode::Busy) {
            Log::Error(LogEditorBackend, "Graph nodes could not be read again ({Error})",
                       ErrorCodeName(read.Error()));
            pending_ = false;
        }

        return;
    }

    pending_ = false;
    bool reloaded = false;
    for (detail::GraphNodeDocument::Entry& entry : document_->Entries()) {
        detail::GraphNodeValue value;
        // 지운 노드의 대리 객체는 다음 Show가 치운다(부른 쪽 선택이 곧 바뀐다).
        if (!ReadGraphNodeValue(read.Value(), graph_, entry.node, value) ||
            (!entry.stale && detail::GraphNodeDocument::Matches(entry, value))) {
            continue;
        }

        if (auto loaded = document_->Reload(entry, value); !loaded) {
            Log::Error(LogEditorBackend, "A graph node could not be read again ({Error})",
                       ErrorCodeName(loaded.Error()));
            continue;
        }

        reloaded = true;
    }

    ReadBaselines(read.Value());
    if (!reloaded) {
        return;
    }

    // 대리 기록은 바꾸기 전 값을 담고 있다.
    if (auto reset = document_->History().Reset(); !reset) {
        Log::Error(LogEditorBackend, "The graph node edit history was not cleared ({Error})",
                   ErrorCodeName(reset.Error()));
    }

    document_->History().NoteUnrecorded();
}

void GraphNodeEditing::OnSessionClosing(GraphEditSession& session) noexcept {
    if (&session != session_) {
        return;
    }

    // 세션은 곧 사라진다. 끌기 취소가 대리 값을 쓰지 않도록 먼저 손을 뗀다.
    Detach();
    pending_ = false;
    nodes_.Clear();
    if (auto canceled = editCommands_->CancelDocumentDrags(document_->Id()); !canceled) {
        Log::Error(LogEditorBackend, "An open graph node drag was not canceled ({Error})",
                   ErrorCodeName(canceled.Error()));
    }

    if (auto cleared = document_->Replace({}); !cleared) {
        Log::Error(LogEditorBackend, "Graph node objects were not released ({Error})",
                   ErrorCodeName(cleared.Error()));
    }
}

} // namespace rocks::editor
