#include "InspectorSource.h"

#include "InspectorBuilder.h"
#include "InspectorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Object/FieldValueSame.h>
#include <Object/PropertyPath.h>

namespace rocks::editor {

InspectorSource::InspectorSource(Allocator& allocator) noexcept
    : allocator_(allocator), targets_(allocator), table_(allocator), warnedReads_(allocator) {
}

InspectorSource::~InspectorSource() = default;

ObjectRegistry& InspectorSource::Registry() const noexcept {
    return document_->History().Registry();
}

const ObjectAccessContext& InspectorSource::Access() const noexcept {
    return document_->History().Access();
}

void InspectorSource::ClearTargets() noexcept {
    table_.Clear();
    targets_.Clear();
    base_.Reset();
    document_ = nullptr;
    warnedReads_.Clear();
}

Result<void> InspectorSource::SetTargets(const InspectorTargets& targets) noexcept {
    ClearTargets();
    if (auto accepted = AcceptTargets(targets); !accepted) {
        ClearTargets();
        return accepted;
    }

    if (base_.IsValid()) {
        TypeRegistry& types = Registry().Types();
        InspectorBuilder builder(allocator_, types, table_);
        if (auto built = builder.Build(base_); !built) {
            Log::Warning(LogInspector, "The Inspector could not build the rows of {Type} ({Error})",
                         base_.Name(), ErrorCodeName(built.Error()));
            ClearTargets();
            return built;
        }

        if (builder.Truncated()) {
            Log::Warning(LogInspector, "The Inspector shows only the first {Count} rows of {Type}",
                         InspectorMaxNodes, base_.Name());
        }
    }

    ReadValues();
    return Result<void>::Success();
}

Result<void> InspectorSource::AcceptTargets(const InspectorTargets& targets) noexcept {
    if (targets.document == nullptr) {
        return Result<void>::Success();
    }

    document_ = targets.document;
    ObjectRegistry& registry = Registry();
    const ObjectAccessContext& access = Access();
    HashSet<ObjectHandle> seen(allocator_);
    bool limited = false;
    bool commonBase = true;
    for (const ObjectHandle object : targets.objects) {
        auto added = seen.Add(object);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        if (added.Value() == InsertOutcome::AlreadyPresent) {
            continue;
        }

        if (targets_.Size() >= InspectorMaxTargets) {
            limited = true;
            break;
        }

        if (!document_->Contains(object)) {
            Log::Warning(LogInspector,
                         "The Inspector skipped an object its document does not hold");
            continue;
        }

        auto type = registry.AcquireType(access, object);
        if (!type) {
            Log::Warning(LogInspector,
                         "The Inspector skipped an object whose type could not be read ({Error})",
                         ErrorCodeName(type.Error()));
            continue;
        }

        if (auto pushed = targets_.TryPushBack(object); !pushed) {
            return pushed;
        }

        // 기준 타입은 가장 깊은 공통 조상이다(UE SetBestBaseClass — 대상이 기준의 파생이 아니면
        // 기준을 부모로 올린다).
        if (!base_.IsValid()) {
            if (commonBase) {
                base_ = Move(type.Value());
            }

            continue;
        }

        while (!type.Value().IsA(base_.Id())) {
            const TypeId parent = base_.Schema().baseType;
            if (parent == TypeId{}) {
                // 리플렉션 공통 조상이 없다(Object 직접 파생끼리) — 보일 필드가 없다.
                base_.Reset();
                commonBase = false;
                break;
            }

            auto lease = registry.Types().Acquire(parent);
            if (!lease) {
                return Result<void>::Failure(lease.Error());
            }

            base_ = Move(lease.Value());
        }
    }

    if (limited) {
        Log::Warning(LogInspector, "The Inspector shows only the first {Count} selected objects",
                     InspectorMaxTargets);
    }

    return Result<void>::Success();
}

void InspectorSource::ReadValues() noexcept {
    FieldValue value(allocator_);
    // 실패는 오류 하나로 묶어 알린다(첫 행과 행 수 — 대상 하나가 사라지면 모든 행이 실패한다).
    const InspectorNode* firstFailed = nullptr;
    ErrorCode firstError = ErrorCode::None;
    uint32 failed = 0;
    for (InspectorNode& node : table_.nodes) {
        if (node.kind != InspectorNodeKind::Value) {
            continue;
        }

        auto read = ReadNode(node, value);
        node.unreadable = !read;
        node.undetermined = read && read.Value() == InspectorValueState::Multiple;
        if (!read) {
            ++failed;
            if (firstFailed == nullptr) {
                firstFailed = &node;
                firstError = read.Error();
            }
        }
    }

    if (firstFailed != nullptr) {
        WarnReadFailure(*firstFailed, firstError, failed);
    }
}

Result<InspectorValueState> InspectorSource::ReadNode(const InspectorNode& node,
                                                      FieldValue& out) const noexcept {
    ObjectRegistry& registry = Registry();
    const ObjectAccessContext& access = Access();
    const PropertyPath path = table_.PathOf(node);
    FieldValue first(out.GetAllocator());
    FieldValue current(out.GetAllocator());
    InspectorValueState state = InspectorValueState::Single;
    for (usize index = 0; index < targets_.Size(); ++index) {
        FieldValue& into = index == 0 ? first : current;
        if (auto read = PathRead(registry, access, targets_[index], path, into); !read) {
            return Result<InspectorValueState>::Failure(read.Error());
        }

        if (index != 0 && state == InspectorValueState::Single && !SameFieldValue(first, current)) {
            state = InspectorValueState::Multiple;
        }
    }

    out = Move(first);
    return Result<InspectorValueState>::Success(state);
}

void InspectorSource::WarnReadFailure(const InspectorNode& node, ErrorCode error,
                                      uint32 rows) noexcept {
    // 같은 대상 목록에서 같은 첫 행·오류는 한 번만 알린다(다시 읽을 때마다 되풀이하지 않는다).
    const uint64 mark = HashCombine(node.key, static_cast<uint64>(error));
    auto added = warnedReads_.Add(mark);
    if (added && added.Value() == InsertOutcome::AlreadyPresent) {
        return;
    }

    Log::Warning(LogInspector,
                 "The Inspector could not read {Count} rows of the selection, first {Field} "
                 "({Error}); the rows are read-only",
                 rows, node.persistId.View(), ErrorCodeName(error));
}

bool InspectorSource::HasBaseType() const noexcept {
    return base_.IsValid();
}

TypeId InspectorSource::BaseType() const noexcept {
    return base_.IsValid() ? base_.Id() : TypeId{};
}

uint64 InspectorSource::FindKey(StringView persistId) const noexcept {
    for (const InspectorNode& node : table_.nodes) {
        if (node.persistId.View() == persistId) {
            return node.key;
        }
    }

    return 0;
}

const FieldSchema* InspectorSource::FieldOf(uint64 key) const noexcept {
    const InspectorNode* node = table_.Find(key);
    return node != nullptr ? node->field : nullptr;
}

Result<InspectorValueState> InspectorSource::ReadField(uint64 key, FieldValue& out) const noexcept {
    const InspectorNode* node = table_.Find(key);
    if (node == nullptr) {
        return Result<InspectorValueState>::Failure(ErrorCode::NotFound);
    }

    if (node->kind != InspectorNodeKind::Value) {
        return Result<InspectorValueState>::Failure(ErrorCode::Unsupported);
    }

    return ReadNode(*node, out);
}

uint32 InspectorSource::RootCount() const noexcept {
    return static_cast<uint32>(table_.roots.Size());
}

uint64 InspectorSource::RootKey(uint32 index) const noexcept {
    return index < table_.roots.Size() ? table_.nodes[table_.roots[index]].key : 0;
}

uint32 InspectorSource::ChildCount(uint64 parent) const noexcept {
    const InspectorNode* node = table_.Find(parent);
    return node != nullptr ? static_cast<uint32>(node->children.Size()) : 0;
}

uint64 InspectorSource::ChildKey(uint64 parent, uint32 index) const noexcept {
    const InspectorNode* node = table_.Find(parent);
    if (node == nullptr || index >= node->children.Size()) {
        return 0;
    }

    return table_.nodes[node->children[index]].key;
}

bool InspectorSource::Describe(uint64 key, ui::PropertyGridItem& out) const noexcept {
    const InspectorNode* node = table_.Find(key);
    if (node == nullptr) {
        return false;
    }

    out = ui::PropertyGridItem{};
    out.key = node->key;
    out.persistId = node->persistId.View();
    switch (node->kind) {
    case InspectorNodeKind::Category:
        out.kind = ui::PropertyGridItemKind::Category;
        break;
    case InspectorNodeKind::Group:
        out.kind = ui::PropertyGridItemKind::Group;
        break;
    case InspectorNodeKind::Value:
    case InspectorNodeKind::Struct:
        out.kind = ui::PropertyGridItemKind::Property;
        break;
    }

    out.advanced = node->advanced;
    out.displayName = node->displayName.View();
    out.internalName = node->internalName;
    out.toolTip = node->toolTip;
    out.undetermined = node->undetermined;
    // 읽지 못한 대상이 있는 행은 읽기 전용이다(29.4절 3).
    out.readOnly = node->readOnly || node->unreadable;
    return true;
}

Result<SharedPtr<ui::Element>> InspectorSource::MakeValueElement(const ui::PropertyGridItem& item,
                                                                 Allocator& allocator) noexcept {
    (void)item;
    (void)allocator;
    return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::Unsupported);
}

} // namespace rocks::editor
