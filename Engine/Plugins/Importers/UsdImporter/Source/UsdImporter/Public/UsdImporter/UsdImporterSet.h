#pragma once

#include <Core/Containers/Array.h>
#include <UsdImporter/UsdMeshImporter.h>

namespace rocks {

// USD 임포터 묶음이다(Docs/Design/MeshEditor 10.12절 1 — 확장자 기본은 정적 메시이고, 파일에 스킨이
// 있으면 서비스가 스킨 메시 임포터로 바꾼다).
//
// 사용 예(호스트):
//   UsdImporterSet importers;                          // 표보다 오래 산다
//   Array<AssetImporterRegistration> tokens(allocator); // 표보다 먼저 놓는다
//   if (auto registered = RegisterUsdImporters(&importers, table, tokens); !registered) { ... }
struct UsdImporterSet {
    UsdMeshImporter staticMesh;
    UsdMeshImporter skeletalMesh{true};
};

// state(UsdImporterSet)의 임포터를 table에 등록하고 토큰을 tokens에 붙인다. 오류: state가 null이면
// InvalidArgument, 처음 실패한 등록의 오류, 할당 실패(앞서 붙인 토큰은 tokens에 남는다).
ROCKS_USDIMPORTER_API Result<void>
RegisterUsdImporters(void* state, AssetImporterTable& table,
                     Array<AssetImporterRegistration>& tokens) noexcept;

} // namespace rocks
