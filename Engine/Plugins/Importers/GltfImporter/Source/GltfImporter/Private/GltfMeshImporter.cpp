#include <GltfImporter/GltfMeshImporter.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include "GltfMeshReader.h"
#include "GltfSourceInspection.h"

namespace rocks {

namespace {

constexpr StringView GltfSkeletalImporterName = "gltf_skeletal_mesh";

} // namespace

GltfMeshImporter::GltfMeshImporter(bool skinned) noexcept {
    static constexpr StringView extensions[] = {"gltf", "glb"};
    info_.name = "gltf_static_mesh";
    info_.version = 2;
    info_.id = {0x78e30ed863cf40bfULL, 0xbb78a45419df36cfULL};
    info_.extensions = extensions;
    info_.outputType = TypeIdOf<StaticMesh>();

    info_.inspectsSource = true;

    // 확장자 기본값은 정적 메시이며, 스킨이 있는 파일은 Inspect가 스킨 임포터로 돌린다.
    if (skinned) {
        info_.extensions = {};
        info_.name = GltfSkeletalImporterName;
        info_.id = {0xd1a6587ea3c449d4ULL, 0x9f89918e14ee3bb7ULL};
        info_.outputType = TypeIdOf<SkeletalMesh>();
    }

    static constexpr StringView prefixes[] = {"buffer:", "image:"};
    info_.rolePrefixes = prefixes;
}

Result<void> GltfMeshImporter::Import(AssetImportContext& context) noexcept {
    return mesh_import::ImportInterchange(context, info_.outputType, mesh_import::ReadGltf);
}

Result<void> GltfMeshImporter::Inspect(const AssetImportSource& source,
                                       AssetImportInspection& out) noexcept {
    auto skinned = mesh_import::InspectGltf(source, out);
    if (!skinned) {
        return Result<void>::Failure(skinned.Error());
    }

    if (skinned.Value()) {
        out.importer = GltfSkeletalImporterName;
    }

    return Result<void>::Success();
}

} // namespace rocks
