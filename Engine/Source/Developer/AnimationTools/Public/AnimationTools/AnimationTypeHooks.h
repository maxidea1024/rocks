#pragma once

#include <Animation/Skeleton.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Containers/Array.h>

// 애니메이션 에셋 타입 hook이다(Docs/Design/MeshAnimationAssets 7.6.1절 2).
// 스켈레톤·클립·컴포지션은 커브·이벤트·동기 마커의 이름을 태그로 남긴다(MeshEditor 17.12절 MX9h1).
// 클립은 가산 종류도 남긴다(AnimationAdditiveTag.h).
// AnimationAsset의 Build 의존(skeleton)을 선언한다: 쿠킹 트랙 → 본 번호가 스켈레톤에 기대므로
// 스켈레톤 콘텐츠가 바뀌면 쿠커가 클립을 다시 쿠킹한다(AssetSystem 10.2절 결정 5 — UE도 애니메이션
// 파생 데이터 키에 스켈레톤 Guid를 넣는다). AnimationClip은 가산 기준 클립도,
// AnimationComposition은 쓰는 클립과 Custom 블렌드 커브도
// 선언한다(Docs/Design/AnimationComposition 4.3절 — 검증이 읽는다).
// AnimationBlend는 쓰는 클립을 선언한다(Docs/Design/AnimationBlend 3.3절).
//
// 사용 예(세션 hook 등록 — AssetTypeHookSetup 모양):
//   context.typeHooks = {&RegisterAnimationTypeHooks, nullptr};
namespace rocks {

class NamePool;

// AnimationAsset·AnimationClip·AnimationComposition·AnimationBlend의 buildDependencies hook과
// Skeleton·AnimationClip·AnimationComposition의 tags hook을 table에 등록하고
// 토큰을 tokens에 둔다(state는 쓰지 않는다). 오류: 등록 오류(이미 등록 AlreadyExists 등), 할당
// 실패.
ROCKS_ANIMATIONTOOLS_API Result<void>
RegisterAnimationTypeHooks(void* state, AssetTypeHookTable& table,
                           Array<AssetTypeHookRegistration>& tokens) noexcept;

// curves의 이름마다 커브 이름 태그 하나를 sink에 더한다. 스킨 메시의 hook도 쓴다. 오류: pool이 없음
// InvalidArgument, 이름과 할당의 오류.
ROCKS_ANIMATIONTOOLS_API Result<void> AddCurveInfoTags(NamePool* pool,
                                                       const Array<SkeletonCurveInfo>& curves,
                                                       AssetTagSink& sink) noexcept;

} // namespace rocks
