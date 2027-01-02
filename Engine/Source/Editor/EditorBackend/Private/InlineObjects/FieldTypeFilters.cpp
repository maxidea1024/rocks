#include <EditorBackend/InlineObjects/FieldTypeFilters.h>

#include <Meta/EditorMetadata.h>

namespace rocks::editor {

bool MatchesTypeFilter(const TypeLease& candidate, TypeId filter) noexcept {
    if (candidate.IsA(filter)) {
        return true;
    }

    return candidate.Kind() == TypeKind::Class && candidate.Implements(filter);
}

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
