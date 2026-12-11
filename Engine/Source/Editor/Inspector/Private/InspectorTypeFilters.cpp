#include "InspectorTypeFilters.h"

#include <Meta/EditorMetadata.h>

namespace rocks::editor {

namespace {

// candidate가 필터 타입 filter를 만족하는지다(그 타입이나 파생, 클래스면 interface 구현도 —
// EditorMetadata 2.6절).
bool MatchesTypeFilter(const TypeLease& candidate, TypeId filter) noexcept {
    if (candidate.IsA(filter)) {
        return true;
    }

    return candidate.Kind() == TypeKind::Class && candidate.Implements(filter);
}

} // namespace

bool PassesTypeFilters(const FieldEditorMeta* meta, const TypeLease& candidate) noexcept {
    if (meta == nullptr) {
        return true;
    }

    if (!meta->allowedTypes.IsEmpty()) {
        bool allowed = false;
        for (const Guid& type : meta->allowedTypes) {
            allowed = allowed || MatchesTypeFilter(candidate, type);
        }

        if (!allowed) {
            return false;
        }
    }

    for (const Guid& type : meta->excludedTypes) {
        if (MatchesTypeFilter(candidate, type)) {
            return false;
        }
    }

    return meta->mustImplement == Guid{} ||
           (candidate.Kind() == TypeKind::Class && candidate.Implements(meta->mustImplement));
}

bool AcceptsReferenceType(const FieldEditorMeta* meta, const TypeLease& expected,
                          const TypeLease& candidate) noexcept {
    if (expected.IsValid() && !candidate.SatisfiesReference(expected)) {
        return false;
    }

    return PassesTypeFilters(meta, candidate);
}

} // namespace rocks::editor
