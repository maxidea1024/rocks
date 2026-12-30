#pragma once

#include <MeshTools/Import/InterchangeMesh.h>

namespace rocks::mesh_import {

// ReadUsd가 읽는 파일 확장자다(임포터 등록과 메시 파일 읽기 등록이 함께 쓴다).
inline constexpr StringView UsdExtensions[] = {"usda", "usd"};

ROCKS_USDIMPORTER_API Result<void> ReadUsd(Span<const AssetImportSource> sources,
                                           InterchangeMesh& mesh) noexcept;

} // namespace rocks::mesh_import
