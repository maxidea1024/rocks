#include <EditorBackend/AssetEditing/AssetDocument.h>

namespace rocks::editor {

AssetDocument::AssetDocument(Allocator& allocator, RegistryEditing& editing,
                             const EditorPackageSet& set, AssetId id, ObjectHandle package) noexcept
    : EditDocument(allocator, editing), set_(set), id_(id), package_(package) {
}

bool AssetDocument::IsReadOnly() const noexcept {
    if (EditDocument::IsReadOnly()) {
        return true;
    }

    const EditorPackageInfo* info = set_.Find(id_);
    return info != nullptr && (info->readOnly || info->writeProtected);
}

AssetDocument::~AssetDocument() {
    Stop();
}

bool AssetDocument::Contains(ObjectHandle object) const noexcept {
    if (object.IsNull()) {
        return false;
    }

    // 다른 Registry의 handle은 조회가 거부한다(handle이 Registry 번호를 담는다).
    ObjectRegistry& registry = History().Registry();
    const ObjectAccessContext& access = History().Access();
    auto state = registry.InspectLifecycle(access, object);
    if (!state || state.Value() != ObjectLifecycle::Alive) {
        return false;
    }

    auto outermost = registry.GetOutermost(access, object);
    return outermost && outermost.Value() == package_;
}

EditScope AssetDocument::TargetScope(ObjectHandle object) const noexcept {
    (void)object;
    return EditScope::Archetype;
}

bool AssetDocument::ConcernsPackages(Span<const AssetId> packages) const noexcept {
    if (packages.IsEmpty()) {
        return true;
    }

    for (const AssetId package : packages) {
        if (package == id_) {
            return true;
        }
    }

    return false;
}

} // namespace rocks::editor
