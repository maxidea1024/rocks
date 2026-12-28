#include <EditorBackend/GraphEditing/GraphNodeEditing.h>

#include "GraphNodeDocument.h"
#include "GraphNodeRecord.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <NodeGraph/GraphClone.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphDocument.generated.h>
#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks::editor {

namespace detail {

// 문서에 쓸 노드 하나다.
struct GraphNodeWrite {
    explicit GraphNodeWrite(Allocator& allocator) noexcept
        : saved(allocator), properties(allocator), description(allocator) {
    }

    usize entry = 0;
    // 대리 값의 Record다.
    Array<uint8> saved;
    // 문서에 쓸 Record다(속성이 바뀌었을 때만). 명령을 만들면서 처리기가 고친 값이 된다.
    Array<uint8> properties;
    String description;
    bool propertiesChanged = false;
    bool descriptionChanged = false;
    // 쓴 값이 대리 값과 다르다(처리기가 고쳤거나 문서 값에 얹었다).
    bool adjusted = false;
};

} // namespace detail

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
bool ReadGraphNodeValue(const GraphSessionRead& read, const GraphNodePlace& place,
                        detail::GraphNodeValue& out) noexcept {
    const nodegraph::GraphReadView view = read.View();
    const nodegraph::Graph* owner = view.FindGraph(place.graph);
    const nodegraph::GraphNode* found =
        owner != nullptr ? view.FindNode(*owner, place.node) : nullptr;
    if (found == nullptr) {
        return false;
    }

    const nodegraph::RegisteredNodeType* type =
        view.Registry().FindNodeType(read.Document().domain, found->type);
    const nodegraph::NodeLayout* layout =
        FindGraphNodeLayout(read.Layout(), place.graph, place.node);
    out = detail::GraphNodeValue{
        .place = place,
        .nodeType = found->type,
        .type = type != nullptr ? type->descriptor.propertiesStruct : TypeId{},
        .properties = found->properties.bytes.View(),
        .description = layout != nullptr ? layout->bubble.View() : StringView()};
    return true;
}

