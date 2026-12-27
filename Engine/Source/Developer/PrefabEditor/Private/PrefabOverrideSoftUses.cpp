#include "PrefabOverrideSoftUses.h"

#include <Object/TypeLease.h>

#include "PrefabOverrideRenumber.h"

// override 집합 payload 안 Soft 쓰임 모으기다(Docs/Design/Prefab/28-Pf7gOverrideMigration.ko.md
// 16.36.3절 N2a).
namespace rocks::prefab_editor_detail {

namespace {

// EditorOnly가 아닌 자리만 고르는 문맥이다(PrefabSoftValueFilter의 user).
struct RuntimeSoftFilter {
    RuntimeSoftFilter(Allocator& memory, const PrefabOverrideSet& source) noexcept
        : allocator(memory), set(source), owners(memory), added(memory), stripped(memory) {
    }

    Allocator& allocator;
    const PrefabOverrideSet& set;
    // 값·key 항목 대상 노드의 타입이다(typeVersions 행 — 등록되지 않은 타입은 없다).
    Array<TypeLease> owners;
    // 추가 노드마다 타입이다(모르면 빈 lease).
    Array<TypeLease> added;
    // EditorOnly 필드를 뺀 마지막 record다.
    Array<uint8> stripped;
};

// 필드 ID는 바뀌지 않고 타입 사이에서 겹치지 않으므로, 항목의 노드를 몰라도(원형이 없는 고아 항목)
// 첫 필드를 가진 타입으로 경로를 읽을 수 있다.
bool AcceptRuntimePath(void* user, Span<const Guid> path) noexcept {
    const auto& filter = *static_cast<const RuntimeSoftFilter*>(user);
    for (const TypeLease& owner : filter.owners) {
        if (owner.FieldIndex(path[0]) != TypeLease::NoField ||
            IsEditorOnlyFieldId(owner.Schema(), path[0])) {
            return !IsPrefabEditorOnlyPath(owner, path);
        }
    }

    return true;
}

Result<Span<const uint8>> SelectRuntimeRecord(void* user, usize index) noexcept {
    using Out = Result<Span<const uint8>>;
    auto& filter = *static_cast<RuntimeSoftFilter*>(user);
    const Span<const uint8> record = filter.set.added[index].record.View();
    const TypeLease& type = filter.added[index];
    if (!type.IsValid()) {
        return Out::Success(record);
    }

    auto stripped =
        StripPrefabRecordEditorOnlyFields(filter.allocator, type, record, filter.stripped);
    if (!stripped) {
        return Out::Failure(stripped.Error());
    }

    return Out::Success(stripped.Value() ? filter.stripped.View() : record);
}

Result<void> ReadFilterTypes(TypeRegistry& types, RuntimeSoftFilter& filter) noexcept {
    const PrefabOverrideSet& set = filter.set;
    for (const PrefabTypeVersion& row : set.typeVersions) {
        auto lease = types.Acquire(row.type);
        if (!lease) {
            if (lease.Error() == ErrorCode::NotFound) {
                continue;
            }

            return Result<void>::Failure(lease.Error());
        }

        if (auto pushed = filter.owners.TryPushBack(Move(lease.Value())); !pushed) {
            return pushed;
        }
    }

    if (auto reserved = filter.added.TryReserve(set.added.Size()); !reserved) {
        return reserved;
    }

    for (const PrefabAddedNode& node : set.added) {
        // 선언 subobject의 소유 노드는 자기보다 앞의 추가 노드다(집합 형식 규칙 — 13.3절).
        const uint32 first = set.archetypeNodes + 1;
        const bool hasOwner = node.parent >= first && node.parent - first < filter.added.Size();
        auto lease = AcquirePrefabAddedNodeType(
            types, node, hasOwner ? &filter.added[node.parent - first] : nullptr);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        (void)filter.added.TryPushBack(Move(lease.Value()));
    }

    return Result<void>::Success();
}

} // namespace

Result<void> CollectPrefabOverrideSoftUses(Allocator& allocator, TypeRegistry& types,
                                           const PrefabOverrideSet& set,
                                           Array<WorldBodySoftUse>& uses) noexcept {
    Array<SoftObjectRef<>> all(allocator);
    if (auto collected = CollectPrefabOverrideSoftValues(allocator, set, all); !collected) {
        return collected;
    }

    if (all.IsEmpty()) {
        return Result<void>::Success();
    }

    RuntimeSoftFilter context(allocator, set);
    if (auto read = ReadFilterTypes(types, context); !read) {
        return read;
    }

    PrefabSoftValueFilter filter;
    filter.user = &context;
    filter.acceptPath = &AcceptRuntimePath;
    filter.selectRecord = &SelectRuntimeRecord;
    Array<SoftObjectRef<>> runtime(allocator);
    if (auto collected = CollectPrefabOverrideSoftValues(allocator, set, filter, runtime);
        !collected) {
        return collected;
    }

    // 둘 다 같은 순서로 정렬돼 있고 runtime은 all의 부분집합이다.
    Array<WorldBodySoftUse> added(allocator);
    if (auto reserved = added.TryReserve(all.Size()); !reserved) {
        return reserved;
    }

    usize next = 0;
    for (SoftObjectRef<>& value : all) {
        WorldBodySoftUse use(allocator);
        use.plain = next < runtime.Size() && runtime[next] == value;
        use.editorOnly = !use.plain;
        next += use.plain ? 1 : 0;
        use.value = Move(value);
        (void)added.TryPushBack(Move(use));
    }

    return MergeWorldBodySoftUses(added.View(), uses);
}

} // namespace rocks::prefab_editor_detail
