// spline 점의 메시 socket을 에셋에서 읽기(Docs/Design/Terrain 8.13.3절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorAssetOpen.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Error.h>
#include <Mesh/Common/MeshSocket.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/Splines/TerrainSplineSocket.h>
#include <TerrainEditor/TerrainEditorSplineMeshes.h>

namespace rocks {

Result<const TerrainSplineMeshInfo*>
TerrainEditorSplineMeshes::Find(const SoftObjectRef<StaticMesh>& mesh) noexcept {
    using Found = Result<const TerrainSplineMeshInfo*>;
    if (mesh.objectPath.ByteCount() != 0) {
        return Found::Failure(ErrorCode::Unsupported);
    }

    auto opened = TerrainEditorOpenAsset(services_, mesh.asset);
    if (!opened) {
        return Found::Failure(opened.Error());
    }

    EditorPackageSet& set = *opened.Value().set;
    auto borrowed = set.Registry().Resolve<StaticMesh>(set.Access(), opened.Value().representative);
    if (!borrowed) {
        return Found::Failure(TerrainEditorAssetClassError(borrowed.Error()));
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Found::Failure(value.Error());
    }

    info_.sockets.Clear();
    for (const MeshSocket& socket : value.Value()->sockets) {
        const TerrainSplineSocket read{socket.name, socket.relativeLocation,
                                       socket.relativeRotation};
        // 유한하지 않은 socket에 붙이면 segment 전체가 쓸 수 없게 된다.
        if (!read.IsFinite()) {
            continue;
        }

        if (auto added = info_.sockets.TryPushBack(read); !added) {
            return Found::Failure(added.Error());
        }
    }

    return Found::Success(&info_);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