// graph의 comment다(없으면 null).
const nodegraph::CommentBox* FindGraphComment(const nodegraph::GraphDocumentLayout& layout,
                                              Guid graph, Guid comment) noexcept {
    for (const nodegraph::GraphLayout& candidate : layout.graphs) {
        if (candidate.graph != graph) {
            continue;
        }

        for (const nodegraph::CommentBox& entry : candidate.comments) {
            if (entry.id == comment) {
                return &entry;
            }
        }

        return nullptr;
    }

    return nullptr;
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
    : allocator_(allocator), graphs_(graphs), commands_(commands), nodes_(allocator),
      liveTitle_(allocator) {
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
        document_->SetSuggestions(suggestions_);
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
    // 사라지는 중이다. 끌던 값은 버리고, 부른 쪽에는 더 알리지 않는다.
    onPending_ = {};
    if (IsOpen()) {
        CancelLive();
    }

    Detach();
    live_ = 0;
    cancelRetry_ = false;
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

Optional<GraphNodePlace> GraphNodeEditing::FindPlace(ObjectHandle target) const noexcept {
    const detail::GraphNodeDocument::Entry* const entry =
        document_ != nullptr ? document_->Find(target) : nullptr;
    return entry != nullptr ? Optional<GraphNodePlace>(entry->place) : Optional<GraphNodePlace>();
}

EditDocument& GraphNodeEditing::Document() const noexcept {
    return *document_;
}

bool GraphNodeEditing::IsShowing(Span<const GraphNodePlace> items, ItemKind kind) const noexcept {
    if (nodes_.Size() != items.Size() || (!items.IsEmpty() && kind_ != kind)) {
        return false;
    }

    for (usize index = 0; index < items.Size(); ++index) {
        if (!(nodes_[index] == items[index])) {
            return false;
        }
    }

    return true;
}

Result<bool> GraphNodeEditing::ReadItem(const GraphSessionRead& read, const GraphNodePlace& item,
                                        ItemKind kind, Array<uint8>& storage,
                                        detail::GraphNodeValue& out) const noexcept {
    if (kind != ItemKind::Comments) {
        const bool found = ReadGraphNodeValue(read, item, out);
        out.hasDescription = kind == ItemKind::Nodes;
        return Result<bool>::Success(found);
    }

    const nodegraph::CommentBox* comment = FindGraphComment(read.Layout(), item.graph, item.node);
    if (comment == nullptr) {
        return Result<bool>::Success(false);
    }

    // 자리와 크기는 캔버스의 몫이라 담지 않는다. 상자를 끄는 동안 대리 값을 다시 읽지 않고, 고친
    // 값을 쓸 때는 문서의 지금 자리를 쓴다(AppendComment).
    nodegraph::CommentBox shown(allocator_);
    if (auto copied = nodegraph::CloneCommentBox(*comment, shown); !copied) {
        return Result<bool>::Failure(copied.Error());
    }

    shown.position = {};
    shown.size = {};
    if (auto written = document_->WriteComment(shown, storage); !written) {
        return Result<bool>::Failure(written.Error());
    }

    out = detail::GraphNodeValue{.place = item,
                                 .nodeType = {},
                                 .type = GeneratedType<nodegraph::CommentBox>::Id(),
                                 .properties = storage.View(),
                                 .description = {},
                                 .hasDescription = false};
    return Result<bool>::Success(true);
}

Result<void> GraphNodeEditing::WriteDefaults(const GraphSessionRead& read, Name nodeType,
                                             Array<uint8>& out,
                                             Span<const StringView>& identity) const noexcept {
    if (kind_ != ItemKind::Comments) {
        return WriteGraphNodeDefaults(read, nodeType, allocator_, out, identity);
    }

    nodegraph::CommentBox comment(allocator_);
    comment.color = nodegraph::NewCommentColor;
    if (auto named = comment.text.TryAssign(nodegraph::NewCommentText); !named) {
        return named;
    }

    return document_->WriteComment(comment, out);
}

Result<void> GraphNodeEditing::AppendEdits(const GraphSessionRead& read,
                                           nodegraph::GraphCommandList& list,
                                           Array<GraphNodePropertyEdit>& edits,
                                           Array<GraphNodeDescriptionEdit>& descriptions) noexcept {
    if (kind_ == ItemKind::Comments) {
        for (const GraphNodePropertyEdit& edit : edits) {
            if (auto added = AppendComment(read, list, edit.place, edit.properties.View());
                !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    nodegraph::GraphCommandList after(allocator_);
    if (!(edits.IsEmpty() && descriptions.IsEmpty()) && onPropertyChange_.IsBound()) {
        const usize asked = edits.Size() + descriptions.Size();
        const nodegraph::GraphReadView view = read.View();
        GraphNodePropertyChange change{.view = view,
                                       .nodes = edits,
                                       .descriptions = descriptions,
                                       .before = list,
                                       .after = after};
        if (auto adjusted = onPropertyChange_.Execute(change); !adjusted) {
            return adjusted;
        }

        if (edits.Size() + descriptions.Size() != asked) {
            // 더한 노드가 보이는 것일 수 있다. 우리 명령의 통지는 거르므로 여기서 다시 읽기를
            // 건다(값이 같으면 Flush가 아무것도 하지 않는다).
            MarkPending();
        }
    }

    for (const GraphNodePropertyEdit& edit : edits) {
        if (auto added =
                list.SetNodeProperties(edit.place.graph, edit.place.node, edit.properties.View());
            !added) {
            return added;
        }
    }

    if (auto added = list.Append(after); !added) {
        return added;
    }

    for (const GraphNodeDescriptionEdit& edit : descriptions) {
        const nodegraph::NodeLayout* layout =
            FindGraphNodeLayout(read.Layout(), edit.place.graph, edit.place.node);
        if (layout == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (auto added = AppendGraphNodeDescription(allocator_, list, *layout, edit.place.graph,
                                                    edit.description.View());
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> GraphNodeEditing::AppendComment(const GraphSessionRead& read,
                                             nodegraph::GraphCommandList& list,
                                             const GraphNodePlace& item,
                                             Span<const uint8> properties) const noexcept {
    const nodegraph::CommentBox* current = FindGraphComment(read.Layout(), item.graph, item.node);
    if (current == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    nodegraph::CommentBox comment(allocator_);
    if (auto decoded = document_->ReadComment(properties, comment); !decoded) {
        return decoded;
    }

    comment.position = current->position;
    comment.size = current->size;

    return list.SetComment(item.graph, comment);
}

Result<void> GraphNodeEditing::Show(Guid graph, Span<const Guid> nodes) noexcept {
    return ShowIn(graph, nodes, ItemKind::Nodes);
}

Result<void> GraphNodeEditing::ShowNodes(Span<const GraphNodePlace> nodes) noexcept {
    return ShowItems(nodes, ItemKind::Nodes);
}

Result<void> GraphNodeEditing::ShowProperties(Guid graph, Span<const Guid> nodes) noexcept {
    return ShowIn(graph, nodes, ItemKind::NodeProperties);
}

Result<void> GraphNodeEditing::ShowComments(Guid graph, Span<const Guid> comments) noexcept {
    return ShowIn(graph, comments, ItemKind::Comments);
}

Result<void> GraphNodeEditing::ShowIn(Guid graph, Span<const Guid> items, ItemKind kind) noexcept {
    Array<GraphNodePlace> places(allocator_);
    if (auto reserved = places.TryReserve(items.Size()); !reserved) {
        return reserved;
    }

    for (const Guid item : items) {
        (void)places.TryPushBack(GraphNodePlace{.graph = graph, .node = item});
    }

    return ShowItems(places.View(), kind);
}

void GraphNodeEditing::SetSuggestions(const FieldSuggestions* suggestions) noexcept {
    suggestions_ = suggestions;
    if (document_ != nullptr) {
        document_->SetSuggestions(suggestions);
    }
}

Result<void> GraphNodeEditing::ShowItems(Span<const GraphNodePlace> nodes, ItemKind kind) noexcept {
    if (!IsOpen()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (IsShowing(nodes, kind)) {
        return Result<void>::Success();
    }

    Array<GraphNodePlace> shown(allocator_);
    if (auto copied = shown.TryAppend(nodes); !copied) {
        return copied;
    }

    Array<detail::GraphNodeValue> values(allocator_);
    if (auto reserved = values.TryReserve(nodes.Size()); !reserved) {
        return reserved;
    }

    // 주석의 바이트를 빌려 줄 자리다(먼저 다 만들어 옮겨지지 않는다).
    Array<Array<uint8>> storage(allocator_);
    if (auto reserved = storage.TryReserve(nodes.Size()); !reserved) {
        return reserved;
    }

    auto read = session_->Read();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    for (const GraphNodePlace& node : nodes) {
        (void)storage.TryPushBack(Array<uint8>(allocator_));
        detail::GraphNodeValue value;
        auto found = ReadItem(read.Value(), node, kind, storage[storage.Size() - 1], value);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        if (found.Value()) {
            (void)values.TryPushBack(value);
        }
    }

    if (auto replaced = document_->Replace(values.View()); !replaced) {
        return replaced;
    }

    kind_ = kind;
    ReadBaselines(read.Value());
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
            made = WriteDefaults(read, entry.nodeType, defaults, identity);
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
    Array<GraphNodePropertyEdit> edits(allocator_);
    Array<GraphNodeDescriptionEdit> descriptions(allocator_);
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
                GraphNodeDescriptionEdit edit(allocator_);
                edit.place = entry->place;
                appended = descriptions.TryPushBack(Move(edit));
            } else {
                GraphNodePropertyEdit edit(allocator_);
                edit.place = entry->place;
                appended = document_->MakeReset(*entry, path, edit.properties);
                if (appended) {
                    appended = edits.TryPushBack(Move(edit));
                }
            }

            if (!appended) {
                return appended;
            }
        }

        if (edits.IsEmpty() && descriptions.IsEmpty()) {
            return Result<void>::Success();
        }

        if (auto appended = AppendEdits(read.Value(), list, edits, descriptions); !appended) {
            return appended;
        }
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
    case TransactionEventKind::Started:
        // 끌기일 수 있다. 부른 쪽이 다음 프레임부터 Flush로 지금 값을 쓰게 한다.
        liveBlocked_ = false;
        if (!liveTitle_.TryAssign(event.title)) {
            liveTitle_.Clear();
        }

        (void)onPending_.ExecuteIfBound();
        return;
    case TransactionEventKind::Finalized:
    case TransactionEventKind::UndoApplied:
    case TransactionEventKind::RedoApplied:
        break;
    case TransactionEventKind::Canceled:
        if (!event.contentChanged || live_ != 0) {
            // 취소한 끌기는 대리 값을 되돌렸다. 문서도 되돌린다.
            CancelLive();
            return;
        }

        break;
    default:
        return;
    }

    WriteChanged(event.title);
}

void GraphNodeEditing::Abandon(StringView title, usize entry, ErrorCode error) noexcept {
    Log::Error(LogEditorBackend, "A graph node edit ({Title}) could not be prepared ({Error})",
               title, ErrorCodeName(error));
    document_->Entries()[entry].stale = true;
    MarkPending();
}

bool GraphNodeEditing::CollectWrites(StringView title, bool live,
                                     Array<detail::GraphNodeWrite>& writes,
                                     nodegraph::GraphCommandList& list,
                                     ErrorCode& failure) noexcept {
    // 명령이 문서 객체를 잡으므로 읽기 잡기는 실행 전에(이 함수가 끝날 때) 놓는다.
    auto read = session_->Read();
    bool complete = true;
    const Span<detail::GraphNodeDocument::Entry> entries = document_->Entries();
    for (usize index = 0; index < entries.Size(); ++index) {
        const detail::GraphNodeDocument::Entry& entry = entries[index];
        // 명령을 만들지 못한 노드는 다시 읽어 되돌린다. 원인은 노드마다 남긴다.
        const auto abandon = [&](ErrorCode error) noexcept {
            complete = false;
            failure = failure == ErrorCode::None ? error : failure;
            if (!live) {
                Abandon(title, index, error);
            }

            return !live;
        };
        if (!read) {
            if (!abandon(read.Error())) {
                return false;
            }

            continue;
        }

        detail::GraphNodeWrite write(allocator_);
        write.entry = index;
        if (auto saved = document_->Save(entry, write.saved, write.description); !saved) {
            if (!abandon(saved.Error())) {
                return false;
            }

            continue;
        }

        const Array<uint8>& before = entry.held.IsEmpty() ? entry.canonical : entry.held;
        write.propertiesChanged = !detail::SameGraphNodeBytes(write.saved.View(), before.View());
        const bool descriptionChanged = !(write.description.View() == entry.description.View());
        if (!write.propertiesChanged && !descriptionChanged) {
            continue;
        }

        detail::GraphNodeValue current;
        Array<uint8> storage(allocator_);
        const auto found = ReadItem(read.Value(), entry.place, kind_, storage, current);
        if (!found) {
            if (!abandon(found.Error())) {
                return false;
            }

            continue;
        }

        if (!found.Value() || !detail::GraphNodeDocument::Matches(entry, current)) {
            if (live) {
                return false;
            }

            // 문서가 이미 다른 값이다. 문서가 이긴다.
            Log::Warning(LogEditorBackend,
                         "A graph node edit ({Title}) was discarded because the node changed "
                         "in the graph",
                         title);
            entries[index].stale = true;
            MarkPending();
            continue;
        }

        if (write.propertiesChanged) {
            // 앞 편집을 처리기가 고쳐 쓴 뒤라면 대리 값의 나머지 필드는 옛 값이다.
            const auto made = entry.held.IsEmpty()
                                  ? nodegraph::CloneBytes(write.saved, write.properties)
                                  : detail::RebaseGraphNodeRecord(
                                        allocator_, entry.canonical.View(), entry.held.View(),
                                        write.saved.View(), write.properties);
            if (!made) {
                if (!abandon(made.Error())) {
                    return false;
                }

                continue;
            }
        }

        write.descriptionChanged = descriptionChanged;
        if (auto added = writes.TryPushBack(Move(write)); !added && !abandon(added.Error())) {
            return false;
        }
    }

    if (writes.IsEmpty()) {
        return complete;
    }

    const auto appended = AppendWrites(read.Value(), live, writes.View(), list);
    if (appended) {
        return complete;
    }

    // 편집 하나는 통째로 쓰거나 쓰지 않는다.
    failure = failure == ErrorCode::None ? appended.Error() : failure;
    list.Clear();
    if (!live) {
        // 까닭은 부르는 쪽이 편집에 한 번 남긴다(Reject). 노드마다 되풀이하지 않는다.
        for (const detail::GraphNodeWrite& write : writes) {
            document_->Entries()[write.entry].stale = true;
        }

        MarkPending();
    }

    writes.Clear();
    return false;
}

Result<void> GraphNodeEditing::AppendWrites(const GraphSessionRead& read, bool live,
                                            Span<detail::GraphNodeWrite> writes,
                                            nodegraph::GraphCommandList& list) noexcept {
    Array<GraphNodePropertyEdit> edits(allocator_);
    Array<GraphNodeDescriptionEdit> descriptions(allocator_);
    for (const detail::GraphNodeWrite& write : writes) {
        const GraphNodePlace place = document_->Entries()[write.entry].place;
        if (write.descriptionChanged) {
            GraphNodeDescriptionEdit edit(allocator_);
            edit.place = place;
            if (auto copied = edit.description.TryAssign(write.description.View()); !copied) {
                return copied;
            }

            if (auto added = descriptions.TryPushBack(Move(edit)); !added) {
                return added;
            }
        }

        if (!write.propertiesChanged) {
            continue;
        }

        GraphNodePropertyEdit edit(allocator_);
        edit.place = place;
        if (auto copied = nodegraph::CloneBytes(write.properties, edit.properties); !copied) {
            return copied;
        }

        if (auto added = edits.TryPushBack(Move(edit)); !added) {
            return added;
        }
    }

    if (auto appended = AppendEdits(read, list, edits, descriptions); !appended) {
        return appended;
    }

    usize next = 0;
    for (detail::GraphNodeWrite& write : writes) {
        if (!write.propertiesChanged) {
            continue;
        }

        write.properties = Move(edits[next++].properties);
        write.adjusted = !detail::SameGraphNodeBytes(write.properties.View(), write.saved.View());
        if (live && write.adjusted) {
            // 끄는 동안에는 대리 값을 다시 읽을 수 없다. 놓을 때 쓴다.
            return Result<void>::Failure(ErrorCode::Busy);
        }
    }

    return Result<void>::Success();
}

void GraphNodeEditing::AcceptWrites(StringView title,
                                    Array<detail::GraphNodeWrite>& writes) noexcept {
    for (detail::GraphNodeWrite& write : writes) {
        detail::GraphNodeDocument::Entry& entry = document_->Entries()[write.entry];
        if (write.propertiesChanged) {
            if (auto copied = nodegraph::CloneBytes(write.properties, entry.stored); !copied) {
                // 문서는 이미 새 값이다. 다시 읽어 맞춘다.
                Abandon(title, write.entry, copied.Error());
                continue;
            }

            entry.canonical = Move(write.properties);
            entry.held.Clear();
        }

        if (write.adjusted) {
            entry.held = Move(write.saved);
            entry.stale = true;
            MarkPending();
        }

        entry.description = Move(write.description);
    }
}

void GraphNodeEditing::WriteChanged(StringView title) noexcept {
    if (!IsOpen()) {
        return;
    }

    if (cancelRetry_) {
        CancelLive();
    }

    // 밖에서(문서 닫기) 취소된 bracket이면 문서가 끌기 전 값이다. 아래에서 문서가 이긴다.
    if (live_ != 0 && !LiveOpen()) {
        live_ = 0;
    }

    Array<detail::GraphNodeWrite> writes(allocator_);
    nodegraph::GraphCommandList list(allocator_);
    ErrorCode failure = ErrorCode::None;
    const bool complete = CollectWrites(title, false, writes, list, failure);
    const bool live = live_ != 0 && !cancelRetry_;
    if (live && !complete) {
        // 문서에는 끌던 중간 값이 있다. 마지막 값을 쓰지 못하는데 그 값을 남기지 않는다(MED25).
        CancelLive();
        CommandResult failed;
        failed.status = CommandStatus::Failed;
        failed.error = failure;
        Reject(title, failed);
        return;
    }

    if (writes.IsEmpty() && !live) {
        if (!complete) {
            // 원인은 노드마다 로그에 있다. 편집이 되돌아갔음을 화면에도 알린다.
            CommandResult failed;
            failed.status = CommandStatus::Failed;
            failed.error = failure;
            Reject(title, failed);
        }

        return;
    }

    CommandHeader header;
    header.document = owner_;
    header.expectedRevision = AnyRevision;
    header.transactionId = live ? live_ : 0;
    CommandResult result;
    writing_ = true;
    if (!writes.IsEmpty()) {
        result = live ? commands_.UpdateInteraction(header, list)
                      : commands_.Execute(header, object_, list, title);
    }

    if (live && result.IsSuccess()) {
        result = commands_.CommitInteraction(header);
    }

    writing_ = false;
    if (!result.IsSuccess()) {
        for (const detail::GraphNodeWrite& write : writes) {
            document_->Entries()[write.entry].stale = true;
        }

        MarkPending();
        if (live) {
            CancelLive();
        }

        Reject(title, result);
        return;
    }

    if (live) {
        live_ = 0;
    }

    AcceptWrites(title, writes);
}

void GraphNodeEditing::WriteLive() noexcept {
    if (liveBlocked_ || cancelRetry_) {
        return;
    }

    if (live_ != 0 && !LiveOpen()) {
        // 문서를 닫는 쪽이 취소했다. 다시 열지 않는다.
        liveBlocked_ = true;
        return;
    }

    Array<detail::GraphNodeWrite> writes(allocator_);
    nodegraph::GraphCommandList list(allocator_);
    // 끄는 동안의 실패는 놓을 때 다시 보고 알린다.
    ErrorCode failure = ErrorCode::None;
    if (!CollectWrites(liveTitle_.View(), true, writes, list, failure)) {
        liveBlocked_ = true;
        return;
    }

    if (writes.IsEmpty()) {
        return;
    }

    CommandHeader header;
    header.document = owner_;
    header.expectedRevision = AnyRevision;
    if (live_ == 0) {
        const CommandResult begun = commands_.BeginInteraction(header, object_, liveTitle_.View());
        if (!begun.IsSuccess()) {
            // 다른 쪽이 문서를 잡고 있다. 놓을 때 다시 쓰고, 그때도 거절이면 알린다.
            liveBlocked_ = true;
            return;
        }

        live_ = begun.transactionId;
    }

    header.transactionId = live_;
    writing_ = true;
    const CommandResult result = commands_.UpdateInteraction(header, list);
    writing_ = false;
    if (!result.IsSuccess()) {
        // bracket은 앞 값인 채 열려 있다. 마지막 값은 놓을 때 쓴다.
        liveBlocked_ = true;
        return;
    }

    AcceptWrites(liveTitle_.View(), writes);
}

bool GraphNodeEditing::LiveOpen() const noexcept {
    return live_ != 0 && commands_.InteractionTransaction() == live_;
}

void GraphNodeEditing::CancelLive() noexcept {
    if (live_ == 0) {
        return;
    }

    if (LiveOpen()) {
        // 열린 bracket은 우리 것뿐이다. 끄는 사이 읽기 전용이 된 문서도 되돌린다.
        writing_ = true;
        const auto canceled = commands_.CancelDocumentInteractions(owner_);
        writing_ = false;
        if (!canceled && LiveOpen()) {
            if (!cancelRetry_) {
                Log::Error(LogEditorBackend,
                           "A graph node drag could not be canceled and will be tried again "
                           "({Error})",
                           ErrorCodeName(canceled.Error()));
            }

            cancelRetry_ = true;
            MarkPending();
            return;
        }
    }

    live_ = 0;
    cancelRetry_ = false;
    MarkAllStale();
}

void GraphNodeEditing::MarkAllStale() noexcept {
    for (detail::GraphNodeDocument::Entry& entry : document_->Entries()) {
        entry.stale = true;
    }

    MarkPending();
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
            if (kind_ != ItemKind::Comments &&
                nodes_.Contains(GraphNodePlace{.graph = change.graph, .node = change.node})) {
                return true;
            }

            break;
        case nodegraph::GraphChangeKind::CommentChanged:
            if (kind_ == ItemKind::Comments &&
                nodes_.Contains(GraphNodePlace{.graph = change.graph, .node = change.node})) {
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
    // 우리가 쓴 것은 이미 안다. 끄는 동안 미뤄진 노드 종류 다시 읽기는 우리 명령 안에서 온다.
    const bool isOwnEdit = writing_ && batch.cause != nodegraph::GraphChangeCause::Reload;
    if (!isOwnEdit && Concerns(batch)) {
        MarkPending();
    }
}

bool GraphNodeEditing::HasPending() const noexcept {
    return pending_ || cancelRetry_ || (IsOpen() && document_->OpenDrags() != 0);
}

void GraphNodeEditing::Flush() noexcept {
    if (!IsOpen()) {
        pending_ = false;
        return;
    }

    if (document_->OpenDrags() != 0) {
        WriteLive();
        return;
    }

    if (cancelRetry_) {
        CancelLive();
    }

    if (!pending_ || cancelRetry_ || !document_->History().CheckIdle()) {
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
        Array<uint8> storage(allocator_);
        const auto found = ReadItem(read.Value(), entry.place, kind_, storage, value);
        if (!found) {
            Log::Error(LogEditorBackend, "A graph comment could not be read again ({Error})",
                       ErrorCodeName(found.Error()));
            continue;
        }

        // 지운 노드의 대리 객체는 다음 Show가 치운다(부른 쪽 선택이 곧 바뀐다).
        if (!found.Value() || (!entry.stale && detail::GraphNodeDocument::Matches(entry, value))) {
            continue;
        }

        const bool retyped = entry.nodeType != value.nodeType;
        if (auto loaded = document_->Reload(entry, value); !loaded) {
            Log::Error(LogEditorBackend, "A graph node could not be read again ({Error})",
                       ErrorCodeName(loaded.Error()));
            continue;
        }

        reloaded = true;
        typeRevision_ += retyped ? 1u : 0u;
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

    // 세션은 곧 사라진다. 열린 bracket을 되돌리고, 끌기 취소가 대리 값을 쓰지 않도록 손을 뗀다.
    CancelLive();
    Detach();
    live_ = 0;
    cancelRetry_ = false;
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
