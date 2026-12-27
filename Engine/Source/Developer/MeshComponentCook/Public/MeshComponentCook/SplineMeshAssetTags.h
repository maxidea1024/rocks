#pragma once

#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>

// 스플라인 메시로 놓은 메시와 머티리얼을 패키지 태그로 알리는
// hook이다(Docs/Design/Renderer 56.8절). 메시 에셋은 자기가 휘어 그려질지 모르므로 놓은 쪽이
// 알린다. 머티리얼 쿠킹이 이 태그를 읽어 필요한 머티리얼만 SplineMesh 정점 입력으로 한 번 더
// 컴파일한다.
// - 레벨: SplineMeshComponent마다 메시와 바꾼 머티리얼의 id(material::SplineMeshAssetTagKey).
// - prefab: 본문에 SplineMeshComponent가 있으면 타입 이름
// 하나(material::MeshVertexInputTypeTagKey).
//
// 스레드: 등록은 hook 테이블 소유 스레드다.
namespace rocks {

// 두 hook을 table에 등록하고 등록 handle을 tokens 끝에 더한다. handle은 테이블을 쓰는 동안 쥔다.
//
// 사용 예(제품 hook 묶음):
//   if (auto spline = RegisterSplineMeshAssetTags(table, tokens); !spline) { return spline; }
//
// 오류: RegisterLevelNodeTags와 RegisterPrefabNodeTag의 오류(같은 테이블에 두 번 AlreadyExists 등),
// 할당 실패.
ROCKS_MESHCOMPONENTCOOK_API Result<void>
RegisterSplineMeshAssetTags(AssetTypeHookTable& table,
                            Array<AssetTypeHookRegistration>& tokens) noexcept;

} // namespace rocks
