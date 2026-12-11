#pragma once

#include <MeshTools/Import/InterchangeMesh.h>

namespace rocks::mesh_import {

ROCKS_GLTFIMPORTER_API Result<void> ReadGltf(Span<const AssetImportSource> sources,
                                             InterchangeMesh& mesh) noexcept;

} // namespace rocks::mesh_import
