#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshAssetName.h"

#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace mesh_asset_name_file {

namespace {

// 논리 경로의 마지막 구성 요소다.
StringView LeafOf(StringView path) noexcept {
    usize start = 0;
    for (usize at = 0; at < path.ByteCount(); ++at) {
        if (path.Data()[at] == '/') {
            start = at + 1;
        }
    }

    return path.SliceBytes(start, path.ByteCount() - start);
}

} // namespace

} // namespace mesh_asset_name_file

using namespace mesh_asset_name_file;

Result<void> MeshAssetPath(EditorAssetSession& assets, ObjectHandle asset, String& out) noexcept {
    EditorPackageSet& set = assets.Packages();
    auto package = set.Registry().GetOutermost(set.Access(), asset);
    if (!package) {
        return Result<void>::Failure(package.Error());
    }

    const EditorPackageInfo* const info = set.FindByPackage(package.Value());
    if (info == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 색인 경로가 먼저다(이동·이름 바꾸기를 따라간다). 저장하지 않은 새 패키지는 색인에 없고
    // 패키지가 만든 경로를 쥔다(셸 창 제목과 같다).
    if (auto entry = assets.Service().Index().FindById(info->id); entry) {
        return out.TryAssign(entry.Value()->path.View());
    }

    if (info->logicalPath.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return out.TryAssign(info->logicalPath.View());
}

Result<void> MeshAssetName(EditorAssetSession& assets, ObjectHandle asset, String& out) noexcept {
    String path(out.GetAllocator());
    auto read = MeshAssetPath(assets, asset, path);
    return read ? out.TryAssign(LeafOf(path.View())) : Move(read);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
