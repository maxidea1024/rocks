// spline 점의 메시 socket을 에셋에서 읽기(Docs/Design/Terrain 8.13.3절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorAssetOpen.h"
#include "TerrainEditorLog.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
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
    if (auto read = Read(mesh); !read) {
        ReportFailure(mesh.asset, read.Error());
        return Found::Failure(read.Error());
    }

    for (usize index = failed_.Size(); index > 0; --index) {
        if (failed_[index - 1] == mesh.asset) {
            (void)failed_.TryRemoveAt(index - 1, 1);
        }
    }

    return Found::Success(&info_);
}

void TerrainEditorSplineMeshes::ReportFailure(const AssetId& mesh, ErrorCode error) noexcept {
    if (failed_.Contains(mesh)) {
        return;
    }

    // 적지 못하면 다음에 한 번 더 남길 뿐이다.
    (void)failed_.TryPushBack(mesh);
    Log::Warning(LogTerrainEditor,
                 "The sockets of mesh {Mesh} could not be read; the terrain splines at the points "
                 "that use it keep their connections: {Error}",
                 mesh, ErrorCodeName(error));
}

Result<void> TerrainEditorSplineMeshes::Read(const SoftObjectRef<StaticMesh>& mesh) noexcept {
    using Found = Result<void>;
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
            Log::Warning(LogTerrainEditor,
                         "Skipped a socket of mesh {Mesh} with a location or rotation that is not "
                         "finite",
                         mesh.asset);
            continue;
        }

        if (auto added = info_.sockets.TryPushBack(read); !added) {
            return Found::Failure(added.Error());
        }
    }

    return Found::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
