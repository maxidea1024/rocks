#include <UsdImporter/UsdMeshImporter.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include "UsdMeshReader.h"
#include "UsdSourceInspection.h"

namespace rocks {

namespace {

constexpr StringView UsdSkeletalImporterName = "usd_skeletal_mesh";

} // namespace

UsdMeshImporter::UsdMeshImporter(bool skinned) noexcept {
    static constexpr StringView extensions[] = {"usda", "usd"};
    info_.name = "usd_static_mesh";
    info_.version = 2;
    info_.id = {0xafd874c2b17f40aaULL, 0xb30e98630ba67b98ULL};
    info_.extensions = extensions;
    static constexpr StringView prefixes[] = {"image:"};
    info_.rolePrefixes = prefixes;
    info_.outputType = TypeIdOf<StaticMesh>();

    info_.inspectsSource = true;

    // 확장자 기본값은 정적 메시이며, 스킨이 있는 파일은 Inspect가 스킨 임포터로 돌린다.
    if (skinned) {
        info_.extensions = {};
        info_.name = UsdSkeletalImporterName;
        info_.id = {0x691e0b0618c24d69ULL, 0x9f89918e14ee3bb7ULL};
        info_.outputType = TypeIdOf<SkeletalMesh>();
    }
}

Result<void> UsdMeshImporter::Import(AssetImportContext& context) noexcept {
    return mesh_import::ImportInterchange(context, info_.outputType, mesh_import::ReadUsd);
}

Result<void> UsdMeshImporter::Inspect(const AssetImportSource& source,
                                      AssetImportInspection& out) noexcept {
    auto skinned = mesh_import::InspectUsd(source, out);
    if (!skinned) {
        return Result<void>::Failure(skinned.Error());
    }

    if (skinned.Value()) {
        out.importer = UsdSkeletalImporterName;
    }

    return Result<void>::Success();
}

} // namespace rocks
