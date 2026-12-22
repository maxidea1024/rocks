#pragma once

#include <AssetDatabase/AssetImporter.h>

namespace rocks::mesh_import {

// 문서 밖의 buffer(꼭 있어야 함)·image(없어도 됨)를 out에 더하고, 메시를 단 노드에 스킨이 있는지
// 답한다(Docs/Design/MeshEditor 10.12절 4·5). 경로는 percent-encoding을 푼 것이다. 오류: 읽을 수
// 없는 문서 CorruptData, 할당 실패.
ROCKS_GLTFIMPORTER_API Result<bool> InspectGltf(const AssetImportSource& source,
                                                AssetImportInspection& out) noexcept;

} // namespace rocks::mesh_import
