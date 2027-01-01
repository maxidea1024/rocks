#include "FoliageTypeDocument.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Move.h>
#include <EditorBackend/RegistryEditing.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

FoliageTypeDocument::FoliageTypeDocument(Allocator& allocator, editor::RegistryEditing& editing,
                                         const EditorPackageSet& packages) noexcept
    : EditDocument(allocator, editing), packages_(packages), entries_(allocator) {
}

FoliageTypeDocument::~FoliageTypeDocument() {
    Stop();
}

void FoliageTypeDocument::SetEntries(Array<Entry>&& entries) noexcept {
    entries_ = Move(entries);
}

bool FoliageTypeDocument::Contains(ObjectHandle object) const noexcept {
    if (object.IsNull()) {
        return false;
    }

    ObjectRegistry& registry = History().Registry();
    const ObjectAccessContext& access = History().Access();
    const auto state = registry.InspectLifecycle(access, object);
    if (!state || state.Value() != ObjectLifecycle::Alive) {
        return false;
    }

    const auto outermost = registry.GetOutermost(access, object);
    for (const Entry& entry : entries_) {
        if (outermost && outermost.Value() == entry.package) {
            return true;
        }
    }

    return false;
}

EditScope FoliageTypeDocument::TargetScope(ObjectHandle object) const noexcept {
    (void)object;
    return EditScope::Archetype;
}

bool FoliageTypeDocument::IsReadOnly() const noexcept {
    for (const Entry& entry : entries_) {
        const EditorPackageInfo* const info = packages_.Find(entry.type);
        if (info != nullptr && (info->readOnly || info->writeProtected)) {
            return true;
        }
    }

    return EditDocument::IsReadOnly();
}

bool FoliageTypeDocument::ConcernsPackages(Span<const AssetId> packages) const noexcept {
    for (const AssetId& package : packages) {
        for (const Entry& entry : entries_) {
            if (entry.type == package) {
                return true;
            }
        }
    }

    // 빈 목록은 모른다는 뜻이다.
    return packages.IsEmpty();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
