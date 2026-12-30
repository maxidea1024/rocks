#include "GraphNodeDocument.h"

#include "GraphNodeRecord.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/GraphEditing/GraphNodeObject.generated.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <NodeGraph/GraphClone.h>
#include <NodeGraph/GraphDocument.generated.h>
#include <Object/PropertyPath.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/StructRecord.h>

namespace rocks::editor::detail {

namespace {

constexpr StringView GraphNodePropertiesField = "properties";
constexpr StringView GraphNodeDescriptionField = "description";

// path의 첫 단계가 대리 객체의 field 필드인지다.
bool StartsAtGraphNodeField(PropertyPath path, StringView field) noexcept {
    if (path.steps.IsEmpty()) {
        return false;
    }

    for (const FieldSchema& candidate : GeneratedType<GraphNodeObject>::Schema().fields) {
        if (candidate.id == path.steps[0].fieldId) {
            const Span<const char> name = EffectiveToolName(candidate);
            return StringView(name.Data(), name.Size()) == field;
        }
    }

    return false;
}

} // namespace

bool SameGraphNodeBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

GraphNodeDocument::GraphNodeDocument(Allocator& allocator, ObjectRegistry& objects,
                                     const EditDocuments& documents, DocumentId owner) noexcept
    : EditDocument(allocator, editing_), allocator_(allocator), objects_(objects),
      documents_(documents), owner_(owner), editing_(allocator, objects, objects.OwnerAccess()),
      entries_(allocator), handles_(allocator) {
}

GraphNodeDocument::~GraphNodeDocument() {
    Stop();
    // 대리 객체 root를 놓는다(값과 struct lease는 Registry 종료가 객체와 함께 버린다).
    entries_.Clear();
}

Result<void> GraphNodeDocument::Start() noexcept {
    if (!editing_.IsStarted()) {
        if (auto started = editing_.Start(); !started) {
            return started;
        }
    }

    return EditDocument::Start();
}

bool GraphNodeDocument::Contains(ObjectHandle object) const noexcept {
    for (const ObjectHandle handle : handles_) {
        if (handle == object) {
            return true;
        }
    }

    return false;
}

bool GraphNodeDocument::IsReadOnly() const noexcept {
    const EditDocument* owner = documents_.Find(owner_);
    return EditDocument::IsReadOnly() || owner == nullptr || owner->IsReadOnly();
}

Result<void> GraphNodeDocument::CheckEdit(Span<const ObjectHandle> targets, PropertyPath path,
                                          const FieldValue& value) const noexcept {
    (void)targets;
    // 속성 값 통째 쓰기는 받지 않는다 — 담긴 형은 노드 종류가 정한다.
    if (path.steps.Size() < 2 && value.kind == ValueKind::InstancedStruct) {
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    return Result<void>::Success();
}

Result<void> GraphNodeDocument::Replace(Span<const GraphNodeValue> values) noexcept {
    if (auto idle = History().CheckIdle(); !idle) {
        return idle;
    }

    if (OpenDrags() != 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    Array<Entry> entries(allocator_);
    Array<ObjectHandle> handles(allocator_);
    if (auto reserved = entries.TryReserve(values.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = handles.TryReserve(values.Size()); !reserved) {
        return reserved;
    }

    for (const GraphNodeValue& value : values) {
        auto made = Make(value);
        if (!made) {
            entries.Clear();
            Reclaim();
            return Result<void>::Failure(made.Error());
        }

        (void)handles.TryPushBack(made.Value().root.Handle());
        (void)entries.TryPushBack(Move(made.Value()));
    }

    // 옛 기록은 곧 사라질 객체를 가리킨다.
    if (auto reset = History().Reset(); !reset) {
        entries.Clear();
        Reclaim();
        return reset;
    }

    entries_ = Move(entries);
    handles_ = Move(handles);
    Reclaim();
    return Result<void>::Success();
}

Result<GraphNodeDocument::Entry> GraphNodeDocument::Make(const GraphNodeValue& value) noexcept {
    auto object =
        objects_.NewObject<GraphNodeObject>(objects_.OwnerAccess(), TypeIdOf<GraphNodeObject>());
    if (!object) {
        return Result<Entry>::Failure(object.Error());
    }

    Entry entry(allocator_);
    entry.place = value.place;
    entry.root = Move(object.Value());
    if (auto filled = Reload(entry, value); !filled) {
        return Result<Entry>::Failure(filled.Error());
    }

    return Result<Entry>::Success(Move(entry));
}

Result<void> GraphNodeDocument::Reload(Entry& entry, const GraphNodeValue& value) noexcept {
    // 실패할 수 있는 일을 모두 끝낸 뒤 대리 객체와 entry를 함께 바꾼다.
    Array<uint8> stored(allocator_);
    if (auto copied = stored.TryAppend(value.properties); !copied) {
        return copied;
    }

    String matched(allocator_);
    if (auto copied = matched.TryAssign(value.description); !copied) {
        return copied;
    }

    String description(objects_.ObjectAllocator());
    if (auto copied = description.TryAssign(value.description); !copied) {
        return copied;
    }

    InstancedStruct<> properties;
    Array<uint8> canonical(allocator_);
    if (value.type != TypeId{}) {
        if (auto read = ReadProperties(value, properties, canonical); !read) {
            if (read.Error() == ErrorCode::OutOfMemory) {
                return read;
            }

            // 속성을 비워 두면 설명만 보이고 문서의 바이트는 건드리지 않는다.
            const auto name = objects_.Names()->Acquire(value.nodeType);
            Log::Warning(
                LogEditorBackend, "The properties of a {NodeType} node cannot be shown ({Error})",
                name ? name.Value().View() : StringView("unnamed"), ErrorCodeName(read.Error()));
            properties.Reset();
            canonical.Clear();
        }
    }

    auto borrow =
        objects_.ResolveForWrite<GraphNodeObject>(objects_.OwnerAccess(), entry.root.Handle());
    if (!borrow) {
        return Result<void>::Failure(borrow.Error());
    }

    auto target = borrow.Value().Get();
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    target.Value()->properties = Move(properties);
    target.Value()->description = Move(description);
    target.Value()->nodeType = value.nodeType;
    target.Value()->hasDescription = value.hasDescription;
    // 기준은 노드 종류가 정한다. 같은 종류면 다시 만들지 않는다.
    if (entry.nodeType != value.nodeType || entry.type != value.type) {
        entry.baseline.Clear();
        entry.identity.Clear();
        entry.baselineReady = false;
    }

    entry.nodeType = value.nodeType;
    entry.type = value.type;
    entry.stored = Move(stored);
    entry.canonical = Move(canonical);
    entry.description = Move(matched);
    entry.held.Clear();
    entry.stale = false;
    return Result<void>::Success();
}

Result<void> GraphNodeDocument::ReadProperties(const GraphNodeValue& value, InstancedStruct<>& out,
                                               Array<uint8>& canonical) const noexcept {
    auto type = objects_.Types().AcquireValueType(value.type, TypeKind::Struct);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    if (auto made = out.Emplace(Move(type.Value()), objects_.ObjectAllocator()); !made) {
        return made;
    }

    // 빈 바이트는 기본값이다(새 노드 — 그래프 문서 규칙).
    const ObjectAccessContext access = objects_.OwnerAccess();
    if (!value.properties.IsEmpty()) {
        if (auto loaded = LoadStructRecord(allocator_, objects_, access, value.properties,
                                           out.Type(), out.Data());
            !loaded) {
            return loaded;
        }
    }

    auto saved = SaveStructRecord(allocator_, objects_, access, out.Type(), out.Data());
    if (!saved) {
        return Result<void>::Failure(saved.Error());
    }

    canonical = Move(saved.Value());
    return Result<void>::Success();
}

bool GraphNodeDocument::Matches(const Entry& entry, const GraphNodeValue& value) noexcept {
    return entry.nodeType == value.nodeType && entry.type == value.type &&
           entry.description.View() == value.description &&
           SameGraphNodeBytes(entry.stored.View(), value.properties);
}

Result<void> GraphNodeDocument::Save(const Entry& entry, Array<uint8>& properties,
                                     String& description) const noexcept {
    const ObjectAccessContext access = objects_.OwnerAccess();
    auto borrow = objects_.Resolve<GraphNodeObject>(access, entry.root.Handle());
    if (!borrow) {
        return Result<void>::Failure(borrow.Error());
    }

    auto source = borrow.Value().Get();
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    if (auto copied = description.TryAssign(source.Value()->description.View()); !copied) {
        return copied;
    }

    properties.Clear();
    const InstancedStruct<>& value = source.Value()->properties;
    if (value.IsEmpty() != entry.canonical.IsEmpty() ||
        (!value.IsEmpty() && value.Type().Id() != entry.type)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    if (value.IsEmpty()) {
        return Result<void>::Success();
    }

    auto saved = SaveStructRecord(allocator_, objects_, access, value.Type(), value.Data());
    if (!saved) {
        return Result<void>::Failure(saved.Error());
    }

    properties = Move(saved.Value());
    return Result<void>::Success();
}

Result<void> GraphNodeDocument::SetBaseline(Entry& entry,
                                            Span<const uint8> properties) const noexcept {
    entry.baseline.Clear();
    entry.baselineReady = true;
    GraphNodeValue defaults;
    defaults.type = entry.type;
    defaults.properties = properties;
    InstancedStruct<> value;
    Array<uint8> canonical(allocator_);
    if (auto read = ReadProperties(defaults, value, canonical); !read) {
        return read;
    }

    entry.baseline = Move(canonical);
    return Result<void>::Success();
}

Result<void> GraphNodeDocument::SetIdentity(Entry& entry,
                                            Span<const StringView> fields) const noexcept {
    entry.identity.Clear();
    if (fields.IsEmpty()) {
        return Result<void>::Success();
    }

    auto type = objects_.Types().AcquireValueType(entry.type, TypeKind::Struct);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    for (const StringView name : fields) {
        const FieldSchema* found = nullptr;
        for (const FieldSchema& field : type.Value().Schema().fields) {
            const Span<const char> tool = EffectiveToolName(field);
            if (StringView(tool.Data(), tool.Size()) == name) {
                found = &field;
                break;
            }
        }

        if (found == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (auto added = entry.identity.TryPushBack(found->id); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<bool> GraphNodeDocument::Differs(const Entry& entry, PropertyPath path) const noexcept {
    if (IsDescription(path)) {
        return Result<bool>::Success(!entry.description.IsEmpty());
    }

    if (!StartsAtGraphNodeField(path, GraphNodePropertiesField)) {
        return Result<bool>::Failure(ErrorCode::NotFound);
    }

    // 새로 만든 노드는 대개 바이트가 통째로 같다.
    if (path.steps.Size() < 2 || entry.canonical.IsEmpty() || entry.baseline.IsEmpty() ||
        entry.identity.Contains(path.steps[1].fieldId) ||
        SameGraphNodeBytes(entry.canonical.View(), entry.baseline.View())) {
        return Result<bool>::Success(false);
    }

    auto same = SameGraphNodeField(allocator_, entry.canonical.View(), entry.baseline.View(),
                                   path.steps.Mid(1));
    return same ? Result<bool>::Success(!same.Value()) : Result<bool>::Failure(same.Error());
}

Result<void> GraphNodeDocument::MakeReset(const Entry& entry, PropertyPath path,
                                          Array<uint8>& out) const noexcept {
    if (entry.canonical.IsEmpty() || entry.baseline.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!StartsAtGraphNodeField(path, GraphNodePropertiesField)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return CopyGraphNodeField(allocator_, entry.canonical.View(), entry.baseline.View(),
                              path.steps.Mid(1), out);
}

Result<void> GraphNodeDocument::WriteComment(const nodegraph::CommentBox& comment,
                                             Array<uint8>& out) const noexcept {
    auto type = objects_.Types().AcquireValueType(GeneratedType<nodegraph::CommentBox>::Id(),
                                                  TypeKind::Struct);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    auto saved =
        SaveStructRecord(allocator_, objects_, objects_.OwnerAccess(), type.Value(), &comment);
    if (!saved) {
        return Result<void>::Failure(saved.Error());
    }

    out = Move(saved.Value());
    return Result<void>::Success();
}

Result<void> GraphNodeDocument::ReadComment(Span<const uint8> record,
                                            nodegraph::CommentBox& out) const noexcept {
    auto type = objects_.Types().AcquireValueType(GeneratedType<nodegraph::CommentBox>::Id(),
                                                  TypeKind::Struct);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    // Record 읽기는 Registry의 allocator로 만든 값에 한다.
    nodegraph::CommentBox read(objects_.ObjectAllocator());
    if (auto loaded = LoadStructRecord(allocator_, objects_, objects_.OwnerAccess(), record,
                                       type.Value(), &read);
        !loaded) {
        return Result<void>::Failure(loaded.Error());
    }

    return nodegraph::CloneCommentBox(read, out);
}

bool GraphNodeDocument::IsDescription(PropertyPath path) noexcept {
    return path.steps.Size() == 1 && StartsAtGraphNodeField(path, GraphNodeDescriptionField);
}

GraphNodeDocument::Entry* GraphNodeDocument::Find(ObjectHandle handle) noexcept {
    for (usize index = 0; index < handles_.Size(); ++index) {
        if (handles_[index] == handle) {
            return &entries_[index];
        }
    }

    return nullptr;
}

void GraphNodeDocument::Reclaim() noexcept {
    // 대리 Registry에는 고른 노드 수만큼의 객체뿐이라 전체 수집이 싸다. 실패하면(값을 보는 중)
    // 다음 Replace나 Registry 종료가 회수한다.
    if (auto collected = objects_.Collect(objects_.OwnerAccess()); !collected) {
        Log::Warning(LogEditorBackend, "Old graph node objects were not reclaimed yet ({Error})",
                     ErrorCodeName(collected.Error()));
    }
}

} // namespace rocks::editor::detail
