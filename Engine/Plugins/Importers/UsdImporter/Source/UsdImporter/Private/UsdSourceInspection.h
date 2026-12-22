#pragma once

#include <AssetDatabase/AssetImporter.h>

namespace rocks::mesh_import {

// 재질이 가리키는 그림(없어도 됨)을 out에 더하고, Skeleton prim이나 스켈레톤 관계가 있는지 답한다
// (Docs/Design/MeshEditor 10.12절 4·5). 번호는 읽기 코드의 `image:<번호>`와 같다. 오류: 지원하지
// 않는 문서 Unsupported, 읽을 수 없는 문서 CorruptData, 할당 실패.
ROCKS_USDIMPORTER_API Result<bool> InspectUsd(const AssetImportSource& source,
                                              AssetImportInspection& out) noexcept;

} // namespace rocks::mesh_import
