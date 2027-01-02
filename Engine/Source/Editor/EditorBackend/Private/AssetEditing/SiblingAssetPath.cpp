#include <EditorBackend/AssetEditing/SiblingAssetPath.h>

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetMount.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditableContent.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>

namespace rocks::editor {

namespace {

// 아직 저장하지 않은 새 에셋은 색인에 없고 패키지 집합이 첫 저장의 경로를 쥔다.
Result<LogicalPath> PathOfAsset(EditorAssetSession& session, AssetId asset,
                                Allocator& allocator) noexcept {
    auto entry = session.Service().Index().FindById(asset);
    if (entry) {
        return ParseLogicalPath(allocator, entry.Value()->path.View());
    }

    const EditorPackageInfo* info = session.Packages().Find(asset);
    return info != nullptr && !info->logicalPath.IsEmpty()
               ? ParseLogicalPath(allocator, info->logicalPath.View())
               : Result<LogicalPath>::Failure(entry.Error());
}

} // namespace

Result<void> SuggestSiblingAssetPath(EditorAssetSession& session, AssetId source,
                                     const SiblingAssetName& name, String& folder,
                                     String& out) noexcept {
    Allocator& allocator = folder.GetAllocator();
    auto beside = PathOfAsset(session, source, allocator);
    if (!beside) {
        return Result<void>::Failure(beside.Error());
    }

    const ProjectLayout& layout = session.Layout();
    const bool editable = IsEditableContentMount(layout, layout.MountOf(beside.Value()));
    Result<void> built = folder.TryAssign(editable ? beside.Value().Directory() : GameMount);
    StringView stem = name.stem;
    if (stem.IsEmpty()) {
        stem = beside.Value().Name();
        // 앞부분이 이름의 전부면 남긴다.
        const usize removed = name.removedPrefix.ByteCount();
        if (stem.StartsWith(name.removedPrefix) && stem.ByteCount() > removed) {
            stem = stem.SliceBytes(removed, stem.ByteCount() - removed);
        }
    }

    String wanted(allocator);
    const StringView parts[] = {folder.View(), "/", name.prefix, stem, name.suffix};
    for (const StringView part : parts) {
        if (built) {
            built = wanted.TryAppend(part);
        }
    }

    if (!built) {
        return built;
    }

    String free(allocator);
    AssetOperationReport report(allocator);
    if (auto found = session.FindFreePath(wanted.View(), {}, free, report); !found) {
        return found;
    }

    auto chosen = ParseLogicalPath(allocator, free.View());
    return chosen ? out.TryAssign(chosen.Value().Name()) : Result<void>::Failure(chosen.Error());
}

} // namespace rocks::editor
