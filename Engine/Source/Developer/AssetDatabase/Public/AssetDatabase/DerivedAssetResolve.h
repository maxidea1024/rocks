#pragma once

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/DerivedAssetDeclarations.h>
#include <AssetDatabase/DerivedAssetGeneratorTable.h>
#include <AssetRuntime/DerivedAssetRecipeView.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

// 색인의 파생 에셋을 푼다(Docs/Design/AssetSystem 23.4절).
namespace rocks {

// index의 모든 패키지가 저장 태그로 선언한 파생 에셋과 extra(저장하지 않은 레시피)를 풀어 index의
// 가상 항목과 선언 간선을 새로 맞춘다. 쿠킹과 에디터 소스가 색인을 쓰기 전에 부른다. 결과가 지금과
// 같으면 아무것도 바꾸지 않는다(DerivedRevision도 그대로다).
//
// 풀리지 않은 선언은 오류가 아니라 간선의 problem으로 남는다. extra는 부르는 쪽이 CheckDerivedAsset
// 으로 먼저 검사한 것이다. 그 뒤 풀리지 않게 된 것은 빼고 Error 로그를 남긴다.
//
// 사용 예:
//   if (auto resolved = ResolveDerivedAssets(index, table.DerivedGenerators(), {});
//       !resolved) { return resolved; }
//   for (const DerivedAssetEdge& edge : index.DerivedAssetsOf(level)) { ... }
//
// index의 allocator로 할당한다. 오류: 할당 실패(index는 그대로다). index의 소유 스레드에서 부른다.
ROCKS_ASSETDATABASE_API Result<void>
ResolveDerivedAssets(AssetIndex& index, const DerivedAssetGeneratorTable& generators,
                     Span<const DerivedAssetRecipeView> extra) noexcept;

// 위와 같다. 선언을 declarations에 모아 두고 다음에 다시 쓴다. 같은 색인을 자주 푸는 쪽이 쓴다.
ROCKS_ASSETDATABASE_API Result<void>
ResolveDerivedAssets(AssetIndex& index, const DerivedAssetGeneratorTable& generators,
                     Span<const DerivedAssetRecipeView> extra,
                     DerivedAssetDeclarations& declarations) noexcept;

// 레시피 하나가 풀리는지 본다. 오류: 레시피 규칙 위반이나 생성기의 값 거부 InvalidArgument,
// 등록되지 않은 생성기 NotFound, 디스크의 에셋과 같은 id AlreadyExists, 할당 실패.
ROCKS_ASSETDATABASE_API Result<void>
CheckDerivedAsset(const AssetIndex& index, const DerivedAssetGeneratorTable& generators,
                  const DerivedAssetRecipeView& recipe) noexcept;

} // namespace rocks
