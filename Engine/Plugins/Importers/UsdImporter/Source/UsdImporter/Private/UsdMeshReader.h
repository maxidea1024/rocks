#pragma once

#include <MeshTools/Import/InterchangeMesh.h>

namespace rocks::mesh_import {

ROCKS_USDIMPORTER_API Result<void> ReadUsd(Span<const AssetImportSource> sources,
                                           InterchangeMesh& mesh) noexcept;

} // namespace rocks::mesh_import
