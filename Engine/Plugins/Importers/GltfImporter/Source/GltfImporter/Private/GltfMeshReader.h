#pragma once

#include <MeshTools/Import/InterchangeMesh.h>

namespace rocks::mesh_import {

// ReadGltf가 읽는 파일 확장자다(임포터 등록과 메시 파일 읽기 등록이 함께 쓴다).
inline constexpr StringView GltfExtensions[] = {"gltf", "glb"};

ROCKS_GLTFIMPORTER_API Result<void> ReadGltf(Span<const AssetImportSource> sources,
                                             InterchangeMesh& mesh) noexcept;

} // namespace rocks::mesh_import
