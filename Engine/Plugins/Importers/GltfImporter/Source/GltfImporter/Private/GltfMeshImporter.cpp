#include <GltfImporter/GltfMeshImporter.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include "GltfMeshReader.h"

namespace rocks {

GltfMeshImporter::GltfMeshImporter(bool skinned) noexcept {
    static constexpr StringView extensions[] = {"gltf", "glb"};
    info_.name = "gltf_static_mesh";
    info_.version = 2;
    info_.id = {0x78e30ed863cf40bfULL, 0xbb78a45419df36cfULL};
    info_.extensions = extensions;
    info_.outputType = TypeIdOf<StaticMesh>();

    // 확장자 기본값은 정적 메시이며 스킨 임포터는 이름으로 선택한다.
    if (skinned) {
        info_.extensions = {};
        info_.name = "gltf_skeletal_mesh";
        info_.id = {0xd1a6587ea3c449d4ULL, 0x9f89918e14ee3bb7ULL};
        info_.outputType = TypeIdOf<SkeletalMesh>();
    }

    static constexpr StringView prefixes[] = {"buffer:", "image:"};
    info_.rolePrefixes = prefixes;
}

Result<void> GltfMeshImporter::Import(AssetImportContext& context) noexcept {
    return mesh_import::ImportInterchange(context, info_.outputType, mesh_import::ReadGltf);
}

} // namespace rocks
