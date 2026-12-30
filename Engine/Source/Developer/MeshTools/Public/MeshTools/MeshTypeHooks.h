#pragma once

#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>

// 메시 에셋 타입 hook이다(Docs/Design/MeshAnimationAssets 5.6절 MA8·PH6e5a).
namespace rocks {

// StaticMesh·SkeletalMesh에 정점 입력 태그 hook을 건다(5.6절 1): 키 VertexInputType
// (material::VertexInputTypeTagKey)에 StaticMesh는 "StaticMesh", SkeletalMesh는 "SkinnedMesh"와
// morph 속성이 있으면 "SkinnedMeshMorph", 천 바인딩이 있으면 "SkinnedMeshCloth"도
// 낸다(Renderer 38.5e절). 머티리얼 쿠킹이 색인 역방향 Hard 참조로 사용 대상을 유도할 때
// 읽는다(MaterialSystem 12.8절 MS3g). StaticMesh에는 다른 패키지 complex 충돌 메시의 Build 의존
// hook도 건다(5.6절 5, PhysicsModule PH6e5a). 두 타입에 원본에서 지역 bounds를 구하는
// 확장(AssetBoundsExtension)도 건다. 부모 타입 hook을 먼저 부른다. state는 쓰지
// 않는다(AssetTypeHookSetup 서명).
//
// 사용 예:
//   AssetTypeHookTable table(allocator, types);
//   Array<AssetTypeHookRegistration> tokens(allocator);
//   if (!RegisterMeshTypeHooks(nullptr, table, tokens)) { ... }
//
// 오류: 등록 오류(이미 등록한 타입 AlreadyExists), 할당 실패. 실패하면 tokens에 더한 것이 없다.
// hook 오류: 객체 접근·바깥 끝 조회 오류, 이름 pool이 없는 Registry InvalidArgument(태그), 이름
// 원문 읽기 오류, 할당 실패. 수명: tokens가 table보다 먼저 사라져야 한다(AssetTypeHookTable 계약).
ROCKS_MESHTOOLS_API Result<void>
RegisterMeshTypeHooks(void* state, AssetTypeHookTable& table,
                      Array<AssetTypeHookRegistration>& tokens) noexcept;

} // namespace rocks
