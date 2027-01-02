#include <EditorBackend/InlineObjects/InlineObjectTypes.h>

#include "../WorldEditing/SubtreeRecord.h"

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <EditorBackend/InlineObjects/FieldTypeFilters.h>
#include <Meta/EditorMetadata.h>
#include <Meta/TypeSchema.h>
#include <Object/TypeRegistry.h>

namespace rocks::editor {

namespace {

// 만들 수 없거나 저장에서 빠지는 클래스다.
constexpr uint32 RefusedTypeFlags = static_cast<uint32>(TypeFlags::Abstract) |
                                    static_cast<uint32>(TypeFlags::Transient) |
                                    static_cast<uint32>(TypeFlags::Deprecated);

} // namespace

Result<bool> IsInlineObjectClass(TypeRegistry& types, const TypeLease& candidate) noexcept {
    if (candidate.Kind() != TypeKind::Class) {
        return Result<bool>::Success(false);
    }

    const TypeSchema& schema = candidate.Schema();
    const bool hidden =
        schema.editor != nullptr && HasFlag(schema.editor->flags, TypeEditFlags::HiddenInPicker);
    if ((schema.flags & RefusedTypeFlags) != 0 || hidden ||
        candidate.IsA(ObjectTypeIdOf<Asset>())) {
        return Result<bool>::Success(false);
    }

    auto ledger = detail::IsWorldLedgerType(types, candidate.Id());
    if (!ledger) {
        return ledger;
    }

    return Result<bool>::Success(!ledger.Value());
}

Result<bool> AcceptsInlineObject(TypeRegistry& types, const TypeLease& outer, TypeId expected,
                                 const FieldEditorMeta* meta, const TypeLease& candidate) noexcept {
    if (auto creatable = IsInlineObjectClass(types, candidate); !creatable || !creatable.Value()) {
        return creatable;
    }

    TypeLease expectedLease;
    if (expected != TypeId{}) {
        auto lease = types.Acquire(expected);
        if (!lease) {
            return Result<bool>::Failure(lease.Error());
        }

        expectedLease = Move(lease.Value());
    }

    const TypeId within = candidate.Schema().withinType;
    return Result<bool>::Success(AcceptsReferenceType(meta, expectedLease, candidate) &&
                                 (within == TypeId{} || outer.IsA(within)));
}

} // namespace rocks::editor
